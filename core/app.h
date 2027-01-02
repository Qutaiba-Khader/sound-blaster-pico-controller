// Ties the modules together and answers every web request. Still no Pico code: test/sim.c runs exactly this on a PC.
#pragma once
#include "hotspot.h"
#include "http.h"
#include "image.h"
#include "record.h"
#include "wifi.h"

#define SCAN_MAX 20
#define BODY_MAX 6144

typedef struct {
  char ssid[33];
  int8_t rssi;
  bool locked;
} sb_scan;

typedef struct {
  sb_ctl ctl;
  sb_settings set;
  sb_wifi wifi;
  sb_record *rec;
  const sb_flash *store;
  const img_flash *flash;  // NULL = no updates here
  img_upload upload;
  // filled by the platform
  const char *build;
  char ap_name[24], host[32], ip[16];
  int rssi;
  bool safe;  // started without USB after repeated crashes
  sb_scan scan[SCAN_MAX];
  uint8_t scans;
  bool scanning, scan_wanted;
  // wishes to the platform
  bool restart;
  uint32_t restart_at;
  // internal
  sb_profile bin[PROFILE_MAX];  // removed sound modes, the last one on top, until the power goes
  uint8_t bin_at[PROFILE_MAX], binned;
  bool dirty, reached, on_trial;
  uint32_t dirty_at, started;
} sb_app;

typedef enum { BODY_TEXT, BODY_PAGE, BODY_REPORT } body_kind;

typedef struct {
  int status;
  const char *type, *location;
  body_kind kind;   // PAGE: the built-in web page; REPORT: pull it with rec_text()
  size_t len;
  char body[BODY_MAX];
} sb_response;

void app_init(sb_app *a, const sb_port *port, const sb_flash *store, const img_flash *flash, sb_record *rec, uint32_t now);
void app_tick(sb_app *a, uint32_t now);
// `hotspot` = the request came in through the Pico's own Wi-Fi. An upload's body is passed on with app_body().
void app_request(sb_app *a, http_request *r, bool hotspot, sb_response *out, uint32_t now);
bool app_is_upload(const http_request *r);
void app_body(sb_app *a, const uint8_t *data, size_t len);
void app_upload_done(sb_app *a, sb_response *out, uint32_t now);
