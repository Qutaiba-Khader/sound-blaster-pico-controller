// The 5A frame format of the control channel: bytes in, bytes out, no state. Facts and sources: docs/PROTOCOL.md.
#pragma once
#include "model.h"

typedef enum {
  R_OTHER,     // not a frame we know
  R_ACK,       // `cmd` was accepted
  R_REJECT,    // `cmd` was refused
  R_PARAMS,    // one or more float parameters (proto_param)
  R_OUTPUT,    // `value` = OUT_*
  R_SWITCHES,  // `value` = 1 when Direct Mode is on, `logo` = 1 when the logo is lit
  R_VERSION,   // `text` = firmware version
} sb_reply_kind;

typedef struct {
  sb_reply_kind kind;
  uint8_t cmd, count;
  int16_t value;
  uint8_t logo;
  char text[24];
} sb_reply;

// Writes the frame that sets or asks; returns the command byte its answer will carry, 0 if there is no such frame.
uint8_t proto_set(const sb_setting *s, int16_t value, uint8_t out[SB_REPORT_LEN]);
uint8_t proto_get(const sb_setting *s, uint8_t out[SB_REPORT_LEN]);
uint8_t proto_get_version(uint8_t out[SB_REPORT_LEN]);
uint8_t proto_get_switches(uint8_t out[SB_REPORT_LEN]);

sb_reply proto_parse(const uint8_t *report, size_t len);
// Entry `i` of an R_PARAMS report. False when it is cut off or not a number.
bool proto_param(const uint8_t *report, size_t len, int i, uint8_t *ns, uint8_t *id, float *value);
int16_t proto_from_float(const sb_setting *s, float value);  // in the setting's own unit, clamped
