#include "wifi.h"

#include <string.h>

enum {
  JOIN_MS = 45000,      // longest wait for one attempt, which may be two tries: platform/pico/net.c
  RETRY_MS = 15000,     // pause between attempts
  AP_BUSY_MS = 120000,  // somebody is on the setup page: do not pull the radio away
  AP_LINGER_MS = 180000,
  AP_BUTTON_MS = 600000,
  HOTSPOT_AFTER = 2,    // failed attempts
};

static bool before(uint32_t a, uint32_t b) { return (int32_t)(a - b) < 0; }

static void aim(sb_wifi *w, const sb_settings *s, uint32_t now) {
  w->target = w->on_trial ? w->trial : w->use_before && s->wifi_before.ssid[0] ? s->wifi_before : s->wifi;
  w->state = w->target.ssid[0] ? WIFI_JOINING : WIFI_HOTSPOT;
  w->join_now = w->state == WIFI_JOINING;
  w->deadline = now;
}

void wifi_start(sb_wifi *w, const sb_settings *s, uint32_t now) {
  memset(w, 0, sizeof *w);
  aim(w, s, now);
  w->ap_wanted = w->state == WIFI_HOTSPOT;
}

bool wifi_submit(sb_wifi *w, const char *ssid, const char *pass, uint32_t now) {
  size_t n = strlen(ssid), p = strlen(pass);
  if (!n || n > 32 || (p && p < 8) || p > 63) return false;
  memset(&w->trial, 0, sizeof w->trial);
  memcpy(w->trial.ssid, ssid, n);
  memcpy(w->trial.pass, pass, p);
  w->on_trial = true;
  w->target = w->trial;
  w->state = WIFI_JOINING;
  w->join_now = true;
  w->deadline = now + 1500;  // let the answer reach the phone first
  w->attempts = 0;
  w->result = NULL;
  return true;
}

bool wifi_up(sb_wifi *w, sb_settings *s, uint32_t now) {
  bool changed = false;
  w->state = WIFI_ONLINE;
  w->attempts = 0;
  if (w->on_trial) {
    if (strcmp(s->wifi.ssid, w->trial.ssid)) s->wifi_before = s->wifi;
    s->wifi = w->trial;
    w->on_trial = w->use_before = false;
    w->result = "Connected.";
    changed = true;
  } else if (w->use_before) {  // the older network is the one that works
    sb_network n = s->wifi;
    s->wifi = s->wifi_before;
    s->wifi_before = n;
    w->use_before = false;
    changed = true;
  }
  if (w->ap_wanted && !w->ap_timed) {
    w->ap_timed = true;
    w->ap_until = now + AP_LINGER_MS;
  }
  return changed;
}

void wifi_down(sb_wifi *w, const sb_settings *s, wifi_reason why, uint32_t now) {
  if (w->state == WIFI_ONLINE) {  // it was there a moment ago: at once again
    w->ap_timed = false;
    aim(w, s, now);
    return;
  }
  if (w->state != WIFI_JOINING || w->join_now) return;
  if (w->on_trial) {
    if (++w->attempts < 2 && why == WIFI_FAILED) {
      w->join_now = true;
      w->deadline = now + 1000;
      return;
    }
    w->result = why == WIFI_BAD_PASSWORD ? "The password is not right." : why == WIFI_NOT_FOUND ? "This network was not found."
                                                                                                : "Could not connect.";
    w->on_trial = false;
    w->attempts = 0;
    aim(w, s, now);
    if (w->state == WIFI_HOTSPOT) w->ap_wanted = true, w->ap_timed = false;
    return;
  }
  if (w->attempts < 250) w->attempts++;
  if (w->attempts >= HOTSPOT_AFTER) w->ap_wanted = true, w->ap_timed = false;
  w->use_before = s->wifi_before.ssid[0] && !w->use_before;
  aim(w, s, now);
  w->deadline = now + RETRY_MS;
}

void wifi_page_served(sb_wifi *w, bool through_hotspot, uint32_t now) {
  if (through_hotspot) {
    w->ap_used = true;
    w->ap_used_at = now;
  } else if (w->ap_wanted && w->ap_timed && !w->ap_button && w->state == WIFI_ONLINE && before(now + 15000, w->ap_until)) {
    w->ap_until = now + 15000;  // the phone has found us on the home network
  }
}

void wifi_button(sb_wifi *w, uint32_t now) {
  w->ap_wanted = w->ap_timed = w->ap_button = true;
  w->ap_until = now + AP_BUTTON_MS;
  w->ap_used = true;  // and leave the radio alone for a while
  w->ap_used_at = now;
}

wifi_command wifi_next(sb_wifi *w, const sb_settings *s, uint32_t now) {
  if (w->ap_wanted && w->ap_timed && w->state == WIFI_ONLINE && !before(now, w->ap_until)) w->ap_wanted = w->ap_timed = w->ap_button = false;
  if (w->ap_wanted != w->ap_on) {
    w->ap_on = w->ap_wanted;
    w->ap_used = false;
    return w->ap_on ? WIFI_AP_ON : WIFI_AP_OFF;
  }
  if (w->state != WIFI_JOINING) return WIFI_NONE;
  if (w->join_now) {
    bool busy = w->ap_on && w->ap_used && now - w->ap_used_at < AP_BUSY_MS;
    if (before(now, w->deadline) || (busy && !w->on_trial)) return WIFI_NONE;
    w->join_now = false;
    w->deadline = now + JOIN_MS;
    return WIFI_JOIN;
  }
  if (!before(now, w->deadline)) wifi_down(w, s, WIFI_FAILED, now);
  return WIFI_NONE;
}
