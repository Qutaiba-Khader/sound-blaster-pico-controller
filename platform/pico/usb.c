#include "usb.h"

#include <stdio.h>
#include <string.h>

#include "host/hcd.h"
#include "pico/time.h"
#include "tusb.h"

static struct {
  sb_app *app;
  uint8_t dev, hid, itf;     // where the control channel is; dev 0 = nowhere
  uint8_t mounted;           // the device that is configured, with or without a channel
  bool told;                 // the controller knows about it
  bool busy;                 // a transfer runs, and u.data is its buffer: TinyUSB keeps the address, not a copy
  uint32_t since;            // connected (or given up on) since
  uint32_t patience;         // before USB is started again; doubled each time
  uint32_t empty_since;      // nothing is connected since
  uint32_t silent_since;     // 0 = the card answers
  uint8_t generation;        // a completion from before a re-plug is not ours any more
  uint16_t config_len;
  uint8_t config[CFG_TUH_ENUMERATION_BUFSIZE];
  CFG_TUH_MEM_ALIGN uint8_t data[CFG_TUD_ENDPOINT0_SIZE > 64 ? CFG_TUD_ENDPOINT0_SIZE : 64];
  tusb_control_request_t setup;
  uint8_t *control_out;
} u;

enum { MOUNT_MS = 4000, MOUNT_MAX_MS = 60000, CHANNEL_MS = 700, EMPTY_MS = 2000 };

static uint32_t ms(void) { return to_ms_since_boot(get_absolute_time()); }
static void log_bytes(rec_type t, const void *d, size_t n) { rec_add(u.app->rec, ms(), t, d, n); }
static void note(const char *text) { rec_note(u.app->rec, ms(), text); }

// --- what the controller asks for

static void log_result(const tuh_xfer_t *x) {
  if (x->result == XFER_RESULT_SUCCESS) return;
  uint8_t r = (uint8_t)x->result;
  log_bytes(REC_STALL, &r, 1);
}

static void report_done(tuh_xfer_t *x) {
  if ((uint8_t)x->user_data != u.generation) return;
  u.busy = false;
  log_result(x);
  ctl_sent(&u.app->ctl, x->result == XFER_RESULT_SUCCESS, ms());
}

static void control_done(tuh_xfer_t *x) {
  if ((uint8_t)x->user_data != u.generation) return;
  u.busy = false;
  log_result(x);
  bool ok = x->result == XFER_RESULT_SUCCESS, in = u.setup.bmRequestType & 0x80;
  if (ok && in) log_bytes(REC_ANSWER, u.data, x->actual_len);
  ctl_control_done(&u.app->ctl, ok, u.data, in ? x->actual_len : 0, ms());
}

static bool submit(tuh_xfer_cb_t done) {
  tuh_xfer_t x = {.daddr = u.dev, .ep_addr = 0, .setup = &u.setup, .buffer = u.data, .complete_cb = done, .user_data = u.generation};
  return u.busy = tuh_control_xfer(&x);
}

static bool send_report(void *ctx, const uint8_t report[SB_REPORT_LEN]) {
  (void)ctx;
  if (!u.dev || u.busy) return false;
  memcpy(u.data, report, SB_REPORT_LEN);
  u.setup = (tusb_control_request_t){.bmRequestType = 0x21, .bRequest = 0x09, .wValue = 0x0200, .wIndex = u.itf, .wLength = SB_REPORT_LEN};
  if (!submit(report_done)) return false;
  log_bytes(REC_OUT, report, SB_REPORT_LEN);
  return true;
}

static bool control(void *ctx, const sb_setup *s, uint8_t *data) {
  (void)ctx;
  if (!u.dev || u.busy || s->length > sizeof u.data) return false;
  if (!(s->type & 0x80)) memcpy(u.data, data, s->length);
  u.setup = (tusb_control_request_t){.bmRequestType = s->type, .bRequest = s->request, .wValue = s->value, .wIndex = s->index, .wLength = s->length};
  if (!submit(control_done)) return false;
  uint8_t line[8 + 16];
  memcpy(line, &u.setup, 8);
  size_t n = s->type & 0x80 ? 0 : s->length < 16 ? s->length : 16;
  memcpy(line + 8, u.data, n);
  log_bytes(REC_CONTROL, line, 8 + n);
  return true;
}

const sb_port *usb_port(void) {
  static const sb_port p = {send_report, control, NULL};
  return &p;
}

// --- what TinyUSB tells us

bool tuh_enum_descriptor_configuration_cb(uint8_t dev, uint8_t index, const tusb_desc_configuration_t *d) {
  (void)dev;
  (void)index;
  uint16_t n = tu_le16toh(d->wTotalLength);
  u.config_len = n < sizeof u.config ? n : sizeof u.config;
  memcpy(u.config, d, u.config_len);
  log_bytes(REC_DESCRIPTOR, u.config, u.config_len);
  return true;
}

// The control channel is the HID interface with a vendor usage page (FF01 on the G8) and 64-byte reports. Its number is
// not taken for granted: at full speed the card may present itself differently.
static bool is_channel(const uint8_t *d, uint16_t n) { return d && n >= 3 && d[0] == 0x06 && d[2] == 0xff; }

void tuh_hid_mount_cb(uint8_t dev, uint8_t hid, const uint8_t *descriptor, uint16_t len) {
  tuh_itf_info_t info = {0};
  tuh_hid_itf_get_info(dev, hid, &info);
  char text[48];
  snprintf(text, sizeof text, "hid %u interface %u, descriptor %u bytes", hid, info.desc.bInterfaceNumber, len);
  note(text);
  if (descriptor) log_bytes(REC_DESCRIPTOR, descriptor, len);
  tuh_hid_receive_report(dev, hid);  // the others are listened to as well: for the report
  if (u.dev || !is_channel(descriptor, len)) return;
  u.dev = dev;
  u.hid = hid;
  u.itf = info.desc.bInterfaceNumber;
}

void tuh_hid_report_received_cb(uint8_t dev, uint8_t hid, const uint8_t *report, uint16_t len) {
  log_bytes(REC_IN, report, len);
  if (dev == u.dev && hid == u.hid && u.told) ctl_report(&u.app->ctl, report, len, ms());
  tuh_hid_receive_report(dev, hid);
}

void tuh_mount_cb(uint8_t dev) {
  uint8_t id[4];
  uint16_t vid = 0, pid = 0;
  tuh_vid_pid_get(dev, &vid, &pid);
  id[0] = (uint8_t)(vid >> 8), id[1] = (uint8_t)vid, id[2] = (uint8_t)(pid >> 8), id[3] = (uint8_t)pid;
  log_bytes(REC_ATTACH, id, 4);
  if (u.mounted && u.dev != dev) return;  // something else on the same hub
  if (u.mounted && u.told) ctl_detached(&u.app->ctl, ms());  // that one had no channel, this one does
  u.mounted = dev;
  u.told = false;
  u.since = ms();
}

static void gone(void) {
  u.generation++;
  u.dev = u.mounted = 0;
  u.busy = false;
  u.since = ms();
  if (u.told) ctl_detached(&u.app->ctl, ms());
  u.told = false;
}

void tuh_umount_cb(uint8_t dev) {
  log_bytes(REC_DETACH, &dev, 1);
  if (dev == u.mounted) gone();
}

// --- the main loop's part

static void start(void) {
  const tusb_rhport_init_t port = {.role = TUSB_ROLE_HOST, .speed = TUSB_SPEED_FULL};
  tusb_init(0, &port);
}

void usb_start(sb_app *app) {
  u.app = app;
  u.patience = MOUNT_MS;
  u.since = ms();
  start();
}

static void restart(const char *why) {
  note(why);
  gone();
  tuh_deinit(0);
  start();
  u.since = ms();
  u.silent_since = 0;
  if (u.patience < MOUNT_MAX_MS) u.patience *= 2;
}

void usb_poll(uint32_t now) {
  tuh_task_ext(0, false);
  if (u.mounted) {
    // HID interfaces are reported before the device itself; an audio-only device gets a moment, then is shown as unknown.
    if (!u.told) {
      if (u.dev != u.mounted && now - u.since < CHANNEL_MS) return;
      uint16_t vid = 0, pid = 0;
      tuh_vid_pid_get(u.mounted, &vid, &pid);
      u.told = true;
      ctl_attached(&u.app->ctl, u.dev == u.mounted, vid, pid, u.config, u.config_len, now);
    }
    const sb_ctl *c = &u.app->ctl;
    if (c->state == CARD_READY || c->state == CARD_UNKNOWN) u.silent_since = 0, u.patience = MOUNT_MS;
    if (c->state != CARD_SILENT || c->stalled) return;  // a card that refuses everything needs its power cut, not this
    if (!u.silent_since) u.silent_since = now | 1;
    else if (now - u.silent_since >= 4 * u.patience) restart("the card does not answer: USB started again");
    return;
  }
  // Something pulls the line up and yet nothing was found. An empty hub is not that.
  bool empty = !hcd_port_connect_status(0);
  if (!empty) u.empty_since = now;
  else if (now - u.empty_since >= EMPTY_MS) u.patience = MOUNT_MS;  // unplugged, not just our own restart
  if (empty || tuh_mounted(CFG_TUH_DEVICE_MAX + 1)) u.since = now;
  else if (now - u.since >= u.patience) restart("a device is connected but was not recognised: USB started again");
}
