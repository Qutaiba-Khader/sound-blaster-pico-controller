#include "store.h"

#include <string.h>

#define MAGIC 0x31504253u  // "SBP1"

typedef struct {
  uint32_t magic, sequence, length, crc;  // crc over sequence, length and the records
} head;

// Records: tag, 16-bit length, bytes. An unknown tag is skipped, a short one leaves the rest at its default, so older and
// newer firmware can read each other's settings.
// 3 was the order of the Home page until 0.2.0.
enum { T_WIFI = 1, T_WIFI_BEFORE, T_ACTIVE = 4, T_PROFILE, T_PRESET, T_DOLBY, T_SCOUT };

static uint8_t block[STORE_SECTOR];  // one writer, one loop: no need for two

uint32_t sb_crc32(uint32_t crc, const void *data, size_t len) {
  const uint8_t *p = data;
  crc = ~crc;
  while (len--) {
    crc ^= *p++;
    for (int k = 0; k < 8; k++) crc = crc >> 1 ^ (0xedb88320u & -(crc & 1));
  }
  return ~crc;
}

void settings_defaults(sb_settings *s) {
  memset(s, 0, sizeof *s);
  profiles_defaults(&s->profiles);
  s->dolby = DOLBY_NORMAL;
  s->scout = NEVER;
}

static uint32_t crc_of(const head *h, const uint8_t *data) {
  return sb_crc32(sb_crc32(0, &h->sequence, 8), data, h->length);
}

static const head *valid(const sb_flash *f, int i) {
  const head *h = (const head *)(const void *)(f->base + (size_t)i * STORE_SECTOR);
  if (h->magic != MAGIC || h->length > STORE_SECTOR - sizeof *h) return NULL;
  return crc_of(h, (const uint8_t *)(h + 1)) == h->crc ? h : NULL;
}

static const head *newest(const sb_flash *f, int *at) {
  const head *best = NULL;
  *at = -1;
  for (int i = 0; i < f->sectors; i++) {
    const head *h = valid(f, i);
    if (h && (!best || (int32_t)(h->sequence - best->sequence) > 0)) best = h, *at = i;
  }
  return best;
}

bool store_load(const sb_flash *f, sb_settings *s) {
  int at;
  settings_defaults(s);
  const head *h = newest(f, &at);
  if (!h) return false;
  const uint8_t *p = (const uint8_t *)(h + 1), *end = p + h->length;
  uint8_t profiles = 0;
  while (p + 3 <= end) {
    uint8_t tag = p[0];
    size_t len = (size_t)(p[1] | p[2] << 8);
    p += 3;
    if (p + len > end) break;
#define TAKE(to) memcpy(to, p, len < sizeof *(to) ? len : sizeof *(to))
    if (tag == T_WIFI) TAKE(&s->wifi);
    if (tag == T_WIFI_BEFORE) TAKE(&s->wifi_before);
    if (tag == T_ACTIVE) TAKE(&s->profiles.active);
    if (tag == T_DOLBY) TAKE(&s->dolby);
    if (tag == T_SCOUT) TAKE(&s->scout);
    if (tag == T_PRESET && s->presets < PRESET_MAX) {
      sb_preset *e = &s->preset[s->presets++];
      TAKE(e);
      e->name[PROFILE_NAME] = 0;
    }
    if (tag == T_PROFILE && profiles < PROFILE_MAX) {
      sb_profile *f2 = &s->profiles.item[profiles++];
      memset(f2, 0, sizeof *f2);
      TAKE(f2);
      f2->name[PROFILE_NAME] = 0;
    }
#undef TAKE
    p += len;
  }
  if (profiles) s->profiles.count = profiles;
  if (s->profiles.active > s->profiles.count) s->profiles.active = s->profiles.count;
  s->wifi.ssid[32] = s->wifi_before.ssid[32] = s->wifi.pass[64] = s->wifi_before.pass[64] = 0;
  return true;
}

static uint8_t *put(uint8_t *p, uint8_t tag, const void *data, size_t len) {
  p[0] = tag;
  p[1] = (uint8_t)len;
  p[2] = (uint8_t)(len >> 8);
  memcpy(p + 3, data, len);
  return p + 3 + len;
}

_Static_assert(sizeof(head) + 2 * (3 + sizeof(sb_network)) + 3 * 4 + PROFILE_MAX * (3 + sizeof(sb_profile)) +
                   PRESET_MAX * (3 + sizeof(sb_preset)) <= STORE_SECTOR, "the settings must fit one sector");

bool store_save(const sb_flash *f, const sb_settings *s) {
  int at;
  const head *old = newest(f, &at);
  memset(block, 0xff, sizeof block);
  head h = {MAGIC, old ? old->sequence + 1 : 1, 0, 0};
  uint8_t *start = block + sizeof h, *p = start;
  p = put(p, T_WIFI, &s->wifi, sizeof s->wifi);
  p = put(p, T_WIFI_BEFORE, &s->wifi_before, sizeof s->wifi_before);
  p = put(p, T_DOLBY, &s->dolby, 1);
  p = put(p, T_SCOUT, &s->scout, 1);
  p = put(p, T_ACTIVE, &s->profiles.active, 1);
  for (int i = 0; i < s->profiles.count; i++) p = put(p, T_PROFILE, &s->profiles.item[i], sizeof(sb_profile));
  for (int i = 0; i < s->presets; i++) p = put(p, T_PRESET, &s->preset[i], sizeof(sb_preset));
  h.length = (uint32_t)(p - start);
  if (old && old->length == h.length && !memcmp(old + 1, start, h.length)) return true;  // nothing new: spare the flash
  h.crc = crc_of(&h, start);
  memcpy(block, &h, sizeof h);
  size_t len = (sizeof h + h.length + 255) & ~(size_t)255;
  for (int n = 1; n <= f->sectors; n++) {  // a worn-out sector is passed over, but never onto the block in use
    int to = (at + n) % f->sectors;
    if (to != at && f->write(f->ctx, to, block, len) && valid(f, to)) return true;
  }
  return false;
}
