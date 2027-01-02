#include "profiles.h"

#include <stdio.h>
#include <string.h>

#define EQ_BIT (1u << FX_COUNT)
#define WISH_MS 30000

// Starting values from g8-companion-linux (MIT, (c) 2026 Real-Serph). Levels: surround, crystalizer, bass, smart, dialog.
static const sb_profile defaults[] = {
    {"Movies", ICON_MOVIE, 0x3f, {35, 35, 20, 10, 25}, 0, 0, {30, 30, 10, 0, -10, 10, 20, 10, 0, 0}},
    {"Games", ICON_GAME, 0x37, {25, 45, 15, 0, 10}, 0, 0, {-40, -30, -20, -10, 10, 20, 30, 20, -10, -20}},
    {"Music", ICON_MUSIC, 0x26, {0, 30, 18, 0, 0}, 0, 0, {20, 20, 10, 0, 0, 10, 10, 0, 10, 10}},
    {"Footsteps", ICON_STEPS, 0x33, {15, 30, 0, 0, 15}, 0, 0, {-40, -30, -20, -10, 10, 20, 30, 20, -10, -20}},
    {"No effects", ICON_OFF, 0x00, {0, 0, 0, 0, 0}, 0, 0, {0}},
};

void profiles_defaults(sb_profiles *p) {
  memset(p, 0, sizeof *p);
  memcpy(p->item, defaults, sizeof defaults);
  p->count = p->active = sizeof defaults / sizeof *defaults;
}

void profiles_apply(sb_profiles *p, int i, sb_ctl *c, uint32_t now) {
  if (i < 0 || i >= p->count) return;
  const sb_profile *f = &p->item[i];
  p->active = (uint8_t)i;
  ctl_want(c, S_DIRECT, 0, WISH_MS, now);
  ctl_want(c, S_SCOUT, 0, WISH_MS, now);
  for (int k = 0; k < FX_COUNT; k++) {
    bool on = f->on >> k & 1;
    if (on) ctl_want(c, 2 * k + 1, f->level[k], WISH_MS, now);
    ctl_want(c, 2 * k, on, WISH_MS, now);
  }
  if (f->on >> 3 & 1) ctl_want(c, S_SMART_MODE, f->smart_mode, WISH_MS, now);
  bool eq = f->on & EQ_BIT;
  if (eq) {
    ctl_want(c, S_PREAMP, f->preamp, WISH_MS, now);
    for (int b = 0; b < BANDS; b++) ctl_want(c, S_BAND0 + b, f->band[b], WISH_MS, now);
  }
  ctl_want(c, S_EQ_ON, eq, WISH_MS, now);
  c->revision++;
}

bool profiles_capture(const sb_ctl *c, sb_profile *f) {
  int16_t v;
  memset(f, 0, sizeof *f);
  for (int k = 0; k < FX_COUNT; k++) {
    if (!ctl_value(c, 2 * k, &v)) return false;
    f->on |= (uint8_t)(!!v << k);
    if (!ctl_value(c, 2 * k + 1, &v)) return false;
    f->level[k] = (uint8_t)v;
  }
  if (!ctl_value(c, S_EQ_ON, &v)) return false;
  if (v) f->on |= EQ_BIT;
  if (ctl_value(c, S_SMART_MODE, &v)) f->smart_mode = (uint8_t)v;
  if (ctl_value(c, S_PREAMP, &v)) f->preamp = v;
  for (int b = 0; b < BANDS; b++) {
    if (!ctl_value(c, S_BAND0 + b, &v)) return false;
    f->band[b] = v;
  }
  return true;
}

bool profiles_changed(const sb_profiles *p, const sb_ctl *c) {
  sb_profile now;
  if (p->active >= p->count || !profiles_capture(c, &now)) return false;
  const sb_profile *f = &p->item[p->active];
  if (now.on != f->on) return true;
  for (int k = 0; k < FX_COUNT; k++)  // the level of an effect that is off is not heard
    if (f->on >> k & 1 && now.level[k] != f->level[k]) return true;
  if (!(f->on & EQ_BIT)) return false;
  return now.preamp != f->preamp || memcmp(now.band, f->band, sizeof now.band);
}

static char plain(char ch) { return ch >= 'A' && ch <= 'Z' ? (char)(ch + 32) : ch; }
static bool same_name(const char *a, const char *b) {
  for (;; a++, b++) {
    while (*a == ' ' || *a == '-' || *a == '_') a++;
    while (*b == ' ' || *b == '-' || *b == '_') b++;
    if (plain(*a) != plain(*b)) return false;
    if (!*a) return true;
  }
}

int profiles_find(const sb_profiles *p, const char *name) {
  for (int i = 0; i < p->count; i++)
    if (same_name(p->item[i].name, name)) return i;
  int n = 0;
  const char *s = name;
  for (; *s >= '0' && *s <= '9' && n < 100; s++) n = n * 10 + *s - '0';
  return s != name && !*s && n >= 1 && n <= p->count ? n - 1 : -1;
}

// Cuts at a whole UTF-8 character and drops control characters.
bool profile_name(char to[PROFILE_NAME + 1], const char *name) {
  char out[PROFILE_NAME + 1];
  size_t n = 0;
  while (*name == ' ') name++;
  for (; *name && n < PROFILE_NAME; name++)
    if ((uint8_t)*name >= 32 && *name != 127) out[n++] = *name;
  if (*name)
    while (n && ((uint8_t)*name & 0xc0) == 0x80) name--, n--;
  while (n && out[n - 1] == ' ') n--;
  if (!n) return false;
  out[n] = 0;
  memcpy(to, out, n + 1);
  return true;
}

int profiles_add(sb_profiles *p, const sb_profile *from, const char *name) {
  if (p->count >= PROFILE_MAX) return -1;
  sb_profile *f = &p->item[p->count];
  *f = *from;
  f->icon = ICON_OWN;
  if (!name || !profile_name(f->name, name)) snprintf(f->name, sizeof f->name, "Mode %d", p->count + 1);
  p->active = p->count++;
  return p->active;
}

bool profiles_remove(sb_profiles *p, int i) {
  if (i < 0 || i >= p->count || p->item[i].icon != ICON_OWN) return false;
  memmove(&p->item[i], &p->item[i + 1], sizeof *p->item * (size_t)(p->count - i - 1));
  p->count--;
  if (p->active == i) p->active = p->count;
  else if (p->active > i) p->active--;
  return true;
}

void profiles_insert(sb_profiles *p, int i, const sb_profile *from) {
  if (p->count >= PROFILE_MAX) return;
  if (i > p->count) i = p->count;
  if (p->active >= i) p->active++;
  memmove(&p->item[i + 1], &p->item[i], sizeof *p->item * (size_t)(p->count - i));
  p->item[i] = *from;
  p->count++;
}
