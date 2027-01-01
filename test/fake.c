#include "fake.h"

#include <string.h>

enum { Q_SENT, Q_STALL, Q_REPORT, Q_CONTROL };
#define P(ns, id) f->param[(ns) - 0x95][id]

static void later(fake_card *f, uint32_t in, uint8_t kind, const void *data, size_t len) {
  if (f->queued >= 64) return;
  int i = f->queued++;
  f->queue[i].at = f->now + in;
  f->queue[i].kind = kind;
  f->queue[i].len = (uint8_t)len;
  memset(f->queue[i].data, 0, SB_REPORT_LEN);
  if (len) memcpy(f->queue[i].data, data, len);
}

static void answer(fake_card *f, const uint8_t *d, size_t len) {
  if (f->deaf) return;
  if (f->silent) {
    f->silent--;
    return;
  }
  later(f, 1 + f->delay, Q_REPORT, d, len);
}
#define ANSWER(...) answer(f, (const uint8_t[]){__VA_ARGS__}, sizeof((const uint8_t[]){__VA_ARGS__}))

static bool send_report(void *ctx, const uint8_t r[SB_REPORT_LEN]) {
  fake_card *f = ctx;
  if (!f->present || f->busy) return false;
  f->busy = true;
  memcpy(f->log[f->sent++ % 4096], r, SB_REPORT_LEN);
  if (f->stall) {
    f->stall--;
    later(f, 1, Q_STALL, NULL, 0);
    return true;
  }
  later(f, 1 + f->slow, Q_SENT, NULL, 0);
  if (f->reject == r[1] && f->reject_count) {
    f->reject_count--;
    ANSWER(0x5a, 0x02, 0x0a, r[1], 0x81);
    return true;
  }
  switch (r[1]) {
    case 0x12:
      memcpy(&P(r[4], r[5]), r + 6, 4);
      ANSWER(0x5a, 0x02, 0x0a, 0x12, 0);
      break;
    case 0x11: {
      if (f->no_reads) break;
      uint8_t a[12] = {0x5a, 0x11, 8, 1, 0, r[4], r[5]};
      memcpy(a + 7, &P(r[4], r[5]), 4);
      answer(f, a, 11);
      break;
    }
    case 0x26:
      f->scout = r[6];
      ANSWER(0x5a, 0x02, 0x0a, 0x26, 0, 7, 2, 0, r[6], 0);
      break;
    case 0x2c:
      if (r[3] == 0) f->output = r[4];
      ANSWER(0x5a, 0x2c, 5, 1, f->output);
      break;
    case 0x39:
      if (r[2] == 5) {
        if (f->no_switches) break;
        ANSWER(0x5a, 0x39, 5, 1, f->direct ? 0x20 : 0, f->logo ? 0x40 : 0);
      } else {
        ANSWER(0x5a, 0x02, 0x0a, 0x39, 0, r[4], r[5]);
        if (r[4] == 0x0e) f->logo = r[5];
        if (r[4] == 0x05 && f->direct != r[5]) {
          f->direct = r[5];
          f->direct_changes++;
          f->leave_at = f->now + 600;
          f->back_at = f->now + 600 + f->absence;
        }
      }
      break;
    case 0x09: {
      static const char v[] = "\x5a\x09\x12\x02\x10" "1.2.250819.0903";
      answer(f, (const uint8_t *)v, sizeof v - 1);
      break;
    }
    default: ANSWER(0x5a, 0x02, 0x0a, r[1], 0x80);
  }
  return true;
}

static bool control(void *ctx, const sb_setup *s, uint8_t *data) {
  fake_card *f = ctx;
  if (!f->present || f->busy) return false;
  f->busy = true;
  const int16_t min = -96 * 256, max = 0;
  uint8_t a[8] = {0};
  uint8_t ch = (uint8_t)s->value;
  if (f->stall || !f->uac || s->index != 0x0100 || ch < 1 || ch > 2) {
    if (f->stall) f->stall--;
    later(f, 1, Q_STALL, NULL, 0);
    return true;
  }
#define PUT(at, v) a[at] = (uint8_t)(v), a[at + 1] = (uint8_t)((v) >> 8)
  if (s->type == 0x21) f->volume[ch - 1] = (int16_t)(data[0] | data[1] << 8);
  else if (s->request == 0x82) PUT(0, min);
  else if (s->request == 0x83) PUT(0, max);
  else if (s->request == 2) a[0] = 1, PUT(2, min), PUT(4, max);
  else PUT(0, f->volume[ch - 1]);
  later(f, 1 + f->slow, Q_CONTROL, a, s->length);
  return true;
}

void fake_init(fake_card *f, sb_ctl *ctl) {
  memset(f, 0, sizeof *f);
  f->ctl = ctl;
  f->port = (sb_port){send_report, control, f};
  f->output = 4;
  f->logo = 1;
  f->uac = 1;
  f->absence = 1400;
  f->volume[0] = f->volume[1] = -20 * 256;
  P(0x96, 0x00) = 1;
  P(0x96, 0x01) = 0.67f;
  P(0x97, 0x02) = 2;
}

size_t fake_descriptor(const fake_card *f, uint8_t *out) {
  static const uint8_t v1[] = {
      9, 2, 0, 0, 5, 1, 0, 0x80, 250,                             // configuration
      9, 4, 0, 0, 0, 1, 1, 0, 0,                                  // AudioControl
      9, 0x24, 1, 0, 1, 0x3a, 0, 1, 1,                            // header
      12, 0x24, 2, 9, 1, 1, 0, 2, 3, 0, 0, 0,                     // USB streaming in
      10, 0x24, 6, 1, 9, 1, 1, 2, 2, 0,                           // feature unit 1: mute; volume on 1 and 2
      9, 0x24, 3, 3, 1, 3, 0, 1, 0,                               // speaker, fed by 1
      9, 4, 4, 0, 1, 3, 0, 0, 0, 7, 5, 0x85, 3, 64, 0, 1};        // control channel
  static const uint8_t v2[] = {
      9, 2, 0, 0, 5, 1, 0, 0x80, 250, 9, 4, 0, 0, 0, 1, 1, 0x20, 0,
      9, 0x24, 1, 0, 2, 1, 0, 0, 0,
      17, 0x24, 2, 9, 1, 1, 0, 11, 2, 3, 0, 0, 0, 0, 0, 0, 0,
      18, 0x24, 6, 1, 9, 3, 0, 0, 0, 0x0c, 0, 0, 0, 0x0c, 0, 0, 0, 0,
      12, 0x24, 3, 3, 1, 3, 0, 1, 11, 0, 0, 0};
  const uint8_t *d = f->uac == 2 ? v2 : v1;
  size_t len = f->uac == 2 ? sizeof v2 : sizeof v1;
  memcpy(out, d, len);
  out[2] = (uint8_t)len;
  if (!f->uac) out[14] = 0xff;  // no audio interface
  return len;
}

static void arrive(fake_card *f, uint32_t now) {
  uint8_t d[256];
  f->present = true;
  f->busy = false;
  f->queued = 0;
  f->dump_at = now + 1000;
  ctl_attached(f->ctl, true, SB_VENDOR, 0x329b, d, fake_descriptor(f, d), now);
}

static void vanish(fake_card *f, uint32_t now) {
  f->present = f->busy = false;
  f->queued = 0;
  ctl_detached(f->ctl, now);
}

void fake_plug(fake_card *f, uint32_t now) {
  f->now = now;
  f->plugged = true;
  f->back_at = f->leave_at = 0;
  arrive(f, now);
}

void fake_unplug(fake_card *f, uint32_t now) {
  f->now = now;
  f->plugged = false;
  f->back_at = f->leave_at = 0;
  if (f->present) vanish(f, now);
}

void fake_dump(fake_card *f, uint32_t now) {
  f->now = now;
  static const uint8_t id[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 0x18, 0x19};
  for (size_t i = 0; i < sizeof id; i += 8) {
    uint8_t n = sizeof id - i < 8 ? (uint8_t)(sizeof id - i) : 8, r[SB_REPORT_LEN] = {0x5a, 0x11, (uint8_t)(2 + 6 * n), n, 0};
    for (uint8_t k = 0; k < n; k++) {
      r[5 + 6 * k] = 0x96;
      r[6 + 6 * k] = id[i + k];
      memcpy(r + 7 + 6 * k, &P(0x96, id[i + k]), 4);
    }
    later(f, 1, Q_REPORT, r, sizeof r);
  }
}

void fake_tick(fake_card *f, uint32_t now) {
  f->now = now;
  if (f->leave_at && now >= f->leave_at) {
    f->leave_at = 0;
    vanish(f, now);
  }
  if (f->back_at && now >= f->back_at) {
    f->back_at = 0;
    arrive(f, now);
  }
  if (!f->present) return;
  if (f->dump_every && now >= f->dump_at) {
    f->dump_at = now + f->dump_every;
    fake_dump(f, now);
  }
  for (int i = 0; i < f->queued; i++) {
    if (f->queue[i].at > now) continue;
    uint8_t kind = f->queue[i].kind, len = f->queue[i].len, d[SB_REPORT_LEN];
    memcpy(d, f->queue[i].data, sizeof d);
    memmove(&f->queue[i], &f->queue[i + 1], sizeof f->queue[0] * (size_t)(--f->queued - i));
    i--;
    bool volume = f->ctl->op >= OP_VOL_MIN;
    if (kind != Q_REPORT) f->busy = false;
    if (kind == Q_REPORT) ctl_report(f->ctl, d, SB_REPORT_LEN, now);
    else if (kind == Q_CONTROL) ctl_control_done(f->ctl, true, d, len, now);
    else if (volume) ctl_control_done(f->ctl, false, NULL, 0, now);
    else ctl_sent(f->ctl, kind == Q_SENT, now);
  }
}
