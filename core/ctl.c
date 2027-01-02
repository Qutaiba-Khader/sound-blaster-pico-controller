#include "ctl.h"

#include <string.h>

enum {
  SETTLE_MS = 300,        // after attaching, before the first question
  SEND_MS = 1500,         // longest wait for a transfer to end; longer than the USB stack's own limit (tusb_config.h)
  ANSWER_MS = 650,        // and after it for the answer
  DOUBT_MS = 3000,
  OWN_ECHO_MS = 500,      // a report this soon after our own write may still carry the old value
  LEAVE_MS = 2500,        // Direct Mode: the card leaves the bus 0.6 s after accepting it
  ABSENCE_MS = 8000,      // and is back 1.3 to 4 s later
  SILENT_RETRY_MS = 5000,  // doubled each time up to:
  SILENT_RETRY_MAX_MS = 60000,
  POLL_MS = 500,
  FRESH_MS = 10000,       // a value seen this recently is not asked for again
  AGAIN_MS = 60000,       // after this long a value that was not answered is asked for again
  TRIES = 3,
  UNREAD = 2,             // this many settings without an answer: the card does not know this question at all
  STALLS = 4,             // refused transfers in a row: a wedged card, leave it alone
};

static bool before(uint32_t a, uint32_t b) { return (int32_t)(a - b) < 0; }
static const sb_setting *setting(const sb_ctl *c, int i) { return &c->model->settings[i]; }

bool ctl_has(const sb_ctl *c, int i) {
  if (!c->model || i < 0 || i >= S_COUNT) return false;
  return setting(c, i)->kind == K_VOLUME ? c->vol.found : setting(c, i)->kind != K_NONE;
}

void ctl_init(sb_ctl *c, const sb_port *port) {
  memset(c, 0, sizeof *c);
  c->port = port;
}

static void forget_values(sb_ctl *c, bool expected) {
  for (int i = 0; i < S_COUNT; i++) {
    ctl_row *r = &c->row[i];
    r->unreadable = false;
    // A switch that cannot be read keeps its assumed value only when the card left because we told it to.
    if (c->model && !(setting(c, i)->flags & F_READ) && expected && r->origin) r->origin = V_ASSUMED;
    else r->origin = V_UNKNOWN;
  }
}

void ctl_attached(sb_ctl *c, bool channel, uint16_t vid, uint16_t pid, const uint8_t *config, size_t len, uint32_t now) {
  bool expected = c->state == CARD_SWITCHING;
  const sb_model *m = channel ? model_find(vid, pid) : NULL;
  if (c->model && m != c->model) memset(c->row, 0, sizeof c->row);
  c->model = m;
  c->vid = vid;
  c->pid = pid;
  c->state = m ? CARD_STARTING : CARD_UNKNOWN;
  c->op = OP_NONE;
  c->init_step = 0;
  c->op_tries = c->stalls = c->unread = c->vol_fails = 0;
  c->stalled = c->replied = false;
  c->doubt_until = now;
  c->absence_until = 0;
  c->ready_at = now + SETTLE_MS;
  c->vol = m ? uac_find(config, len) : (uac_volume){0};
  c->version[0] = 0;
  forget_values(c, expected);
  c->revision++;
}

void ctl_detached(sb_ctl *c, uint32_t now) {
  bool expected = c->absence_until && before(now, c->absence_until);
  c->state = expected ? CARD_SWITCHING : CARD_ABSENT;
  c->op = OP_NONE;
  if (!expected) forget_values(c, false);
  c->revision++;
}

bool ctl_value(const sb_ctl *c, int i, int16_t *value) {
  const ctl_row *r = &c->row[i];
  if (!r->want && !r->origin) return false;
  *value = r->want ? r->wanted : r->value;
  return true;
}

bool ctl_want(sb_ctl *c, int i, int value, uint32_t ttl, uint32_t now) {
  if (i < 0 || i >= S_COUNT || (c->model && !ctl_has(c, i)) || c->state == CARD_UNKNOWN) return false;
  const sb_setting *s = &(c->model ? c->model : &model_g8)->settings[i];
  ctl_row *r = &c->row[i];
  r->wanted = (int16_t)(value < s->min ? s->min : value > s->max ? s->max : value);
  r->want = true;
  r->refused = false;
  r->tries = 0;
  r->want_at = now;
  r->until = now + ttl;
  c->revision++;
  int16_t direct;
  if (i == S_SCOUT && r->wanted && ctl_value(c, S_DIRECT, &direct) && direct)
    ctl_want(c, S_DIRECT, 0, ttl, now);  // Direct Mode bypasses everything, Scout Mode included
  return true;
}

bool ctl_busy(const sb_ctl *c) {
  if (c->op || c->state == CARD_STARTING || c->state == CARD_SWITCHING || c->absence_until) return true;
  for (int i = 0; i < S_COUNT; i++)
    if (c->row[i].want) return true;
  return false;
}

// The other output may sound different: ask for everything again.
static void stale_all(sb_ctl *c, uint32_t now) {
  for (int k = 0; k < S_OUTPUT; k++) c->row[k].seen_at = now - FRESH_MS;
}

// The card says setting `i` has this value.
static void learn(sb_ctl *c, int i, int16_t value, uint32_t now) {
  ctl_row *r = &c->row[i];
  bool ours = c->op == OP_SET && c->op_row == i;
  if (ours && value != r->sent) return;
  if (r->origin && value != r->value && !ours) {
    if (r->sent_at && now - r->sent_at < OWN_ECHO_MS) {  // perhaps an old report: believe it only when asked again
      r->seen_at = now - FRESH_MS;
      return;
    }
    if (r->want && before(r->want_at, now)) r->want = false;  // somebody turned it on the card: that hand wins
  }
  if (r->origin != V_CONFIRMED || r->value != value) c->revision++;
  if (i == S_OUTPUT && r->origin && r->value != value) stale_all(c, now);
  r->value = value;
  r->origin = V_CONFIRMED;
  r->seen_at = now;
}

static void finish(sb_ctl *c) {
  c->op = OP_NONE;
  c->op_tries = 0;
}

static void wrote(sb_ctl *c, uint32_t now) {
  int i = c->op_row;
  ctl_row *r = &c->row[i];
  if (i == S_OUTPUT && r->value != r->sent) stale_all(c, now);
  r->value = r->sent;
  r->origin = setting(c, i)->flags & F_READ ? V_CONFIRMED : V_ASSUMED;
  r->sent_at = r->seen_at = now;
  if (before(now, c->doubt_until)) r->seen_at = now - FRESH_MS;  // ask soon whether it is true
  if (r->wanted == r->sent) r->want = false;
  r->tries = 0;
  if (setting(c, i)->flags & F_DROPS) {
    c->absence_until = now + ABSENCE_MS;
    c->ready_at = now + LEAVE_MS;
  }
  c->revision++;
  finish(c);
}

static void refuse(sb_ctl *c) {
  ctl_row *r = &c->row[c->op_row];
  if (r->wanted == r->sent) {
    r->want = false;
    r->refused = true;
  }
  c->revision++;
  finish(c);
}

void ctl_report(sb_ctl *c, const uint8_t *report, size_t len, uint32_t now) {
  if (!c->model) return;
  sb_reply a = proto_parse(report, len);
  bool mine = c->op != OP_NONE && a.cmd == c->op_cmd;
  switch (a.kind) {
    case R_ACK:
      if (c->op == OP_SET && mine) wrote(c, now);
      break;
    case R_REJECT:
      if (!mine) break;
      if (c->op == OP_SET) {
        refuse(c);
      } else {
        if (c->op == OP_GET) c->row[c->op_row].unreadable = true;
        if (c->state == CARD_STARTING) c->init_step++;
        finish(c);
      }
      break;
    case R_PARAMS:
      for (int e = 0; e < a.count; e++) {
        uint8_t ns, id;
        float f;
        if (!proto_param(report, len, e, &ns, &id, &f)) break;
        for (int i = 0; i < S_COUNT; i++) {
          const sb_setting *s = setting(c, i);
          if ((s->kind != K_FLOAT && s->kind != K_DOLBY) || s->ns != ns || s->id != id) continue;
          learn(c, i, proto_from_float(s, f), now);
          if (c->op == OP_GET && c->op_row == i) {
            c->unread = 0;
            c->replied = true;
            if (c->state == CARD_STARTING) c->init_step++;
            finish(c);
          }
        }
      }
      break;
    case R_OUTPUT:
      if (c->op == OP_SET && c->op_row == S_OUTPUT && a.value == c->row[S_OUTPUT].sent) {
        wrote(c, now);
        break;
      }
      learn(c, S_OUTPUT, a.value, now);
      if (c->op == OP_GET && c->op_row == S_OUTPUT) {
        if (c->state == CARD_STARTING) c->init_step++;
        finish(c);
      }
      break;
    case R_SWITCHES:
      if (c->op == OP_SWITCHES) {
        learn(c, S_DIRECT, a.value, now);
        learn(c, S_LOGO, a.logo, now);
        c->init_step++;
        finish(c);
      }
      break;
    case R_VERSION:
      memcpy(c->version, a.text, sizeof c->version);
      if (c->op == OP_VERSION) {
        c->init_step++;
        finish(c);
      }
      break;
    default: break;
  }
}

// --- transfers

static void begin(sb_ctl *c, ctl_op op, int row, uint8_t cmd, const uint8_t *frame, uint32_t now) {
  if (!cmd || !c->port->send_report(c->port->ctx, frame)) return;
  c->op = op;
  c->op_row = (uint8_t)row;
  c->op_cmd = cmd;
  c->op_at = now;
  c->op_sent = false;
}

static void volume_op(sb_ctl *c, ctl_op op, uint8_t channel, uint32_t now) {
  static const uac_what what[] = {[OP_VOL_MIN] = UAC_MIN, [OP_VOL_MAX] = UAC_MAX, [OP_VOL_GET] = UAC_GET, [OP_VOL_SET] = UAC_SET};
  sb_setup s = uac_request(&c->vol, what[op], channel);
  if (op == OP_VOL_SET) {
    c->vol_data[0] = (uint8_t)c->vol_raw;
    c->vol_data[1] = (uint8_t)(c->vol_raw >> 8);
  }
  if (!c->port->control(c->port->ctx, &s, c->vol_data)) return;
  c->op = op;
  c->op_row = S_VOLUME;
  c->op_cmd = 0;
  c->op_at = now;
  c->op_sent = false;
  c->vol_channel = channel;
}

static void fall_silent(sb_ctl *c, bool stalled, uint32_t now) {
  uint32_t wait = stalled || c->silences > 3 ? SILENT_RETRY_MAX_MS : (uint32_t)SILENT_RETRY_MS << c->silences;
  if (c->silences < 200) c->silences++;
  c->state = CARD_SILENT;
  c->stalled = stalled;
  c->ready_at = now + wait;
  c->revision++;
}

void ctl_sent(sb_ctl *c, bool ok, uint32_t now) {
  if (ok) c->stalls = 0;
  if (!c->op || c->op >= OP_VOL_MIN) return;  // its answer was faster
  c->op_sent = ok;
  c->op_at = ok ? now : now - SEND_MS;  // refused: no answer will come
  if (ok) return;
  if (++c->stalls < STALLS) return;
  c->stalls = 0;
  for (int i = 0; i < S_COUNT; i++) c->row[i].want = false;
  finish(c);
  fall_silent(c, true, now);
}

// A question about the volume failed. Three times: the card does not speak it, hide it.
static void no_volume(sb_ctl *c) {
  c->op = OP_NONE;
  if (++c->vol_fails < TRIES) return;
  c->vol.found = false;
  c->row[S_VOLUME].want = false;
  c->revision++;
}

void ctl_control_done(sb_ctl *c, bool ok, const uint8_t *data, size_t len, uint32_t now) {
  if (c->op < OP_VOL_MIN) return;
  ctl_op op = c->op;
  int16_t raw = 0;
  static const uac_what what[] = {[OP_VOL_MIN] = UAC_MIN, [OP_VOL_MAX] = UAC_MAX, [OP_VOL_GET] = UAC_GET, [OP_VOL_SET] = UAC_SET};
  if (ok && op != OP_VOL_SET) ok = uac_answer(&c->vol, what[op], data, len, &raw);
  if (!ok) {
    if (op == OP_VOL_SET) refuse(c);
    else no_volume(c);
    return;
  }
  c->vol_fails = 0;
  if (op == OP_VOL_SET) {
    if (c->vol_channel < c->vol.channels) volume_op(c, OP_VOL_SET, c->vol_channel + 1, now);
    else wrote(c, now);
    return;
  }
  if (op == OP_VOL_MIN) c->vol.min = raw;
  if (op == OP_VOL_MAX) c->vol.max = raw;
  if (op == OP_VOL_GET) learn(c, S_VOLUME, uac_to_percent(&c->vol, raw), now);
  if (c->state == CARD_STARTING) c->init_step++;
  finish(c);
}

// Order of the wishes: leave the modes that bypass the effects first, enter them last; levels before their switch, so
// that an effect never starts at an old level.
static int rank(int i, int16_t value) {
  switch (i) {
    case S_DIRECT: return value ? 9 : 0;
    case S_SCOUT: return value ? 8 : 1;
    case S_OUTPUT: return 2;
    case S_VOLUME: return 3;
    case S_SURROUND_ON:
    case S_CRYSTALIZER_ON:
    case S_BASS_ON:
    case S_SMART_ON:
    case S_DIALOG_ON:
    case S_EQ_ON: return value ? 5 : 3;
    default: return 4;
  }
}

static void no_answer(sb_ctl *c, uint32_t now) {
  ctl_op op = c->op;
  ctl_row *r = &c->row[c->op_row];
  c->op = OP_NONE;
  if (op == OP_SET || op == OP_VOL_SET) {
    c->doubt_until = now + DOUBT_MS;
    if (++r->tries >= TRIES && r->wanted == r->sent) {
      r->want = false;
      r->refused = true;
      c->revision++;
    }
    return;
  }
  if (op >= OP_VOL_MIN) {
    no_volume(c);
    return;
  }
  if (++c->op_tries < TRIES) return;
  c->op_tries = 0;
  if (c->state == CARD_STARTING) {
    if (op == OP_VERSION) {  // the very first question: this card does not talk to us
      fall_silent(c, c->stalls >= TRIES, now);
      return;
    }
    c->init_step++;
  }
  if (op != OP_GET) return;
  r->unreadable = true;
  if (setting(c, c->op_row)->kind != K_FLOAT || ++c->unread < UNREAD) return;
  // Reading single values is known from one source only. Without it the values come from the lists that the card sends by
  // itself; do not keep the owner waiting with twenty more questions.
  for (int i = 0; i < S_COUNT; i++)
    if (setting(c, i)->kind == K_FLOAT || setting(c, i)->kind == K_DOLBY) c->row[i].unreadable = true;
}

static void ask(sb_ctl *c, int i, uint32_t now) {
  uint8_t f[SB_REPORT_LEN];
  if (i == S_VOLUME) volume_op(c, OP_VOL_GET, c->vol.channels ? 1 : 0, now);
  else begin(c, OP_GET, i, proto_get(setting(c, i), f), f, now);
}

static void start_up(sb_ctl *c, uint32_t now) {
  uint8_t f[SB_REPORT_LEN], cmd;
  for (;; c->init_step++) {
    int step = c->init_step;
    if (step == 0) {
      cmd = proto_get_version(f);
      begin(c, OP_VERSION, 0, cmd, f, now);
      return;
    }
    if (step == 1) {
      cmd = proto_get_switches(f);
      begin(c, OP_SWITCHES, S_DIRECT, cmd, f, now);
      return;
    }
    if (step == 2 || step == 3) {
      if (!c->vol.found) continue;
      volume_op(c, step == 2 ? OP_VOL_MIN : OP_VOL_MAX, c->vol.channels ? 1 : 0, now);
      return;
    }
    int i = step - 4;
    if (i >= S_COUNT) break;
    if (!ctl_has(c, i) || !(setting(c, i)->flags & F_READ) || c->row[i].unreadable) continue;
    if (c->row[i].origin == V_CONFIRMED) continue;  // it has told us by itself
    ask(c, i, now);
    return;
  }
  c->state = CARD_READY;
  c->silences = 0;
  c->poll_at = now + POLL_MS;
  c->revision++;
}

void ctl_tick(sb_ctl *c, uint32_t now) {
  if (c->absence_until && !before(now, c->absence_until)) {
    c->absence_until = 0;
    if (c->state == CARD_SWITCHING) {  // it never came back
      c->state = CARD_ABSENT;
      forget_values(c, false);
      c->revision++;
    }
  }
  for (int i = 0; i < S_COUNT; i++) {
    ctl_row *r = &c->row[i];
    if (r->want && !before(now, r->until) && !(c->op && c->op_row == i)) {
      r->want = false;
      c->revision++;
    }
  }
  if (c->op) {
    if (now - c->op_at >= (c->op_sent ? (uint32_t)ANSWER_MS : (uint32_t)SEND_MS)) no_answer(c, now);
    return;
  }
  if (c->state == CARD_SILENT && !before(now, c->ready_at)) {
    c->state = CARD_STARTING;
    c->init_step = 0;
  }
  if ((c->state != CARD_STARTING && c->state != CARD_READY) || before(now, c->ready_at)) return;
  if (c->state == CARD_STARTING) {
    start_up(c, now);
    return;
  }
  // The card accepted Direct Mode and then stayed on the bus: carry on.
  c->absence_until = 0;

  int next = -1;
  for (int i = 0; i < S_COUNT; i++) {
    ctl_row *r = &c->row[i];
    if (!r->want) continue;
    // A command that makes the card leave the bus does so even when nothing changes: an assumed value counts there too.
    bool known = r->origin == V_CONFIRMED || (r->origin && setting(c, i)->flags & F_DROPS);
    if (!ctl_has(c, i) || (known && r->value == r->wanted)) {
      r->want = false;
      c->revision++;
    } else if (next < 0 || rank(i, r->wanted) < rank(next, c->row[next].wanted)) {
      next = i;
    }
  }
  if (next >= 0) {
    ctl_row *r = &c->row[next];
    r->sent = r->wanted;
    if (next == S_VOLUME) {
      c->vol_raw = uac_from_percent(&c->vol, r->sent);
      volume_op(c, OP_VOL_SET, c->vol.channels ? 1 : 0, now);
    } else {
      uint8_t f[SB_REPORT_LEN];
      uint8_t cmd = proto_set(setting(c, next), r->sent, f);
      begin(c, OP_SET, next, cmd, f, now);
    }
    return;
  }
  // Nothing to do: ask for the value that has not been seen for the longest time, so that changes made on the card show.
  if (before(now, c->poll_at)) return;
  c->poll_at = now + POLL_MS;
  if (c->replied && now - c->again_at >= AGAIN_MS) {
    c->again_at = now;
    c->unread = 0;
    for (int i = 0; i < S_COUNT; i++) c->row[i].unreadable = false;
  }
  for (int n = 0; n < S_COUNT; n++) {
    int i = c->poll_row = (uint8_t)((c->poll_row + 1) % S_COUNT);
    if (!ctl_has(c, i) || !(setting(c, i)->flags & F_READ) || c->row[i].unreadable) continue;
    bool live = i == S_OUTPUT || i == S_VOLUME;  // these two have a knob or a button on the card
    if (now - c->row[i].seen_at < (live ? 2000u : (uint32_t)FRESH_MS)) continue;
    ask(c, i, now);
    return;
  }
}
