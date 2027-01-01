#include "proto.h"

#include <math.h>
#include <string.h>

#define HEAD 0x5a

static uint8_t frame(uint8_t out[SB_REPORT_LEN], const uint8_t *bytes, size_t n) {
  memset(out, 0, SB_REPORT_LEN);
  out[0] = HEAD;
  memcpy(out + 1, bytes, n);
  return bytes[0];
}
#define FRAME(out, ...) frame(out, (const uint8_t[]){__VA_ARGS__}, sizeof((const uint8_t[]){__VA_ARGS__}))

static const uint8_t dolby_code[] = {[DOLBY_NORMAL] = 2, [DOLBY_FULL] = 1, [DOLBY_NIGHT] = 3};

uint8_t proto_set(const sb_setting *s, int16_t value, uint8_t out[SB_REPORT_LEN]) {
  if (value < s->min) value = s->min;
  if (value > s->max) value = s->max;
  switch (s->kind) {
    case K_FLOAT:
    case K_DOLBY: {
      float f = s->kind == K_DOLBY ? dolby_code[value] : (float)value / s->div;
      uint8_t cmd = FRAME(out, 0x12, 7, 1, s->ns, s->id);
      memcpy(out + 6, &f, 4);  // little-endian IEEE 754, as on the wire
      return cmd;
    }
    case K_SCOUT: return FRAME(out, 0x26, 5, 7, 2, 0, (uint8_t)value, 0);
    case K_SWITCH: return FRAME(out, 0x39, 3, 0, s->id, (uint8_t)value);
    case K_OUTPUT: return FRAME(out, 0x2c, 5, 0, value == OUT_HEADPHONES ? 4 : 2);
    default: return 0;
  }
}

uint8_t proto_get(const sb_setting *s, uint8_t out[SB_REPORT_LEN]) {
  if (s->kind == K_FLOAT) return FRAME(out, 0x11, 3, 1, s->ns, s->id);
  if (s->kind == K_OUTPUT) return FRAME(out, 0x2c, 1, 1);
  return 0;
}

uint8_t proto_get_version(uint8_t out[SB_REPORT_LEN]) { return FRAME(out, 0x09, 1, 2); }

// Never try other 39 01 .. or 39 04 .. requests: one of them wedged a real card until it was unplugged.
uint8_t proto_get_switches(uint8_t out[SB_REPORT_LEN]) { return FRAME(out, 0x39, 5, 1, 0x20, 0, 0, 0); }

sb_reply proto_parse(const uint8_t *r, size_t len) {
  sb_reply a = {.kind = R_OTHER};
  if (len < 5 || r[0] != HEAD) return a;
  a.cmd = r[1];
  if (r[1] & 0x80) {
    a.kind = R_REJECT;
    a.cmd &= 0x7f;
  } else if (r[1] == 0x02) {
    a.cmd = r[3];
    a.kind = r[4] ? R_REJECT : R_ACK;
  } else if (r[1] == 0x11 && r[2] >= 8) {
    a.kind = R_PARAMS;
    a.count = (uint8_t)((r[2] - 2) / 6);
  } else if (r[1] == 0x2c && r[3] == 1 && (r[4] == 2 || r[4] == 4)) {
    a.kind = R_OUTPUT;
    a.value = r[4] == 4 ? OUT_HEADPHONES : OUT_SPEAKERS;
  } else if (r[1] == 0x39 && r[2] == 5 && r[3] == 1) {
    a.kind = R_SWITCHES;
    a.value = !!(r[4] & 0x20);
    a.logo = !!(r[5] & 0x40);
  } else if (r[1] == 0x09 && r[3] == 2) {  // 5a 09 12 02 10 "1.2.250819.0903"
    a.kind = R_VERSION;
    size_t n = 0;
    for (size_t i = 4; i < len && n < sizeof a.text - 1; i++) {
      if ((r[i] >= '0' && r[i] <= '9') || r[i] == '.') a.text[n++] = (char)r[i];
      else if (n) break;
    }
  }
  return a;
}

bool proto_param(const uint8_t *r, size_t len, int i, uint8_t *ns, uint8_t *id, float *value) {
  size_t at = 5 + 6 * (size_t)i;
  if (i < 0 || at + 6 > len) return false;
  *ns = r[at];
  *id = r[at + 1];
  memcpy(value, r + at + 2, 4);
  return isfinite(*value);
}

int16_t proto_from_float(const sb_setting *s, float value) {
  if (s->kind == K_DOLBY) {
    for (int16_t i = 0; i < 3; i++)
      if (lroundf(value) == dolby_code[i]) return i;
    return DOLBY_NORMAL;
  }
  float v = value * s->div;
  if (v <= s->min) return s->min;
  if (v >= s->max) return s->max;
  return (int16_t)lroundf(v);
}
