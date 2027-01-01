// A pretend Sound Blaster G8 behind the same seam as the real USB port, on whatever clock the caller uses. It answers
// like the card in docs/PROTOCOL.md, and it can be told to misbehave.
#pragma once
#include "ctl.h"

typedef struct {
  sb_ctl *ctl;
  sb_port port;
  bool plugged, present;
  uint32_t now;
  float param[3][256];  // namespaces 95, 96, 97
  uint8_t scout, direct, logo, output;  // 2 speakers, 4 headphones
  int16_t volume[2];
  uint8_t uac;  // 0 = no volume control, 1, 2
  // misbehaviour
  uint32_t delay;       // ms before an answer
  uint32_t slow;        // ms before a transfer ends
  bool no_switches, no_reads;  // does not know these questions
  bool busy;            // one transfer at a time, as on the real port
  int silent;           // swallow this many answers
  int stall;            // refuse this many transfers on USB
  uint8_t reject;       // refuse this command byte ...
  int reject_count;     // ... this many times
  bool deaf;            // never answers
  uint32_t absence;     // ms away after a Direct Mode change
  uint32_t dump_every;  // unasked parameter reports, 0 = none
  // what happened
  int sent, direct_changes;
  uint8_t log[4096][SB_REPORT_LEN];
  // internal
  struct { uint32_t at; uint8_t kind, len; uint8_t data[SB_REPORT_LEN]; } queue[64];
  int queued;
  uint32_t leave_at, back_at, dump_at;
  sb_setup setup;
} fake_card;

void fake_init(fake_card *f, sb_ctl *ctl);
void fake_plug(fake_card *f, uint32_t now);
void fake_unplug(fake_card *f, uint32_t now);
void fake_tick(fake_card *f, uint32_t now);
void fake_dump(fake_card *f, uint32_t now);  // what the card sends when something was turned on it
size_t fake_descriptor(const fake_card *f, uint8_t *out);
