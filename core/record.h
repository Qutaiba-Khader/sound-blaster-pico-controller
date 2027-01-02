// The flight recorder. The card occupies the only USB port, so there is no console: every USB step goes into RAM and
// leaves as text through /api/report. It survives a warm reset. Network names, passwords, addresses and serial numbers
// have no record type and never enter it.
#pragma once
#include "port.h"

typedef enum {
  REC_BOOT, REC_ATTACH, REC_DETACH, REC_DESCRIPTOR, REC_OUT, REC_IN, REC_CONTROL, REC_ANSWER, REC_STALL, REC_USB, REC_WIFI, REC_NOTE
} rec_type;

#define REC_FIRST 6144  // what happened first stays ...
#define REC_RING 16384  // ... the rest is overwritten by what is newer

typedef struct {
  uint32_t magic;
  uint16_t first_len, ring_at, ring_len;
  uint16_t last_at;  // newest record in the ring, for folding repeats
  bool has_last;
  uint32_t dropped;  // bytes that have left the ring: a report is read in pieces while new records come in
  uint8_t first[REC_FIRST], ring[REC_RING];
} sb_record;

void rec_init(sb_record *r, bool keep);  // keep = a warm reset: continue if the memory still makes sense
void rec_add(sb_record *r, uint32_t now, rec_type type, const void *data, size_t len);
void rec_note(sb_record *r, uint32_t now, const char *text);
// Writes the next lines of the report into `out`; *pos starts at 0 and stays good when records are added in between.
// Returns 0 at the end.
size_t rec_text(const sb_record *r, uint32_t *pos, char *out, size_t cap);
