// The only seam between the core and the outside world. The core never includes Pico, TinyUSB or lwIP headers, so the
// same files build on a PC against the fake card in test/.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SB_REPORT_LEN 64

typedef struct {  // a USB control request, little-endian fields already in host order
  uint8_t type, request;
  uint16_t value, index, length;
} sb_setup;

typedef struct {
  // Both start one transfer and return at once; false = could not start. The result arrives through ctl_sent() or
  // ctl_control_done(). The core never has more than one of them running.
  bool (*send_report)(void *ctx, const uint8_t report[SB_REPORT_LEN]);
  bool (*control)(void *ctx, const sb_setup *setup, uint8_t *data);
  void *ctx;
} sb_port;
