// TinyUSB 0.22: host only, on the Pico's own USB port. Why each number: docs/USB-HOST-NOTES.md, section 2.
#pragma once
#define CFG_TUSB_RHPORT0_MODE OPT_MODE_HOST
#define CFG_TUH_ENABLED 1
#define CFG_TUH_MAX_SPEED OPT_MODE_FULL_SPEED
#define CFG_TUSB_DEBUG 0

#define CFG_TUH_ENUMERATION_BUFSIZE 4096  // the whole configuration descriptor must fit, or the card never appears
#define CFG_TUH_DEVICE_MAX 2
#define CFG_TUH_HUB 1
#define CFG_TUH_HID 4
#define CFG_TUH_HID_EPIN_BUFSIZE 64
#define CFG_TUH_INTERFACE_MAX 16
#define CFG_TUH_CONTROL_TIMEOUT_MS 1000  // core/ctl.c waits longer than this
