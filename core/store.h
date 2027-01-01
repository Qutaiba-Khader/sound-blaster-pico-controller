// Everything that must survive a power cut: one block, written in turn to the sectors of a small ring. A cut during a
// write loses that write only; the block before it stays valid.
#pragma once
#include "profiles.h"

#define STORE_SECTOR 4096
#define HOME_MAX 16

// The cards the Home page can show; the numbers are stored, so never renumber them.
enum { HOME_MODES = 1, HOME_EQ, HOME_SCOUT, HOME_DIRECT, HOME_BASS, HOME_SURROUND, HOME_CRYSTALIZER, HOME_SMART,
       HOME_DIALOG, HOME_DOLBY, HOME_LOGO, HOME_LAST = HOME_LOGO };

typedef struct {
  char ssid[33], pass[65];
} sb_network;

typedef struct {
  sb_network wifi, wifi_before;  // empty ssid = none
  sb_profiles profiles;
  uint8_t home[HOME_MAX], home_count;  // the cards on the Home page, in order
} sb_settings;

typedef struct {
  const uint8_t *base;  // `sectors` * STORE_SECTOR readable bytes
  int sectors;
  // Erases the sector and writes `len` bytes (a multiple of 256); false = it does not read back.
  bool (*write)(void *ctx, int sector, const uint8_t *data, size_t len);
  void *ctx;
} sb_flash;

void settings_defaults(sb_settings *s);
bool store_load(const sb_flash *f, sb_settings *s);  // false = nothing valid: the defaults were filled in
bool store_save(const sb_flash *f, const sb_settings *s);
uint32_t sb_crc32(uint32_t crc, const void *data, size_t len);  // start with 0
