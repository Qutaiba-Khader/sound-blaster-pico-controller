// Sound modes (named sets of effects and equalizer values) and the owner's equalizer presets. The card keeps only the one
// set that plays now, without a name, so the lists live here. The built-in modes can be neither changed nor removed; the
// built-in presets are in the page.
#pragma once
#include "ctl.h"

#define PROFILE_MAX 12
#define PROFILE_NAME 20  // bytes, without the final zero

typedef struct {
  char name[PROFILE_NAME + 1];
  uint8_t icon;  // ICON_*
  uint8_t on;    // bit per effect, in the order of the settings; bit 5 = equalizer
  uint8_t level[FX_COUNT];
  uint8_t smart_mode;
  int16_t preamp, band[BANDS];  // tenths of a decibel
} sb_profile;

typedef struct {
  char name[PROFILE_NAME + 1];
  int16_t band[BANDS];  // tenths of a decibel
} sb_preset;

enum { ICON_OWN, ICON_MOVIE, ICON_GAME, ICON_MUSIC, ICON_STEPS, ICON_OFF };

typedef struct {
  sb_profile item[PROFILE_MAX];
  uint8_t count, active;  // active = count: none chosen yet
} sb_profiles;

void profiles_defaults(sb_profiles *p);
void profiles_apply(sb_profiles *p, int i, sb_ctl *c, uint32_t now);
bool profiles_capture(const sb_ctl *c, sb_profile *out);  // the values that play now; false = not known yet
bool profiles_changed(const sb_profiles *p, const sb_ctl *c);  // the card no longer plays what the active one says
int profiles_find(const sb_profiles *p, const char *name);     // name without regard to case, blanks or -_ ; or "3"
int profiles_add(sb_profiles *p, const sb_profile *from, const char *name);  // -1 = full
bool profiles_remove(sb_profiles *p, int i);  // only what the owner made
void profiles_insert(sb_profiles *p, int i, const sb_profile *from);  // puts a removed one back
bool profile_name(char to[PROFILE_NAME + 1], const char *name);  // false = nothing readable in it
