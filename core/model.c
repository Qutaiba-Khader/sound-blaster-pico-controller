#include "model.h"

#include <string.h>

#define ON(n, id) {n, K_FLOAT, 0x96, id, F_READ | F_SWITCH, 1, 0, 1}
#define LEVEL(n, id) {n, K_FLOAT, 0x96, id, F_READ, 100, 0, 100}
#define DB(n, id) {n, K_FLOAT, 0x96, id, F_READ, 10, -120, 120}  // tenths of a decibel

static const sb_setting g8[S_COUNT] = {
    [S_SURROUND_ON] = ON("surround_on", 0x00),
    [S_SURROUND] = LEVEL("surround", 0x01),
    [S_CRYSTALIZER_ON] = ON("crystalizer_on", 0x07),
    [S_CRYSTALIZER] = LEVEL("crystalizer", 0x08),
    [S_BASS_ON] = ON("bass_on", 0x18),
    [S_BASS] = LEVEL("bass", 0x19),
    [S_SMART_ON] = ON("smart_on", 0x04),
    [S_SMART] = LEVEL("smart", 0x05),
    [S_DIALOG_ON] = ON("dialog_on", 0x02),
    [S_DIALOG] = LEVEL("dialog", 0x03),
    [S_SMART_MODE] = {"smart_mode", K_FLOAT, 0x96, 0x06, F_READ, 1, 0, 2},  // 0 normal, 1 loud, 2 night
    [S_EQ_ON] = ON("eq_on", 0x09),
    [S_PREAMP] = DB("preamp", 0x0a),
    [S_BAND0 + 0] = DB("band0", 0x0b),  // 31 Hz
    [S_BAND0 + 1] = DB("band1", 0x0c),
    [S_BAND0 + 2] = DB("band2", 0x0d),
    [S_BAND0 + 3] = DB("band3", 0x0e),
    [S_BAND0 + 4] = DB("band4", 0x0f),
    [S_BAND0 + 5] = DB("band5", 0x10),
    [S_BAND0 + 6] = DB("band6", 0x11),
    [S_BAND0 + 7] = DB("band7", 0x12),
    [S_BAND0 + 8] = DB("band8", 0x13),
    [S_BAND0 + 9] = DB("band9", 0x14),  // 16 kHz
    [S_DOLBY] = {"dolby", K_DOLBY, 0x97, 0x02, 0, 1, 0, 2},
    [S_OUTPUT] = {"output", K_OUTPUT, 0, 0, F_READ, 1, 0, 1},
    [S_SCOUT] = {"scout", K_SCOUT, 0, 0, F_SWITCH, 1, 0, 1},
    [S_DIRECT] = {"direct", K_SWITCH, 0, 0x05, F_SWITCH | F_DROPS, 1, 0, 1},
    [S_LOGO] = {"logo", K_SWITCH, 0, 0x0e, F_SWITCH, 1, 0, 1},
    [S_VOLUME] = {"volume", K_VOLUME, 0, 0, F_READ, 1, 0, 100},
};

const sb_model model_g8 = {SB_VENDOR, 0x329b, "Sound Blaster G8", 4, g8};

static const sb_model *const models[] = {&model_g8};

const sb_model *model_find(uint16_t vid, uint16_t pid) {
  for (size_t i = 0; i < sizeof models / sizeof *models; i++)
    if (models[i]->vid == vid && models[i]->pid == pid) return models[i];
  return NULL;
}

int setting_by_name(const char *name, size_t len) {
  for (int i = 0; i < S_COUNT; i++)
    if (strlen(g8[i].name) == len && !memcmp(g8[i].name, name, len)) return i;
  return -1;
}
