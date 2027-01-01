// The Wi-Fi radio: carries out what core/wifi.c decides, and runs the hotspot's DHCP and DNS and the home network's mDNS.
#pragma once
#include "app.h"

bool net_start(sb_app *app);
void net_poll(uint32_t now);
void net_led(bool on);
