#include "uac.h"

#include <string.h>

enum { AC_OUTPUT_TERMINAL = 3, AC_FEATURE_UNIT = 6 };
enum { AC_MIXER = 4, AC_SELECTOR = 5 };
#define MAX_UNITS 48

// The unit an entity takes its sound from; for one with several inputs, the first.
static uint8_t source_of(const uint8_t *d, uint8_t version) {
  switch (d[2]) {
    case AC_OUTPUT_TERMINAL: return d[0] > 7 ? d[7] : 0;
    case AC_FEATURE_UNIT: return d[0] > 4 ? d[4] : 0;
    case AC_MIXER:
    case AC_SELECTOR: return d[0] > 5 && d[4] ? d[5] : 0;
    case 7:  // UAC1 processing unit, UAC2 effect unit
      if (version == 2) return d[0] > 6 ? d[6] : 0;
      // fall through
    case 8:  // UAC1 extension unit, UAC2 processing unit
    case 9:  // UAC2 extension unit
      return d[0] > 7 && d[6] ? d[7] : 0;
    default: return 0;
  }
}

static bool volume_bit(const uint8_t *d, uint8_t version, uint8_t channel) {
  if (version == 1) {
    uint8_t size = d[5];
    size_t at = 6 + (size_t)channel * size;
    return size && at < d[0] && (d[at] & 0x02);
  }
  size_t at = 5 + (size_t)channel * 4;
  return at + 4 < d[0] && (d[at] & 0x0c) == 0x0c;  // readable and writable
}

uac_volume uac_find(const uint8_t *config, size_t len) {
  uac_volume v = {0};
  const uint8_t *unit[MAX_UNITS] = {0}, *out = NULL;
  size_t units = 0;
  bool control = false;
  for (size_t i = 0; i + 2 < len && config[i] >= 2 && i + config[i] <= len; i += config[i]) {
    const uint8_t *d = config + i;
    if (d[1] == 4 && d[0] >= 9) {  // interface
      control = d[5] == 1 && d[6] == 1;
      if (control && !v.version) {
        v.interface = d[2];
        v.version = d[7] == 0x20 ? 2 : 1;
      }
    } else if (d[1] == 0x24 && control && d[0] > 3 && units < MAX_UNITS) {
      unit[units++] = d;
      // Terminal types 0x03xx and 0x04xx are speakers, headphones and headsets; the first one is the main output.
      if (d[2] == AC_OUTPUT_TERMINAL && d[0] >= 9 && (d[5] == 3 || d[5] == 4) && !out) out = d;
    }
  }
  // Walk from the speaker backwards: the first volume control on the way acts on everything that is heard.
  for (int hops = 0; out && hops < MAX_UNITS; hops++) {
    if (out[2] == AC_FEATURE_UNIT) {
      if (volume_bit(out, v.version, 0)) v.found = true;
      while (!v.found && v.channels < 8 && volume_bit(out, v.version, v.channels + 1)) v.channels++;
      if (v.channels) v.found = true;
      if (v.found) {
        v.entity = out[3];
        return v;
      }
    }
    uint8_t from = source_of(out, v.version);
    out = NULL;
    for (size_t u = 0; from && u < units; u++)
      if (unit[u][2] >= 2 && unit[u][3] == from) out = unit[u];
  }
  return v;
}

sb_setup uac_request(const uac_volume *v, uac_what what, uint8_t channel) {
  sb_setup s = {what == UAC_SET ? 0x21 : 0xa1, 1, (uint16_t)(0x0200 | channel),
                (uint16_t)(v->entity << 8 | v->interface), 2};
  if (v->version == 1) {
    static const uint8_t code[] = {[UAC_MIN] = 0x82, [UAC_MAX] = 0x83, [UAC_GET] = 0x81, [UAC_SET] = 0x01};
    s.request = code[what];
  } else if (what == UAC_MIN || what == UAC_MAX) {
    s.request = 2;  // RANGE: count, then min, max, step
    s.length = 8;
  }
  return s;
}

bool uac_answer(const uac_volume *v, uac_what what, const uint8_t *d, size_t len, int16_t *raw) {
  size_t at = v->version == 2 && what == UAC_MIN ? 2 : v->version == 2 && what == UAC_MAX ? 4 : 0;
  if (at + 2 > len) return false;
  *raw = (int16_t)(d[at] | d[at + 1] << 8);
  return true;
}

// Percent runs evenly in decibels over the useful part of the range: below -60 dB there is nothing left to hear.
static int32_t floor_of(const uac_volume *v) {
  int32_t low = (int32_t)v->max - 60 * 256;
  return v->min > low ? v->min : low;
}

int16_t uac_to_percent(const uac_volume *v, int16_t raw) {
  int32_t low = floor_of(v), span = v->max - low;
  if (span <= 0 || raw <= low) return 0;
  return raw >= v->max ? 100 : (int16_t)(((raw - low) * 100 + span / 2) / span);
}

int16_t uac_from_percent(const uac_volume *v, int16_t p) {
  if (p <= 0) return v->min;
  if (p >= 100) return v->max;
  int32_t low = floor_of(v);
  return (int16_t)(low + (v->max - low) * p / 100);
}
