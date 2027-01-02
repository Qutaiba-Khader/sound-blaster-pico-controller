// The controller. Nobody "sends a command": the page, the links and the profiles only write a wish (ctl_want), and
// ctl_tick() compares the wishes with what the card last said and closes the difference, one transfer at a time.
#pragma once
#include "model.h"
#include "proto.h"
#include "uac.h"

typedef enum {
  CARD_ABSENT,     // nothing on USB
  CARD_SWITCHING,  // gone for a moment because we asked for it (Direct Mode)
  CARD_UNKNOWN,    // something without a model table: listened to, never written to
  CARD_STARTING,   // attached, reading its values
  CARD_SILENT,     // attached, but it does not answer
  CARD_READY,
} card_state;

enum { V_UNKNOWN, V_ASSUMED, V_CONFIRMED };  // where a value comes from: nowhere, our last accepted command, the card

typedef struct {
  int16_t value, wanted, sent;
  uint8_t origin;
  bool want, refused, unreadable;
  uint8_t tries;
  uint32_t want_at, until, sent_at, seen_at;
} ctl_row;

typedef enum { OP_NONE, OP_SET, OP_GET, OP_VERSION, OP_SWITCHES, OP_VOL_MIN, OP_VOL_MAX, OP_VOL_GET, OP_VOL_SET } ctl_op;

typedef struct {
  const sb_model *model;
  const sb_port *port;
  card_state state;
  ctl_row row[S_COUNT];
  char version[24];
  uint16_t vid, pid;
  uint32_t revision;  // goes up whenever something the page shows has changed
  // the running transfer
  ctl_op op;
  uint8_t op_row, op_cmd, op_tries, stalls;
  uint32_t op_at;    // begun, or accepted by the card
  bool op_sent;
  uint32_t doubt_until;  // after a lost answer: a late one may look like the answer to the next command
  // start-up and absence
  uint8_t init_step;
  uint32_t ready_at, absence_until, poll_at, again_at;
  uint8_t poll_row, unread, silences;
  bool replied;  // it has answered a question for one value since it was attached
  bool stalled;  // silent because it refused everything: only taking its power away helps
  // volume
  uac_volume vol;
  uint8_t vol_channel, vol_fails, vol_data[16];
  int16_t vol_raw;
} sb_ctl;

void ctl_init(sb_ctl *c, const sb_port *port);

// Events from the USB side.
// `channel` = the device has a vendor HID interface; without one there is nothing to talk to.
void ctl_attached(sb_ctl *c, bool channel, uint16_t vid, uint16_t pid, const uint8_t *config, size_t len, uint32_t now);
void ctl_detached(sb_ctl *c, uint32_t now);
void ctl_sent(sb_ctl *c, bool ok, uint32_t now);
void ctl_control_done(sb_ctl *c, bool ok, const uint8_t *data, size_t len, uint32_t now);
void ctl_report(sb_ctl *c, const uint8_t *report, size_t len, uint32_t now);

// Starts at most one transfer. Call it often.
void ctl_tick(sb_ctl *c, uint32_t now);

// A wish. It is dropped when it is fulfilled, refused, replaced, overruled by a change made on the card, or `ttl` ms old.
bool ctl_want(sb_ctl *c, int setting, int value, uint32_t ttl, uint32_t now);
// What the setting is or is about to be; false when nothing is known.
bool ctl_value(const sb_ctl *c, int setting, int16_t *value);
bool ctl_has(const sb_ctl *c, int setting);  // the card offers this setting
bool ctl_busy(const sb_ctl *c);              // a transfer runs or a wish waits: a bad moment to block for a flash write
