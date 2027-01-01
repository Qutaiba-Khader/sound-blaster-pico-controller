// What a Sound Blaster model can do, as data. Supporting another model of the same family means another table in
// model.c, not new code. See docs/ADDING-A-DEVICE.md.
#pragma once
#include "port.h"

enum {  // every setting the page, the links and the profiles know
  S_SURROUND_ON, S_SURROUND, S_CRYSTALIZER_ON, S_CRYSTALIZER, S_BASS_ON, S_BASS, S_SMART_ON, S_SMART,
  S_DIALOG_ON, S_DIALOG, S_SMART_MODE,
  S_EQ_ON, S_PREAMP, S_BAND0, S_BAND9 = S_BAND0 + 9,
  S_DOLBY, S_OUTPUT, S_SCOUT, S_DIRECT, S_LOGO, S_VOLUME,
  S_COUNT
};
#define FX_COUNT 5  // the on/level pairs at the start of the list
#define BANDS 10

enum { OUT_SPEAKERS, OUT_HEADPHONES };
enum { DOLBY_NORMAL, DOLBY_FULL, DOLBY_NIGHT };

typedef enum {
  K_NONE,    // the model does not have it
  K_FLOAT,   // 5a 12: float parameter `id` in namespace `ns`, value / div
  K_DOLBY,   // as K_FLOAT, with the card's own numbering
  K_SCOUT,   // 5a 26
  K_SWITCH,  // 5a 39: device switch `id`
  K_OUTPUT,  // 5a 2c
  K_VOLUME,  // USB Audio Class volume, when the card offers one
} sb_kind;

enum {
  F_READ = 1,    // its value can be asked for
  F_SWITCH = 2,  // on/off
  F_DROPS = 4,   // changing it makes the card leave the bus and come back
};

typedef struct {
  const char *name;  // in the API: /api/set?name=value
  uint8_t kind, ns, id, flags, div;
  int16_t min, max;
} sb_setting;

typedef struct {
  uint16_t vid, pid;
  const char *name;
  uint8_t control_interface;
  const sb_setting *settings;  // S_COUNT entries
} sb_model;

#define SB_VENDOR 0x041e
const sb_model *model_find(uint16_t vid, uint16_t pid);  // NULL = unknown: the card is only listened to
int setting_by_name(const char *name, size_t len);       // -1 = no such name
extern const sb_model model_g8;
