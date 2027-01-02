// When to join, when to open the hotspot, and how to change networks without ever locking the owner out. Decisions only;
// platform/ carries them out.
#pragma once
#include "store.h"

typedef enum { WIFI_HOTSPOT, WIFI_JOINING, WIFI_ONLINE } wifi_state;
typedef enum { WIFI_NONE, WIFI_JOIN, WIFI_AP_ON, WIFI_AP_OFF } wifi_command;
typedef enum { WIFI_FAILED, WIFI_BAD_PASSWORD, WIFI_NOT_FOUND } wifi_reason;

typedef struct {
  wifi_state state;
  sb_network trial, target;  // trial = the network the owner just typed in
  bool on_trial, ap_wanted, ap_on, join_now, use_before;
  uint8_t attempts;
  uint32_t deadline, ap_until, ap_used_at;
  bool ap_timed, ap_used, ap_button;
  const char *result;  // of the last change, for the page; NULL = nothing to say
} sb_wifi;

void wifi_start(sb_wifi *w, const sb_settings *s, uint32_t now);
bool wifi_submit(sb_wifi *w, const char *ssid, const char *pass, uint32_t now);  // false = not a possible network
// Returns true when a new network has proved itself: the settings were changed and must be saved.
bool wifi_up(sb_wifi *w, sb_settings *s, uint32_t now);
void wifi_down(sb_wifi *w, const sb_settings *s, wifi_reason why, uint32_t now);
void wifi_page_served(sb_wifi *w, bool through_hotspot, uint32_t now);
void wifi_button(sb_wifi *w, uint32_t now);  // the Pico's button was held: open the hotspot for ten minutes
wifi_command wifi_next(sb_wifi *w, const sb_settings *s, uint32_t now);  // WIFI_JOIN: join w->target
