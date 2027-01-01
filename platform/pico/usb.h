// Owner of TinyUSB: finds the card, carries its transfers, and starts the USB port again when it gets stuck. Nobody
// else calls TinyUSB. A later audio module would be a second client of this file (docs/USB-HOST-NOTES.md, section 5).
#pragma once
#include "app.h"

const sb_port *usb_port(void);
void usb_start(sb_app *app);
void usb_poll(uint32_t now);
