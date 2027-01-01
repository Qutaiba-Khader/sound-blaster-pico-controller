// Where things live in the 2 MB of flash, and the life of a firmware image. Shared by the bootloader, the update
// receiver and tools/image.py (which reads the numbers from this file).
//
//   upload -> STAGING, state PENDING -> the bootloader copies APP to BACKUP and STAGING to APP, state TRIAL -> the page
//   is opened once: state GOOD. Three starts without anybody reaching the page: the bootloader brings BACKUP back.
#pragma once
#include "port.h"

#define IMG_BOOT_SIZE 0x4000
#define IMG_SLOT_SIZE 0xA0000
#define IMG_APP 0x004000
#define IMG_STAGING 0x0A4000
#define IMG_BACKUP 0x144000
#define IMG_STATE 0x1E4000  // two sectors
#define IMG_SETTINGS 0x1F4000
#define IMG_SETTINGS_SECTORS 8
#define IMG_HEADER 256  // in front of the vector table, in place of the unused second-stage boot code

#define IMG_MAGIC 0x49504253u  // "SBPI"
#define IMG_BOARD 0x77303231u  // "120w": Pico W

#define FLASH_SECTOR 4096
#define FLASH_PAGE 256

typedef struct {
  uint32_t magic, board, size;  // size = bytes after the header
  uint32_t crc;                 // of those bytes
  char version[32];
  uint32_t header_crc;  // of everything above
} img_header;

typedef struct {
  const uint8_t *base;  // the whole flash, readable
  void (*erase)(void *ctx, uint32_t at, uint32_t len);
  void (*program)(void *ctx, uint32_t at, const uint8_t *data, uint32_t len);
  void (*alive)(void *ctx);  // called between sectors: feed the watchdog, poll the network; may be NULL
  void *ctx;
} img_flash;

typedef enum { IMG_GOOD, IMG_PENDING, IMG_TRIAL } img_phase;
typedef struct {
  img_phase phase;
  uint8_t starts;     // during TRIAL
  uint8_t rolled_back;  // the last update was taken back
} img_state;

img_state img_state_read(const img_flash *f);
void img_state_write(const img_flash *f, img_state s);

bool img_header_ok(const img_header *h);
bool img_valid(const img_flash *f, uint32_t slot);
bool img_same(const img_flash *f, uint32_t a, uint32_t b);
bool img_copy(const img_flash *f, uint32_t from, uint32_t to);

// The bootloader's whole decision. True = start the image in the APP slot; false = there is none, go to USB boot mode.
bool img_boot(const img_flash *f);

// Receiving an update, in pieces of any size.
typedef struct {
  uint32_t total, got;
  uint8_t page[FLASH_SECTOR];
  img_header header;
  const char *error;  // plain words for the page
  bool active;
} img_upload;

bool img_upload_begin(img_upload *u, const img_flash *f, uint32_t total);
bool img_upload_data(img_upload *u, const img_flash *f, const uint8_t *data, size_t len);
bool img_upload_end(img_upload *u, const img_flash *f);  // true = PENDING: restart now
