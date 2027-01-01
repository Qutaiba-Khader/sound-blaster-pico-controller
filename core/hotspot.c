#include "hotspot.h"

#include <string.h>

static const uint8_t me[4] = {HOTSPOT_IP};
static const uint8_t cookie[4] = {0x63, 0x82, 0x53, 0x63};

enum { OPTIONS = 240, DISCOVER = 1, OFFER, REQUEST, DECLINE, ACK, NAK };

static const uint8_t *option(const uint8_t *in, size_t len, uint8_t code, uint8_t size) {
  for (size_t i = OPTIONS; i + 1 < len && in[i] != 255;) {
    if (!in[i]) {
      i++;
      continue;
    }
    if (i + 2 + in[i + 1] > len) return NULL;
    if (in[i] == code) return in[i + 1] >= size ? in + i + 2 : NULL;
    i += 2u + in[i + 1];
  }
  return NULL;
}

static int lease(hotspot_leases *l, const uint8_t *mac) {
  static const uint8_t none[6];
  for (int i = 0; i < HOTSPOT_LEASES; i++)
    if (!memcmp(l->mac[i], mac, 6)) return i;
  int i = 0;
  while (i < HOTSPOT_LEASES && memcmp(l->mac[i], none, 6)) i++;
  if (i == HOTSPOT_LEASES) {  // all given away: take the oldest
    i = l->next;
    l->next = (uint8_t)((l->next + 1) % HOTSPOT_LEASES);
  }
  memcpy(l->mac[i], mac, 6);
  return i;
}

size_t dhcp_answer(hotspot_leases *l, const uint8_t *in, size_t len, uint8_t *out, size_t cap) {
  if (len < OPTIONS + 3 || cap < 300 || in[0] != 1 || in[2] != 6 || memcmp(in + 236, cookie, 4)) return 0;
  const uint8_t *type = option(in, len, 53, 1), *server = option(in, len, 54, 4), *wish = option(in, len, 50, 4);
  if (!type || (*type != DISCOVER && *type != REQUEST)) return 0;
  if (server && memcmp(server, me, 4)) return 0;  // it chose another server
  uint8_t ip[4], kind = OFFER;
  memcpy(ip, me, 4);
  ip[3] = (uint8_t)(HOTSPOT_FIRST + lease(l, in + 28));
  if (*type == REQUEST) {
    if (!wish) wish = in + 12;  // renewing
    kind = memcmp(wish, ip, 4) ? NAK : ACK;
  }
  memset(out, 0, 300);
  memcpy(out, in, 12);  // operation, hardware, transaction, flags
  out[0] = 2;
  out[3] = 0;
  if (kind != NAK) memcpy(out + 16, ip, 4);
  memcpy(out + 24, in + 24, 4 + 16);
  memcpy(out + 236, cookie, 4);
  uint8_t *o = out + OPTIONS;
#define OPT(code, ...) do { const uint8_t v[] = {__VA_ARGS__}; *o++ = code; *o++ = sizeof v; memcpy(o, v, sizeof v); o += sizeof v; } while (0)
  OPT(53, kind);
  OPT(54, HOTSPOT_IP);
  if (kind != NAK) {
    OPT(51, 0, 1, 0x51, 0x80);  // one day
    OPT(1, 255, 255, 255, 0);
    OPT(3, HOTSPOT_IP);
    OPT(6, HOTSPOT_IP);
  }
  *o = 255;
  return 300;
}

size_t dns_answer(const uint8_t *in, size_t len, uint8_t *out, size_t cap) {
  if (len < 17 || in[2] & 0xf8 || in[4] || in[5] != 1) return 0;  // one plain question
  size_t i = 12;
  while (i < len && in[i]) {
    if (in[i] > 63) return 0;
    i += 1u + in[i];
  }
  size_t end = i + 5;  // the last label, type, class
  if (end > len || end + 16 > cap) return 0;
  bool a = !in[i + 1] && in[i + 2] == 1;
  memcpy(out, in, end);
  out[2] = (uint8_t)(0x84 | (in[2] & 1));
  out[3] = 0x80;
  memset(out + 6, 0, 6);
  if (!a) return end;
  out[7] = 1;
  const uint8_t record[16] = {0xc0, 12, 0, 1, 0, 1, 0, 0, 0, 10, 0, 4, HOTSPOT_IP};
  memcpy(out + end, record, 16);
  return end + 16;
}
