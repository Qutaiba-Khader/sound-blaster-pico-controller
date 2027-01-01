// The two small servers a phone needs on the Pico's own Wi-Fi: DHCP gives it an address, and DNS answers every name
// with the Pico, so that the phone opens the setup page by itself. Only packets here; platform/ moves them.
#pragma once
#include "port.h"

// Not 192.168.4.1: some home routers use that range themselves, and both networks are up for a while during setup.
#define HOTSPOT_IP_TEXT "192.168.73.1"
#define HOTSPOT_IP 192, 168, 73, 1
#define HOTSPOT_FIRST 10
#define HOTSPOT_LEASES 8

typedef struct {
  uint8_t mac[HOTSPOT_LEASES][6];
  uint8_t next;
} hotspot_leases;

// Both return the length of the answer, 0 = none. A DHCP answer goes to 255.255.255.255:68.
size_t dhcp_answer(hotspot_leases *l, const uint8_t *in, size_t len, uint8_t *out, size_t cap);
size_t dns_answer(const uint8_t *in, size_t len, uint8_t *out, size_t cap);
