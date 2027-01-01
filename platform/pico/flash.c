#include "flash.h"

#include <string.h>

#include "hardware/flash.h"
#include "hardware/sync.h"
#include "hardware/watchdog.h"

// Nothing else may read the flash meanwhile: interrupts off, and the second core is not used.
static void erase(void *ctx, uint32_t at, uint32_t len) {
  (void)ctx;
  uint32_t irq = save_and_disable_interrupts();
  flash_range_erase(at, len);
  restore_interrupts(irq);
}

static void program(void *ctx, uint32_t at, const uint8_t *data, uint32_t len) {
  (void)ctx;
  uint32_t irq = save_and_disable_interrupts();
  flash_range_program(at, data, len);
  restore_interrupts(irq);
}

static void alive(void *ctx) {
  (void)ctx;
  watchdog_update();
}

static bool save(void *ctx, int sector, const uint8_t *data, size_t len) {
  uint32_t at = IMG_SETTINGS + (uint32_t)sector * FLASH_SECTOR;
  erase(ctx, at, FLASH_SECTOR);
  program(ctx, at, data, len);
  return !memcmp((const uint8_t *)XIP_BASE + at, data, len);
}

const sb_flash *flash_settings(void) {
  static const sb_flash f = {(const uint8_t *)XIP_BASE + IMG_SETTINGS, IMG_SETTINGS_SECTORS, save, NULL};
  return &f;
}

const img_flash *flash_images(void) {
  static const img_flash f = {(const uint8_t *)XIP_BASE, erase, program, alive, NULL};
  return &f;
}
