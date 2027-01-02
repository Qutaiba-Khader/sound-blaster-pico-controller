#include "record.h"

#include <stdio.h>
#include <string.h>

#define MAGIC 0x53425232u
#define HEAD 9  // time 4, type 1, repeats 2, length 2

void rec_init(sb_record *r, bool keep) {
  if (keep && r->magic == MAGIC && r->first_len <= REC_FIRST && r->ring_at < REC_RING && r->ring_len <= REC_RING) {
    r->has_last = false;
    return;
  }
  memset(r, 0, offsetof(sb_record, first));
  r->magic = MAGIC;
}

static uint8_t at(const sb_record *r, uint32_t i) { return r->ring[i % REC_RING]; }
static uint16_t at16(const sb_record *r, uint32_t i) { return (uint16_t)(at(r, i) | at(r, i + 1) << 8); }

// Reports are padded with zeros; an answer may name the unit. Returns the length worth keeping.
static size_t keep_len(rec_type type, const uint8_t *d, size_t len) {
  if (type != REC_IN && type != REC_OUT) return len;
  if (type == REC_IN && len > 4 && d[0] == 0x5a && (d[1] == 0x10 || (d[1] == 0x09 && d[3] != 2))) return 4;
  while (len > 4 && !d[len - 1]) len--;
  return len;
}

void rec_add(sb_record *r, uint32_t now, rec_type type, const void *data, size_t len) {
  const uint8_t *d = data;
  len = keep_len(type, d, len);
  if (len > 1024) len = 1024;
  uint8_t h[HEAD] = {(uint8_t)now, (uint8_t)(now >> 8), (uint8_t)(now >> 16), (uint8_t)(now >> 24), (uint8_t)type, 1, 0,
                     (uint8_t)len, (uint8_t)(len >> 8)};
  if (r->first_len + HEAD + len <= REC_FIRST && !r->ring_len) {
    memcpy(r->first + r->first_len, h, HEAD);
    memcpy(r->first + r->first_len + HEAD, d, len);
    r->first_len = (uint16_t)(r->first_len + HEAD + len);
    return;
  }
  if (r->has_last) {  // the same thing again: count it
    uint32_t l = r->last_at;
    if (at(r, l + 4) == type && at16(r, l + 7) == len) {
      size_t i = 0;
      while (i < len && at(r, l + HEAD + (uint32_t)i) == d[i]) i++;
      uint16_t n = at16(r, l + 5);
      if (i == len && n < 0xffff) {
        n++;
        r->ring[(l + 5) % REC_RING] = (uint8_t)n;
        r->ring[(l + 6) % REC_RING] = (uint8_t)(n >> 8);
        return;
      }
    }
  }
  size_t need = HEAD + len;
  while (r->ring_len + need > REC_RING) {  // drop the oldest
    size_t old = HEAD + (size_t)at16(r, r->ring_at + 7u);
    if (old > r->ring_len) old = r->ring_len;
    r->ring_at = (uint16_t)((r->ring_at + old) % REC_RING);
    r->ring_len = (uint16_t)(r->ring_len - old);
    r->dropped += (uint32_t)old;
  }
  uint32_t to = (uint32_t)r->ring_at + r->ring_len;
  r->last_at = (uint16_t)(to % REC_RING);
  r->has_last = true;
  for (size_t i = 0; i < HEAD; i++) r->ring[(to + i) % REC_RING] = h[i];
  for (size_t i = 0; i < len; i++) r->ring[(to + HEAD + i) % REC_RING] = d[i];
  r->ring_len = (uint16_t)(r->ring_len + need);
}

void rec_note(sb_record *r, uint32_t now, const char *text) { rec_add(r, now, REC_NOTE, text, strlen(text)); }

size_t rec_text(const sb_record *r, uint32_t *pos, char *out, size_t cap) {
  static const char *const name[] = {"boot", "attach", "detach", "desc", "out", "in", "ctrl", "answer", "stall", "usb", "wifi", "note"};
  size_t n = 0;
  const uint32_t oldest = r->first_len + r->dropped;
  while (true) {
    bool ring = *pos >= r->first_len;
    if (ring && *pos < oldest) *pos = oldest;
    if (*pos >= oldest + r->ring_len) break;
    uint8_t h[HEAD];
#define BYTE(i) (ring ? at(r, r->ring_at + (*pos - oldest) + (uint32_t)(i)) : r->first[*pos + (i)])
    for (size_t i = 0; i < HEAD; i++) h[i] = BYTE(i);
    size_t len = (size_t)(h[7] | h[8] << 8);
    unsigned times = (unsigned)(h[5] | h[6] << 8);
    bool text = h[4] == REC_NOTE || h[4] == REC_WIFI || h[4] == REC_USB || h[4] == REC_BOOT;
    if (n + 40 + len * (text ? 1 : 2) > cap) break;
    n += (size_t)snprintf(out + n, cap - n, "%lu %s ", (unsigned long)(h[0] | h[1] << 8 | h[2] << 16 | (uint32_t)h[3] << 24),
                          h[4] < sizeof name / sizeof *name ? name[h[4]] : "?");
    for (size_t i = 0; i < len; i++) {
      uint8_t b = BYTE(HEAD + i);
      if (text) out[n++] = b >= 32 && b < 127 ? (char)b : '?';
      else n += (size_t)snprintf(out + n, cap - n, "%02x", b);
    }
#undef BYTE
    if (times > 1) n += (size_t)snprintf(out + n, cap - n, " x%u", times);
    out[n++] = '\n';
    *pos += (uint32_t)(HEAD + len);
  }
  return n;
}
