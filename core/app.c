#include "app.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { LINK_MS = 10000, PAGE_MS = 15000, SAVE_MS = 1500, SAVE_LATEST_MS = 20000, TRIAL_MS = 300000 };

void app_init(sb_app *a, const sb_port *port, const sb_flash *store, const img_flash *flash, sb_record *rec, uint32_t now) {
  memset(a, 0, sizeof *a);
  a->store = store;
  a->flash = flash;
  a->rec = rec;
  a->build = "dev";
  ctl_init(&a->ctl, port);
  store_load(store, &a->set);
  wifi_start(&a->wifi, &a->set, now);
  a->started = now;
  a->on_trial = flash && img_state_read(flash).phase == IMG_TRIAL;
}

static void changed(sb_app *a, uint32_t now) {
  if (!a->dirty) a->dirty_at = now;
  a->dirty = true;
  a->ctl.revision++;
}

void app_tick(sb_app *a, uint32_t now) {
  ctl_tick(&a->ctl, now);
  // An update that nobody has reached within five minutes does not work: start again, and the bootloader counts.
  if (!a->reached && a->on_trial && now - a->started >= TRIAL_MS && !a->restart) a->restart = true, a->restart_at = now;
  // A flash write stops everything for a moment, so it waits for a quiet one, but not for ever.
  if (a->dirty && now - a->dirty_at >= SAVE_MS && (!ctl_busy(&a->ctl) || now - a->dirty_at >= SAVE_LATEST_MS)) {
    if (!store_save(a->store, &a->set)) rec_note(a->rec, now, "settings could not be saved");
    a->dirty = false;
  }
}

// --- writing the answer

static void add(sb_response *o, const char *format, ...) __attribute__((format(printf, 2, 3)));
static void add(sb_response *o, const char *format, ...) {
  va_list v;
  va_start(v, format);
  int n = vsnprintf(o->body + o->len, BODY_MAX - o->len, format, v);
  va_end(v);
  if (n > 0) o->len = o->len + (size_t)n < BODY_MAX ? o->len + (size_t)n : BODY_MAX - 1;
}

static void add_text(sb_response *o, const char *s) {
  add(o, "\"");
  for (; *s; s++) {
    if (*s == '"' || *s == '\\') add(o, "\\%c", *s);
    else if ((uint8_t)*s < 32) add(o, "\\u%04x", *s);
    else add(o, "%c", *s);
  }
  add(o, "\"");
}

static void reply(sb_response *o, int status, const char *text) {
  o->status = status;
  o->type = "text/plain; charset=utf-8";
  o->len = 0;
  add(o, "%s", text);
}

static const char *card_name(card_state s) {
  static const char *const n[] = {"absent", "switching", "unknown", "starting", "silent", "ready"};
  return n[s];
}

static void state(sb_app *a, sb_response *o, uint32_t now) {
  sb_ctl *c = &a->ctl;
  o->type = "application/json";
  add(o, "{\"rev\":%lu,\"card\":\"%s\",\"model\":", (unsigned long)c->revision, card_name(c->state));
  add_text(o, c->model ? c->model->name : "Sound Blaster");
  if (c->state == CARD_UNKNOWN) add(o, ",\"usb\":\"%04x:%04x\"", c->vid, c->pid);
  add(o, ",\"firmware\":");
  add_text(o, c->version);
  add(o, ",\"values\":{");
  bool first = true;
  for (int i = 0; i < S_COUNT; i++) {
    int16_t v;
    if (c->model && !ctl_has(c, i)) continue;
    if (!c->model && i == S_VOLUME) continue;
    add(o, "%s\"%s\":", first ? "" : ",", model_g8.settings[i].name);
    first = false;
    if (ctl_value(c, i, &v)) add(o, "%d", v);
    else add(o, "null");
  }
  add(o, "},\"refused\":[");
  first = true;
  for (int i = 0; i < S_COUNT; i++)
    if (c->row[i].refused) add(o, "%s\"%s\"", first ? "" : ",", model_g8.settings[i].name), first = false;
  add(o, "],\"modes\":[");
  for (int i = 0; i < a->set.profiles.count; i++) {
    add(o, "%s{\"name\":", i ? "," : "");
    add_text(o, a->set.profiles.item[i].name);
    add(o, ",\"icon\":%d}", a->set.profiles.item[i].icon);
  }
  add(o, "],\"active\":%d,\"changed\":%s,\"home\":[", a->set.profiles.active < a->set.profiles.count ? a->set.profiles.active : -1,
      profiles_changed(&a->set.profiles, c) ? "true" : "false");
  for (int i = 0; i < a->set.home_count; i++) add(o, "%s%d", i ? "," : "", a->set.home[i]);
  static const char *const wifi[] = {"hotspot", "joining", "online"};
  add(o, "],\"wifi\":{\"state\":\"%s\",\"name\":", wifi[a->wifi.state]);
  add_text(o, a->wifi.state == WIFI_HOTSPOT ? "" : a->wifi.target.ssid);
  add(o, ",\"ip\":\"%s\",\"rssi\":%d,\"host\":\"%s\",\"hotspot\":", a->ip, a->rssi, a->host);
  add_text(o, a->wifi.ap_on ? a->ap_name : "");
  add(o, ",\"result\":");
  if (a->wifi.result) add_text(o, a->wifi.result);
  else add(o, "null");
  add(o, "},\"build\":");
  add_text(o, a->build);
  add(o, ",\"update\":%s", a->flash ? "true" : "false");
  if (a->flash && img_state_read(a->flash).rolled_back) add(o, ",\"rolled_back\":true");
  if (a->safe) add(o, ",\"safe\":true");
  add(o, ",\"up\":%lu}", (unsigned long)(now / 1000));
}

// --- links: GET /<what>/<action>, for remote-control buttons

// Returns what was done in words, or NULL.
static const char *act(sb_app *a, const char *what, const char *action, char *say, size_t cap, uint32_t now) {
  sb_ctl *c = &a->ctl;
  int on = -1, level = -1, min = 0;
  if (!strcmp(what, "profile") || !strcmp(what, "mode")) {
    sb_profiles *p = &a->set.profiles;
    int n = p->count, i;
    if (!strcmp(action, "next")) i = p->active >= n ? 0 : (p->active + 1) % n;
    else if (!strcmp(action, "previous")) i = p->active >= n ? n - 1 : (p->active + n - 1) % n;
    else i = profiles_find(p, action);
    if (i < 0) return NULL;
    uint8_t was = p->active;
    profiles_apply(p, i, c, now);
    if (was != i) changed(a, now);
    return p->item[i].name;
  }
  if (!strcmp(what, "output")) {
    int16_t v = OUT_HEADPHONES;
    if (!strcmp(action, "toggle")) ctl_value(c, S_OUTPUT, &v), v = v == OUT_HEADPHONES ? OUT_SPEAKERS : OUT_HEADPHONES;
    else if (!strcmp(action, "headphones")) v = OUT_HEADPHONES;
    else if (!strcmp(action, "speakers")) v = OUT_SPEAKERS;
    else return NULL;
    return ctl_want(c, S_OUTPUT, v, LINK_MS, now) ? (v == OUT_HEADPHONES ? "Headphones" : "Speakers") : NULL;
  }
  char with[24];
  snprintf(with, sizeof with, "%s_on", what);
  on = setting_by_name(with, strlen(with));
  level = setting_by_name(what, strlen(what));
  if (level >= 0 && model_g8.settings[level].flags & F_SWITCH) on = level, level = -1;
  if (level == S_OUTPUT || level == S_DOLBY || level == S_SMART_MODE) level = -1;
  int16_t v = 0;
  if (on >= 0 && (!strcmp(action, "on") || !strcmp(action, "off") || !strcmp(action, "toggle"))) {
    if (action[0] == 't') ctl_value(c, on, &v), v = !v;
    else v = action[1] == 'n';
    if (!ctl_want(c, on, v, LINK_MS, now)) return NULL;
    return v ? "On" : "Off";
  }
  if (level < 0) return NULL;
  const sb_setting *s = &model_g8.settings[level];
  int step = s->div == 10 ? 10 : level == S_VOLUME ? 2 : 5;
  min = s->min;
  if (!strcmp(action, "up") || !strcmp(action, "down")) {
    if (!ctl_value(c, level, &v)) return NULL;  // from where?
    v = (int16_t)(v + (action[0] == 'u' ? step : -step));
  } else {
    char *end;
    long n = strtol(action, &end, 10);
    if (end == action || *end || n < -1000 || n > 1000) return NULL;
    v = (int16_t)(s->div == 10 ? n * 10 : n);
  }
  v = v < min ? (int16_t)min : v > s->max ? s->max : v;
  if (!ctl_want(c, level, v, LINK_MS, now)) return NULL;
  if (on >= 0) ctl_want(c, on, 1, LINK_MS, now);
  snprintf(say, cap, "%d", s->div == 10 ? v / 10 : v);
  return say;
}

static void link_request(sb_app *a, http_request *r, sb_response *o, uint32_t now) {
  char *what = r->path + 1, *action = strchr(what, '/'), say[16];
  if (!action) {
    reply(o, 404, "There is no such page.");
    return;
  }
  *action++ = 0;
  size_t n = strlen(action);
  if (n && action[n - 1] == '/') action[n - 1] = 0;
  if (r->prefetch || r->head) {
    reply(o, 200, "");
    return;
  }
  const char *done = act(a, what, action, say, sizeof say, now);
  card_state s = a->ctl.state;
  if (!done) reply(o, 404, s == CARD_READY ? "There is no such link." : "There is no such link, or the card is not ready.");
  else if (s == CARD_ABSENT || s == CARD_SILENT || s == CARD_UNKNOWN) reply(o, 503, "The card is not connected.");
  else reply(o, 200, done);
}

// --- the page's own requests

static void set_values(sb_app *a, char *q, sb_response *o, uint32_t now) {
  char *name, *value;
  while (http_arg(&q, &name, &value)) {
    int i = setting_by_name(name, strlen(name));
    char *end;
    long v = strtol(value, &end, 10);
    if (i < 0 || end == value || *end || v < -1000 || v > 1000 || !ctl_want(&a->ctl, i, (int)v, PAGE_MS, now)) {
      reply(o, 400, "This setting cannot be changed now.");
      return;
    }
  }
}

static void mode_request(sb_app *a, char *q, sb_response *o, uint32_t now) {
  char *name, *value;
  const char *op = "", *text = NULL;
  int i = -1;
  sb_profiles *p = &a->set.profiles;
  sb_profile now_playing;
  while (http_arg(&q, &name, &value)) {
    if (!strcmp(name, "op")) op = value;
    if (!strcmp(name, "name")) text = value;
    if (!strcmp(name, "i")) i = atoi(value);
  }
  bool ok = false;
  if (!strcmp(op, "use")) {
    ok = i >= 0 && i < p->count;
    if (ok) profiles_apply(p, i, &a->ctl, now);
  } else if (!strcmp(op, "save") || !strcmp(op, "new")) {
    if (!profiles_capture(&a->ctl, &now_playing)) {
      reply(o, 409, "The card's values are not known yet.");
      return;
    }
    if (op[0] == 'n') {
      ok = profiles_add(p, &now_playing, text) >= 0;
      if (!ok) {
        reply(o, 409, "The list is full.");
        return;
      }
    } else if (i >= 0 && i < p->count) {
      memcpy(now_playing.name, p->item[i].name, sizeof now_playing.name);
      now_playing.icon = p->item[i].icon;
      p->item[i] = now_playing;
      p->active = (uint8_t)i;
      ok = true;
    }
  } else if (!strcmp(op, "rename")) {
    ok = text && profiles_rename(p, i, text);
  } else if (!strcmp(op, "delete")) {
    ok = profiles_remove(p, i);
  }
  if (ok) changed(a, now);
  else reply(o, 400, "That did not work.");
}

static void home_request(sb_app *a, char *q, sb_response *o, uint32_t now) {
  char *name, *value;
  uint8_t list[HOME_MAX], n = 0;
  uint32_t seen = 0;
  while (http_arg(&q, &name, &value)) {
    if (strcmp(name, "cards")) continue;
    while (*value) {
      char *end;
      long id = strtol(value, &end, 10);
      if (end == value || id < 1 || id > HOME_LAST || n >= HOME_MAX || seen >> id & 1) {
        reply(o, 400, "That did not work.");
        return;
      }
      seen |= 1u << id;
      list[n++] = (uint8_t)id;
      value = *end == ',' ? end + 1 : end;
    }
  }
  memcpy(a->set.home, list, n);
  a->set.home_count = n;
  changed(a, now);
}

static void wifi_request(sb_app *a, char *q, sb_response *o, uint32_t now) {
  char *name, *value;
  const char *ssid = "", *pass = "";
  while (http_arg(&q, &name, &value)) {
    if (!strcmp(name, "name")) ssid = value;
    if (!strcmp(name, "password")) pass = value;
  }
  if (!wifi_submit(&a->wifi, ssid, pass, now)) reply(o, 400, "A Wi-Fi password has 8 to 63 characters.");
  a->ctl.revision++;
}

static void scan_list(sb_app *a, sb_response *o) {
  o->type = "application/json";
  add(o, "{\"scanning\":%s,\"networks\":[", a->scanning || a->scan_wanted ? "true" : "false");
  for (int i = 0; i < a->scans; i++) {
    add(o, "%s{\"name\":", i ? "," : "");
    add_text(o, a->scan[i].ssid);
    add(o, ",\"rssi\":%d,\"locked\":%s}", a->scan[i].rssi, a->scan[i].locked ? "true" : "false");
  }
  add(o, "]}");
}

bool app_is_upload(const http_request *r) { return r->post && r->ours && !strcmp(r->path, "/api/update"); }

void app_request(sb_app *a, http_request *r, bool hotspot, sb_response *o, uint32_t now) {
  o->status = 200;
  o->type = "text/plain; charset=utf-8";
  o->location = NULL;
  o->kind = BODY_TEXT;
  o->len = 0;
  o->body[0] = 0;
  const char *p = r->path;
  if (!http_is_own_host(r->host)) {
    if (hotspot) {  // a phone checking for the internet: show it the setup page
      o->status = 302;
      o->location = "http://" HOTSPOT_IP_TEXT "/";
    } else {
      reply(o, 403, "Open this device by its address.");
    }
    return;
  }
  if (!r->head) {
    wifi_page_served(&a->wifi, hotspot, now);
    if (!a->reached) {  // somebody can reach this firmware: it may stay
      a->reached = true;
      if (a->on_trial) img_state_write(a->flash, (img_state){IMG_GOOD, 0, 0});
      a->on_trial = false;
    }
  }
  if (!strcmp(p, "/") || !strcmp(p, "/index.html")) {
    o->kind = BODY_PAGE;
    return;
  }
  if (strncmp(p, "/api/", 5)) {
    if (r->post) reply(o, 404, "There is no such page.");
    else link_request(a, r, o, now);
    return;
  }
  p += 5;
  if (!r->post) {
    if (!strcmp(p, "state")) state(a, o, now);
    else if (!strcmp(p, "scan")) scan_list(a, o);
    else if (!strcmp(p, "report")) o->kind = BODY_REPORT;
    else reply(o, 404, "There is no such page.");
    return;
  }
  // Anything that stores or changes more than the sound needs the header only our own page sends.
  if (!r->ours) reply(o, 403, "Only the device's own page may do this.");
  else if (!strcmp(p, "set")) set_values(a, r->query, o, now);
  else if (!strcmp(p, "mode")) mode_request(a, r->query, o, now);
  else if (!strcmp(p, "home")) home_request(a, r->query, o, now);
  else if (!strcmp(p, "scan")) a->scan_wanted = true;
  else if (!strcmp(p, "wifi")) wifi_request(a, r->query, o, now);
  else if (!strcmp(p, "restart")) {
    a->restart = true;
    a->restart_at = now + 1000;
  } else if (!strcmp(p, "update")) {
    if (!a->flash) reply(o, 404, "Updates are not possible here.");
    else if (!img_upload_begin(&a->upload, a->flash, r->body)) reply(o, 400, a->upload.error);
  } else {
    reply(o, 404, "There is no such page.");
  }
}

void app_body(sb_app *a, const uint8_t *data, size_t len) {
  if (a->flash) img_upload_data(&a->upload, a->flash, data, len);
}

void app_upload_done(sb_app *a, sb_response *o, uint32_t now) {
  o->status = 200;
  o->location = NULL;
  o->kind = BODY_TEXT;
  if (img_upload_end(&a->upload, a->flash)) {
    reply(o, 200, "Installed. Restarting.");
    a->restart = true;
    a->restart_at = now + 1000;
  } else {
    reply(o, 400, a->upload.error ? a->upload.error : "The upload was cut off. Nothing was changed.");
  }
}
