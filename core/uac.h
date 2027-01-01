// The volume of a USB Audio Class device (1.0 and 2.0), found in its configuration descriptor.
#pragma once
#include "port.h"

typedef struct {
  bool found;
  uint8_t version;    // 1 or 2
  uint8_t interface;  // AudioControl interface
  uint8_t entity;     // feature unit next to the speaker or headphone terminal
  uint8_t channels;   // 0 = one master control, else one control for each of channels 1..n
  int16_t min, max;   // 1/256 dB, filled from the card's answers
} uac_volume;

uac_volume uac_find(const uint8_t *config, size_t len);

typedef enum { UAC_MIN, UAC_MAX, UAC_GET, UAC_SET } uac_what;
sb_setup uac_request(const uac_volume *v, uac_what what, uint8_t channel);
bool uac_answer(const uac_volume *v, uac_what what, const uint8_t *data, size_t len, int16_t *raw);
int16_t uac_to_percent(const uac_volume *v, int16_t raw);
int16_t uac_from_percent(const uac_volume *v, int16_t percent);
