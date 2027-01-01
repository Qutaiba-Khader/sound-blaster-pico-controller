#include "image.h"

#include <string.h>

#define STATE_MAGIC 0x54504253u  // "SBPT"
#define STATE_PAGES (2 * FLASH_SECTOR / FLASH_PAGE)
#define MAX_STARTS 3

typedef struct {
  uint32_t magic, sequence;
  uint8_t phase, starts, rolled_back, spare;
  uint32_t check;
} state_page;

static uint32_t crc32(uint32_t crc, const uint8_t *p, size_t len) {
  static const uint32_t t[16] = {0x00000000, 0x1db71064, 0x3b6e20c8, 0x26d930ac, 0x76dc4190, 0x6b6b51f4,
                                 0x4db26158, 0x5005713c, 0xedb88320, 0xf00f9344, 0xd6d6a3e8, 0xcb61b38c,
                                 0x9b64c2b0, 0x86d3d2d4, 0xa00ae278, 0xbdbdf21c};
  crc = ~crc;
  while (len--) {
    crc ^= *p++;
    crc = crc >> 4 ^ t[crc & 15];
    crc = crc >> 4 ^ t[crc & 15];
  }
  return ~crc;
}

static void alive(const img_flash *f) {
  if (f->alive) f->alive(f->ctx);
}

static const state_page *state_at(const img_flash *f, int i) {
  const state_page *p = (const void *)(f->base + IMG_STATE + (uint32_t)i * FLASH_PAGE);
  return p->magic == STATE_MAGIC && p->check == crc32(0, (const uint8_t *)p, offsetof(state_page, check)) ? p : NULL;
}

static int state_newest(const img_flash *f) {
  int best = -1;
  for (int i = 0; i < STATE_PAGES; i++) {
    const state_page *p = state_at(f, i);
    if (p && (best < 0 || (int32_t)(p->sequence - state_at(f, best)->sequence) > 0)) best = i;
  }
  return best;
}

img_state img_state_read(const img_flash *f) {
  int i = state_newest(f);
  if (i < 0) return (img_state){IMG_GOOD, 0, 0};
  const state_page *p = state_at(f, i);
  return (img_state){(img_phase)p->phase, p->starts, p->rolled_back};
}

// One page per change; a sector is erased only when the newest page is in the other one, so a power cut never loses it.
void img_state_write(const img_flash *f, img_state s) {
  const uint32_t per_sector = FLASH_SECTOR / FLASH_PAGE;
  int newest = state_newest(f);
  state_page p = {STATE_MAGIC, newest < 0 ? 1 : state_at(f, newest)->sequence + 1, (uint8_t)s.phase, s.starts, s.rolled_back, 0, 0};
  p.check = crc32(0, (const uint8_t *)&p, offsetof(state_page, check));
  uint8_t page[FLASH_PAGE];
  memset(page, 0xff, sizeof page);
  memcpy(page, &p, sizeof p);
  uint32_t next = newest < 0 ? 0 : (uint32_t)(newest + 1) % STATE_PAGES;
  for (int n = 0; n < STATE_PAGES; n++, next = (next + 1) % STATE_PAGES) {
    uint32_t at = IMG_STATE + next * FLASH_PAGE;
    if (next % per_sector == 0) {
      f->erase(f->ctx, at, FLASH_SECTOR);
    } else {  // a page half written before a power cut cannot be used again
      bool blank = true;
      for (int i = 0; i < FLASH_PAGE; i++) blank &= f->base[at + (uint32_t)i] == 0xff;
      if (!blank) continue;
    }
    f->program(f->ctx, at, page, FLASH_PAGE);
    if (state_at(f, (int)next)) return;
  }
}

bool img_header_ok(const img_header *h) {
  return h->magic == IMG_MAGIC && h->board == IMG_BOARD && h->size >= 512 && h->size <= IMG_SLOT_SIZE - IMG_HEADER &&
         h->header_crc == crc32(0, (const uint8_t *)h, offsetof(img_header, header_crc));
}

bool img_valid(const img_flash *f, uint32_t slot) {
  const img_header *h = (const void *)(f->base + slot);
  if (!img_header_ok(h)) return false;
  const uint8_t *p = f->base + slot + IMG_HEADER;
  // The vector table: stack in RAM, entry inside the app slot.
  uint32_t v[2];
  memcpy(v, p, 8);
  if (v[0] >> 20 != 0x200 || v[1] < 0x10000000u + IMG_APP || v[1] >= 0x10000000u + IMG_APP + IMG_SLOT_SIZE) return false;
  uint32_t crc = 0;
  for (uint32_t i = 0; i < h->size; i += FLASH_SECTOR) {
    crc = crc32(crc, p + i, h->size - i < FLASH_SECTOR ? h->size - i : FLASH_SECTOR);
    if (!(i & 0xffff)) alive(f);
  }
  return crc == h->crc;
}

bool img_same(const img_flash *f, uint32_t a, uint32_t b) {
  return !memcmp(f->base + a, f->base + b, sizeof(img_header));
}

// The header goes last: until then the target is not a valid image, so a cut copy is always seen.
bool img_copy(const img_flash *f, uint32_t from, uint32_t to) {
  const img_header *h = (const void *)(f->base + from);
  uint32_t size = (h->size + IMG_HEADER + FLASH_SECTOR - 1) & ~(uint32_t)(FLASH_SECTOR - 1);
  uint8_t page[FLASH_PAGE];
  f->erase(f->ctx, to, FLASH_SECTOR);
  for (uint32_t s = FLASH_SECTOR; s < size + FLASH_SECTOR; s += FLASH_SECTOR) {
    uint32_t at = s % size;  // sector 0 last
    if (at) f->erase(f->ctx, to + at, FLASH_SECTOR);
    for (uint32_t i = at ? 0 : FLASH_PAGE; i < FLASH_SECTOR; i += FLASH_PAGE) {
      memcpy(page, f->base + from + at + i, FLASH_PAGE);  // the flash cannot be read while it is written
      f->program(f->ctx, to + at + i, page, FLASH_PAGE);
    }
    alive(f);
  }
  memcpy(page, f->base + from, FLASH_PAGE);
  f->program(f->ctx, to, page, FLASH_PAGE);
  return img_valid(f, to);
}

bool img_boot(const img_flash *f) {
  img_state s = img_state_read(f);
  if (s.phase == IMG_PENDING) {
    bool fresh = img_valid(f, IMG_STAGING);
    // After a power cut in the middle APP may be damaged already; then BACKUP holds it.
    if (fresh && img_valid(f, IMG_APP) && !img_same(f, IMG_APP, IMG_BACKUP) && !img_same(f, IMG_APP, IMG_STAGING))
      img_copy(f, IMG_APP, IMG_BACKUP);
    if (fresh && img_copy(f, IMG_STAGING, IMG_APP)) s = (img_state){IMG_TRIAL, 0, 0};
    else s = (img_state){IMG_GOOD, 0, 1};
    img_state_write(f, s);
  }
  if (s.phase == IMG_TRIAL) {
    if (s.starts < MAX_STARTS) {
      s.starts++;
      img_state_write(f, s);
    } else if (img_valid(f, IMG_BACKUP)) {
      if (img_copy(f, IMG_BACKUP, IMG_APP)) img_state_write(f, (img_state){IMG_GOOD, 0, 1});
    } else {
      img_state_write(f, (img_state){IMG_GOOD, 0, 0});  // nothing to go back to
    }
  }
  if (img_valid(f, IMG_APP)) return true;
  // Damaged, or a copy was cut short: take whatever whole image there is.
  if (img_valid(f, IMG_BACKUP) && img_copy(f, IMG_BACKUP, IMG_APP)) return true;
  return img_valid(f, IMG_STAGING) && img_copy(f, IMG_STAGING, IMG_APP);
}

// --- receiving

static bool fail(img_upload *u, const char *why) {
  u->error = why;
  u->active = false;
  return false;
}

bool img_upload_begin(img_upload *u, const img_flash *f, uint32_t total) {
  u->got = 0;
  u->total = total;
  u->error = NULL;
  u->active = true;
  if (total < IMG_HEADER + 512 || total > IMG_SLOT_SIZE) return fail(u, "This is not an update file for this device.");
  if (img_state_read(f).phase != IMG_GOOD) return fail(u, "The last update is still being tried. Open the page once, then try again.");
  return true;
}

bool img_upload_data(img_upload *u, const img_flash *f, const uint8_t *data, size_t len) {
  if (!u->active) return false;
  while (len) {
    uint32_t in = u->got % FLASH_SECTOR, n = FLASH_SECTOR - in;
    if (n > len) n = (uint32_t)len;
    if (n > u->total - u->got) return fail(u, "The file is longer than announced.");
    if (!n) return fail(u, "The file is longer than announced.");
    memcpy(u->page + in, data, n);
    u->got += n;
    data += n;
    len -= n;
    if (u->got == IMG_HEADER || (u->got > IMG_HEADER && u->got - n < IMG_HEADER)) {
      memcpy(&u->header, u->page, sizeof u->header);
      if (!img_header_ok(&u->header) || u->header.size + IMG_HEADER != u->total)
        return fail(u, "This is not an update file for this device.");
    }
    if (u->got % FLASH_SECTOR && u->got != u->total) continue;
    uint32_t at = (u->got - 1) / FLASH_SECTOR * FLASH_SECTOR, used = u->got - at;
    memset(u->page + used, 0xff, FLASH_SECTOR - used);
    if (!at) memset(u->page, 0xff, IMG_HEADER);  // the header is written at the very end
    f->erase(f->ctx, IMG_STAGING + at, FLASH_SECTOR);
    for (uint32_t i = 0; i < FLASH_SECTOR; i += FLASH_PAGE)
      if (at + i >= IMG_HEADER) f->program(f->ctx, IMG_STAGING + at + i, u->page + i, FLASH_PAGE);
  }
  return true;
}

bool img_upload_end(img_upload *u, const img_flash *f) {
  if (!u->active) return false;
  if (u->got != u->total) return fail(u, "The upload was cut off. Nothing was changed.");
  uint8_t page[FLASH_PAGE];
  memset(page, 0, sizeof page);
  memcpy(page, &u->header, sizeof u->header);
  f->program(f->ctx, IMG_STAGING, page, FLASH_PAGE);
  if (!img_valid(f, IMG_STAGING)) return fail(u, "The file arrived damaged. Nothing was changed.");
  img_state_write(f, (img_state){IMG_PENDING, 0, 0});
  u->active = false;
  return true;
}
