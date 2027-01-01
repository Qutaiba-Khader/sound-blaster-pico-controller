// Sound modes: named sets of effects and equalizer values. The card keeps only the one set that plays now, without a
// name, so the list lives here.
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
bool profiles_rename(sb_profiles *p, int i, const char *name);
int profiles_add(sb_profiles *p, const sb_profile *from, const char *name);  // -1 = full
bool profiles_remove(sb_profiles *p, int i);
