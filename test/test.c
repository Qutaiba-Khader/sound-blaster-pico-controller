// Runs the core against the pretend card on a virtual clock. docs/DEVELOPING.md lists what they cover.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app.h"
#include "fake.h"

static int checks, failures;
static const char *test_name;
#define CHECK(x) (checks++, (x) ? (void)0 : (failures++, (void)printf("FAIL %s: %s (%s:%d)\n", test_name, #x, __FILE__, __LINE__)))

static sb_ctl ctl;
static fake_card card;
static uint32_t now;

static void run(uint32_t ms) {
  for (uint32_t end = now + ms; now != end; now++) {
    fake_tick(&card, now);
    ctl_tick(&ctl, now);
  }
}
static void fresh(void) {
  now = 1000;
  ctl_init(&ctl, &card.port);
  fake_init(&card, &ctl);
}
static void ready(void) {
  fresh();
  fake_plug(&card, now);
  run(2000);
}
static int value(int i) {
  int16_t v;
  return ctl_value(&ctl, i, &v) ? v : -999;
}
static int count(uint8_t cmd, int from) {
  int n = 0;
  for (int i = from; i < card.sent; i++) n += card.log[i][1] == cmd;
  return n;
}
#define WANT(i, v) ctl_want(&ctl, i, v, 10000, now)
#define PAR(id) card.param[1][id]

static void t_start(void) {
  ready();
  CHECK(ctl.state == CARD_READY);
  CHECK(!strcmp(ctl.version, "1.2.250819.0903"));
  CHECK(value(S_SURROUND_ON) == 1 && value(S_SURROUND) == 67 && value(S_OUTPUT) == OUT_HEADPHONES && value(S_DIRECT) == 0);
  CHECK(value(S_LOGO) == 1);
  CHECK(value(S_SCOUT) == -999);  // cannot be read: say so
  CHECK(value(S_VOLUME) == 67);   // -20 dB on a -60..0 scale
  for (int i = 0; i < card.sent; i++) CHECK(!(card.log[i][1] == 0x39 && card.log[i][2] == 1));  // the request that wedges
  CHECK(count(0x12, 0) == 0 && count(0x26, 0) == 0);  // starting up changes nothing on the card
}
static void t_bytes(void) {
  uint8_t f[64];
  const sb_setting *s = model_g8.settings;
  proto_set(&s[S_BAND0], -40, f);
  CHECK(!memcmp(f, "\x5a\x12\x07\x01\x96\x0b\x00\x00\x80\xc0\x00", 11));
  proto_set(&s[S_CRYSTALIZER], 50, f);
  CHECK(!memcmp(f, "\x5a\x12\x07\x01\x96\x08\x00\x00\x00\x3f", 10));
  proto_set(&s[S_SCOUT], 1, f);
  CHECK(!memcmp(f, "\x5a\x26\x05\x07\x02\x00\x01\x00\x00", 9));
  proto_set(&s[S_DIRECT], 1, f);
  CHECK(!memcmp(f, "\x5a\x39\x03\x00\x05\x01\x00", 7));
  proto_set(&s[S_LOGO], 0, f);
  CHECK(!memcmp(f, "\x5a\x39\x03\x00\x0e\x00\x00", 7));
  proto_set(&s[S_OUTPUT], OUT_SPEAKERS, f);
  CHECK(!memcmp(f, "\x5a\x2c\x05\x00\x02\x00", 6));
  proto_set(&s[S_DOLBY], DOLBY_NIGHT, f);
  CHECK(!memcmp(f, "\x5a\x12\x07\x01\x97\x02\x00\x00\x40\x40", 10));
  proto_get(&s[S_BAND0], f);
  CHECK(!memcmp(f, "\x5a\x11\x03\x01\x96\x0b\x00", 7));
  proto_get_switches(f);
  CHECK(!memcmp(f, "\x5a\x39\x05\x01\x20\x00\x00\x00", 8));
  // damaged reports never read past the end
  for (int n = 0; n < 200000; n++) {
    uint8_t r[64];
    size_t len = (size_t)rand() % 65;
    for (size_t i = 0; i < len; i++) r[i] = (uint8_t)rand();
    if (len) r[0] = 0x5a;
    if (len > 1 && n & 1) r[1] = 0x11;
    sb_reply a = proto_parse(r, len);
    for (int e = 0; a.kind == R_PARAMS && e < a.count; e++) {
      uint8_t ns, id;
      float v;
      if (!proto_param(r, len, e, &ns, &id, &v)) break;
    }
  }
}
static void t_fast_taps(void) {
  ready();
  int from = card.sent;
  card.delay = 8;  // about what a real interrupt endpoint takes
  for (int i = 1; i <= 10; i++) WANT(S_BASS, i * 5), run(1);
  run(300);
  CHECK(PAR(0x19) == 0.5f && value(S_BASS) == 50);
  CHECK(count(0x12, from) <= 3);
}
static void t_order(void) {
  ready();
  card.direct = 1;
  fake_unplug(&card, now);
  fake_plug(&card, now);
  run(2000);
  CHECK(value(S_DIRECT) == 1);
  int from = card.sent;
  sb_profiles p;
  profiles_defaults(&p);
  profiles_apply(&p, 0, &ctl, now);
  run(6000);
  CHECK(ctl.state == CARD_READY && !card.direct);
  // Direct Mode goes off first; nothing else is sent before the card is back
  int first = -1, band = -1, eq_on = -1, level = -1, on = -1;
  for (int i = from; i < card.sent; i++) {
    const uint8_t *r = card.log[i];
    if (r[1] == 0x39 && r[2] == 3 && first < 0) first = i;
    if (r[1] == 0x12 && r[5] >= 0x0b && r[5] <= 0x14) band = i;
    if (r[1] == 0x12 && r[5] == 0x09) eq_on = i;
    if (r[1] == 0x12 && r[5] == 0x19) level = i;
    if (r[1] == 0x12 && r[5] == 0x18) on = i;
  }
  CHECK(first >= 0 && first < band && band < eq_on && level < on);
  CHECK(PAR(0x0b) == 3 && PAR(0x0f) == -1 && PAR(9) == 1 && PAR(0x18) == 1 && PAR(0x19) == 0.2f);
  CHECK(!profiles_changed(&p, &ctl));
  WANT(S_BAND0, 40);
  CHECK(profiles_changed(&p, &ctl));
}
static void t_direct_round_trip(void) {
  for (uint32_t away = 300; away <= 4500; away += 700) {
    ready();
    card.absence = away;
    WANT(S_DIRECT, 1);
    run(800);
    CHECK(ctl.state == CARD_SWITCHING);
    WANT(S_BASS, 80);  // pressed while it is away
    run(away + 2500);
    CHECK(ctl.state == CARD_READY && value(S_DIRECT) == 1 && card.direct_changes == 1 && PAR(0x19) == 0.8f);
  }
  ready();  // the card accepts it and never leaves
  card.absence = 0;
  card.direct = 1;  // already on: the fake does not leave
  ctl.row[S_DIRECT].value = 0;
  WANT(S_DIRECT, 1);
  run(4000);
  CHECK(ctl.state == CARD_READY && !ctl_busy(&ctl));
  ready();  // it leaves and never comes back
  card.absence = 1000000;
  WANT(S_DIRECT, 1);
  run(15000);
  CHECK(ctl.state == CARD_ABSENT);
}
static void t_absent(void) {
  fresh();
  run(100);
  CHECK(ctl.state == CARD_ABSENT && WANT(S_BASS, 70));
  run(5000);
  fake_plug(&card, now);
  run(2000);
  CHECK(PAR(0x19) == 0.7f);  // in time
  fake_unplug(&card, now);
  WANT(S_BASS, 10);
  run(11000);
  fake_plug(&card, now);
  run(2000);
  CHECK(PAR(0x19) == 0.7f);  // a press from long ago does not act now
}
static void t_knob(void) {
  ready();
  run(3000);
  PAR(0x19) = 0.33f;
  fake_dump(&card, now);
  run(20);
  CHECK(value(S_BASS) == 33);
  PAR(0x19) = 0.44f;  // turned without a word: found by asking
  run(20000);
  CHECK(value(S_BASS) == 44);
  card.output = 2;
  PAR(0x0b) = 5;
  run(12000);
  CHECK(value(S_OUTPUT) == OUT_SPEAKERS && value(S_BAND0) == 50);
}
static void t_stale_report(void) {
  ready();
  run(3000);
  float old = PAR(0x19);
  WANT(S_BASS, 90);
  run(5);
  CHECK(PAR(0x19) == 0.9f);
  PAR(0x19) = old;
  fake_dump(&card, now);  // made before our write, arrives after it
  PAR(0x19) = 0.9f;
  run(100);
  CHECK(value(S_BASS) == 90);
  run(15000);
  CHECK(value(S_BASS) == 90 && PAR(0x19) == 0.9f);
}
static void t_trouble(void) {
  ready();
  card.silent = 1;
  WANT(S_BASS, 60);
  run(2000);
  CHECK(PAR(0x19) == 0.6f && value(S_BASS) == 60 && !ctl.row[S_BASS].refused);
  card.stall = 2;
  WANT(S_BASS, 65);
  run(3000);
  CHECK(PAR(0x19) == 0.65f);
  card.reject = 0x26;
  card.reject_count = 1000;
  int from = card.sent;
  WANT(S_SCOUT, 1);
  run(3000);
  CHECK(ctl.row[S_SCOUT].refused && count(0x26, from) == 1 && value(S_SCOUT) == -999);
  card.reject_count = 0;
  WANT(S_SCOUT, 1);
  run(100);
  CHECK(card.scout == 1 && value(S_SCOUT) == 1);
  card.delay = 700;  // every answer comes too late
  WANT(S_BASS, 20);
  run(5000);
  CHECK(PAR(0x19) == 0.2f && !ctl.row[S_BASS].want);
  card.delay = 0;
  run(15000);
  CHECK(ctl.state == CARD_READY && value(S_BASS) == 20);
  fresh();
  card.deaf = true;
  fake_plug(&card, now);
  run(4000);
  CHECK(ctl.state == CARD_SILENT);
  card.deaf = false;
  run(8000);
  CHECK(ctl.state == CARD_READY);
  // quiet for a while without leaving: a change made on the card then shows again later
  ready();
  run(20000);
  card.deaf = true;
  run(60000);
  card.deaf = false;
  card.output = card.output == 4 ? 2 : 4;
  card.param[1][0x19] = 0.33f;
  run(90000);
  CHECK(value(S_OUTPUT) == (card.output == 4 ? OUT_HEADPHONES : OUT_SPEAKERS) && value(S_BASS) == 33);
}
static void t_volume(void) {
  for (uint8_t v = 0; v <= 2; v++) {
    fresh();
    card.uac = v;
    fake_plug(&card, now);
    run(2000);
    CHECK(ctl.state == CARD_READY && ctl.vol.found == (v > 0) && ctl_has(&ctl, S_VOLUME) == (v > 0));
    if (!v) continue;
    CHECK(ctl.vol.version == v && ctl.vol.channels == 2 && ctl.vol.min == -96 * 256);
    for (int p = 0; p <= 100; p++) {
      WANT(S_VOLUME, p);
      run(20);
      CHECK(value(S_VOLUME) == p && card.volume[0] == card.volume[1] && uac_to_percent(&ctl.vol, card.volume[0]) == p);
    }
    CHECK(card.volume[0] == 0);
    card.volume[0] = -30 * 256;
    run(5000);
    CHECK(value(S_VOLUME) == 50);
  }
  fresh();  // it has one but does not answer: hide it, keep the rest
  fake_plug(&card, now);
  card.uac = 0;
  run(3000);
  CHECK(ctl.state == CARD_READY && !ctl_has(&ctl, S_VOLUME));
  // broken descriptors
  uint8_t d[256], e[256];
  card.uac = 1;
  size_t len = fake_descriptor(&card, d);
  for (int n = 0; n < 200000; n++) {
    memcpy(e, d, len);
    for (int k = 0; k < 4; k++) e[(size_t)rand() % len] = (uint8_t)rand();
    size_t cut = (size_t)rand() % (len + 1);
    uint8_t *h = malloc(cut ? cut : 1);  // exact size, so a read past the end is caught
    memcpy(h, e, cut);
    uac_find(h, cut);
    free(h);
  }
}
static void t_unknown(void) {
  ready();
  fake_unplug(&card, now);
  card.present = true;
  int from = card.sent;
  ctl_attached(&ctl, true, SB_VENDOR, 0x1234, NULL, 0, now);
  CHECK(ctl.state == CARD_UNKNOWN && !WANT(S_BASS, 50));
  run(5000);
  CHECK(card.sent == from);
  ctl_attached(&ctl, false, SB_VENDOR, 0x329b, NULL, 0, now);  // the right card without a control channel
  run(5000);
  CHECK(ctl.state == CARD_UNKNOWN && card.sent == from);
}
static void t_wedged(void) {
  ready();
  run(3000);
  card.stall = 1000;
  int from = card.sent;
  WANT(S_BASS, 60);
  WANT(S_SURROUND, 20);
  run(4000);
  CHECK(ctl.state == CARD_SILENT && card.sent - from <= 5 && !ctl.row[S_SURROUND].want);
  run(60000);
  CHECK(ctl.state == CARD_SILENT && card.sent - from <= 10 && ctl.stalled);
  card.stall = 0;
  fake_unplug(&card, now);  // the power was taken away and came back
  run(1000);
  fake_plug(&card, now);
  run(5000);
  CHECK(ctl.state == CARD_READY && value(S_BASS) != 60);
}
static void t_slow_transfers(void) {
  ready();
  card.slow = 900;  // longer than an answer may take, shorter than the USB stack waits
  int from = card.sent;
  WANT(S_BASS, 33);
  WANT(S_SURROUND, 44);
  run(8000);
  CHECK(PAR(0x19) == 0.33f && PAR(0x01) == 0.44f && !ctl.row[S_BASS].want && !ctl.row[S_SURROUND].want);
  CHECK(count(0x12, from) == 2);
  run(30000);
  CHECK(ctl.state == CARD_READY && ctl_has(&ctl, S_VOLUME));  // one slow answer does not hide the volume
}
static void t_late_ack(void) {
  ready();
  run(3000);
  card.delay = 900;  // the answer to the first try of `bass` arrives during the next command
  WANT(S_BASS, 70);
  run(700);
  card.delay = 0;
  PAR(0x19) = 0.1f;  // and that first try never reached the card's memory
  run(6000);
  CHECK(value(S_BASS) == (int)(PAR(0x19) * 100 + 0.5f));  // the page shows what the card has
}
static void t_missing_questions(void) {
  fresh();
  card.no_reads = true;
  card.dump_every = 2000;
  fake_plug(&card, now);
  run(6500);
  CHECK(ctl.state == CARD_READY && value(S_SURROUND) == 67);  // from the lists the card sends by itself
  WANT(S_BASS, 12);
  run(500);
  CHECK(PAR(0x19) == 0.12f);
  // no way to see whether Direct Mode is on: switch it off once at most, each time costs a restart of the card
  fresh();
  card.no_switches = true;
  fake_plug(&card, now);
  run(6000);
  CHECK(ctl.state == CARD_READY && value(S_DIRECT) == -999);
  int from = card.sent;
  for (int i = 0; i < 5; i++) {
    WANT(S_DIRECT, 0);
    run(8000);
  }
  int writes = 0;
  for (int i = from; i < card.sent; i++) writes += card.log[i % 4096][1] == 0x39 && card.log[i % 4096][2] == 3;
  CHECK(writes == 1);
}
static void t_faults_everywhere(void) {
  // Each kind of fault at each step of a whole sound-mode change; the page must end up telling the truth.
  for (int kind = 0; kind < 4; kind++)
    for (int step = 0; step < 90; step++) {
      ready();
      card.dump_every = step % 3 ? 0 : 700;
      sb_profiles p;
      profiles_defaults(&p);
      profiles_apply(&p, step % 5, &ctl, now);
      run((uint32_t)step);
      if (kind == 0) card.silent = 1;
      if (kind == 1) card.stall = 1;
      if (kind == 2) fake_unplug(&card, now), run(300), fake_plug(&card, now);
      if (kind == 3) card.delay = 640;
      run(50);
      if (kind == 3) card.delay = 0;
      run(40000);
      CHECK(ctl.state == CARD_READY && !ctl_busy(&ctl));
      for (int i = 0; i < S_COUNT; i++) {
        const sb_setting *s = &model_g8.settings[i];
        if (s->kind == K_FLOAT) CHECK(value(i) == proto_from_float(s, card.param[1][s->id]));
      }
      CHECK(!profiles_changed(&p, &ctl));
    }
}
static void t_clock_wraps(void) {
  fresh();
  now = 0xffffffffu - 3000;
  fake_plug(&card, now);
  card.absence = 1400;
  for (int i = 0; i < 2000; i++) ctl_tick(&ctl, now), fake_tick(&card, now), now++;
  CHECK(ctl.state == CARD_READY);
}

// --- profiles and settings

static uint8_t flash_mem[IMG_SETTINGS + IMG_SETTINGS_SECTORS * 4096];
static int power;  // operations left before the power goes; -1 = mains
static bool settings_write(void *ctx, int sector, const uint8_t *d, size_t len) {
  (void)ctx;
  uint8_t *to = flash_mem + IMG_SETTINGS + sector * 4096;
  if (!power) return false;
  if (power > 0) power--;
  memset(to, 0xff, 4096);
  if (!power) return false;
  if (power > 0 && !--power) len = len / 2;
  for (size_t i = 0; i < len; i++) to[i] &= d[i];
  return power != 0;
}
static const sb_flash settings_flash = {flash_mem + IMG_SETTINGS, IMG_SETTINGS_SECTORS, settings_write, NULL};

static void t_names(void) {
  sb_profiles p;
  profiles_defaults(&p);
  CHECK(profiles_find(&p, "movies") == 0 && profiles_find(&p, "no-effects") == 4 && profiles_find(&p, "NoEffects") == 4);
  CHECK(profiles_find(&p, "2") == 1 && profiles_find(&p, "0") == -1 && profiles_find(&p, "99") == -1 && profiles_find(&p, "") == -1);
  char name[PROFILE_NAME + 1];
  CHECK(profile_name(name, "  أفلام  ") && !strcmp(name, "أفلام"));
  CHECK(profile_name(name, "ليلة الأفلام الطويلة جدا") && strlen(name) <= PROFILE_NAME);
  CHECK((name[strlen(name) - 1] & 0xc0) == 0x80 && !profile_name(name, "   "));
  sb_profile f = p.item[1];
  int n = 0;
  while (profiles_add(&p, &f, NULL) >= 0) n++;
  CHECK(p.count == PROFILE_MAX && n == PROFILE_MAX - 5 && p.active == PROFILE_MAX - 1);
  for (int i = 0; i < 5; i++) CHECK(!profiles_remove(&p, i));  // the built-in ones stay
  CHECK(profiles_remove(&p, 6) && p.count == PROFILE_MAX - 1 && p.active == PROFILE_MAX - 2);
  while (profiles_remove(&p, 5)) {}
  CHECK(p.count == 5 && p.active == 5);
}
static void t_store(void) {
  sb_settings s, r;
  power = -1;
  memset(flash_mem, 0xff, sizeof flash_mem);
  CHECK(!store_load(&settings_flash, &s) && s.profiles.count == 5 && !s.presets && s.dolby == DOLBY_NORMAL && s.scout == NEVER);
  strcpy(s.wifi.ssid, "home");
  for (int i = 0; i < 40; i++) {
    s.profiles.item[0].level[0] = (uint8_t)i;
    CHECK(store_save(&settings_flash, &s) && store_load(&settings_flash, &r) && !memcmp(&s, &r, sizeof s));
  }
  // a power cut at every step of a save: the old or the new settings, never rubbish
  for (int cut = 0; cut < 4; cut++)
    for (int i = 0; i < 20; i++) {
      sb_settings before = s;
      s.profiles.item[0].level[0] = (uint8_t)(50 + i);
      power = cut;
      store_save(&settings_flash, &s);
      power = -1;
      CHECK(store_load(&settings_flash, &r));
      CHECK(!memcmp(&r, &s, sizeof s) || !memcmp(&r, &before, sizeof s));
      s = r;
    }
  // the largest settings there can be
  memset(&s.wifi, 'x', sizeof s.wifi);
  s.wifi.ssid[32] = s.wifi.pass[64] = 0;
  while (profiles_add(&s.profiles, &s.profiles.item[0], "Twenty letters long!") >= 0) {}
  for (s.presets = 0; s.presets < PRESET_MAX; s.presets++) s.preset[s.presets] = (sb_preset){"Twenty letters long!", {120, -120}};
  s.dolby = DOLBY_NIGHT, s.scout = 1;
  CHECK(store_save(&settings_flash, &s) && store_load(&settings_flash, &r) && !memcmp(&s, &r, sizeof s));
}

// --- updates

static uint32_t flash_ops;
static void cut_power(void) {
  extern void power_gone(void);
  power_gone();
}
static void fl_erase(void *c, uint32_t at, uint32_t len) {
  (void)c;
  for (uint32_t i = 0; i < len; i += 4096) {
    flash_ops++;
    if (power == 0) return;
    if (power > 0 && !--power) {
      memset(flash_mem + at + i, 0xff, 2000);
      cut_power();
    }
    memset(flash_mem + at + i, 0xff, 4096);
  }
}
static void fl_program(void *c, uint32_t at, const uint8_t *d, uint32_t len) {
  (void)c;
  flash_ops++;
  bool half = power > 0 && !--power;
  for (uint32_t i = 0; i < (half ? len / 2 : len); i++) flash_mem[at + i] &= d[i];
  if (half) cut_power();
}
static const img_flash boot_flash = {flash_mem, fl_erase, fl_program, NULL, NULL};
#include <setjmp.h>
static jmp_buf gone;
void power_gone(void) { longjmp(gone, 1); }

static uint32_t make_image(uint8_t *out, uint32_t size, uint8_t seed) {
  img_header h = {IMG_MAGIC, IMG_BOARD, size, 0, "test", 0};
  uint8_t *p = out + IMG_HEADER;
  memset(out, 0, IMG_HEADER);
  for (uint32_t i = 0; i < size; i++) p[i] = (uint8_t)(i * 7 + seed);
  uint32_t v[2] = {0x20042000, 0x10000000 + IMG_APP + 0x1f1};
  memcpy(p, v, 8);
  h.crc = sb_crc32(0, p, size);
  h.version[0] = (char)('0' + seed);
  h.header_crc = sb_crc32(0, &h, offsetof(img_header, header_crc));
  memcpy(out, &h, sizeof h);
  return size + IMG_HEADER;
}
static uint8_t image[IMG_SLOT_SIZE];
static bool send_image(uint32_t size, uint32_t piece) {
  static img_upload u;
  if (!img_upload_begin(&u, &boot_flash, size)) return false;
  for (uint32_t i = 0; i < size; i += piece)
    if (!img_upload_data(&u, &boot_flash, image + i, size - i < piece ? size - i : piece)) return false;
  return img_upload_end(&u, &boot_flash);
}
static char running(void) { return ((img_header *)(void *)(flash_mem + IMG_APP))->version[0]; }

static void t_update(void) {
  power = -1;
  memset(flash_mem, 0xff, sizeof flash_mem);
  CHECK(!img_boot(&boot_flash));  // nothing there: USB boot mode
  uint32_t n = make_image(image, 30000, 1);
  memcpy(flash_mem + IMG_APP, image, n);
  CHECK(img_boot(&boot_flash) && running() == '1');
  n = make_image(image, 45000, 2);
  for (uint32_t piece = 1; piece < 9000; piece = piece * 3 + 1) {
    CHECK(send_image(n, piece));
    CHECK(running() != '2' || piece > 1);
    CHECK(img_boot(&boot_flash) && running() == '2' && img_state_read(&boot_flash).phase == IMG_TRIAL);
    CHECK(((img_header *)(void *)(flash_mem + IMG_BACKUP))->version[0] == '1');  // the one before is kept
    CHECK(!send_image(n, 1000));  // not while it is on trial
    img_state_write(&boot_flash, (img_state){IMG_GOOD, 0, 0});
  }
  // a bad build: three starts, then the old one is back
  CHECK(send_image(n, 1460));
  for (int i = 0; i < 3; i++) CHECK(img_boot(&boot_flash) && running() == '2');
  CHECK(img_boot(&boot_flash) && running() == '1' && img_state_read(&boot_flash).rolled_back);
  // refused files
  make_image(image, 45000, 3);
  CHECK(!send_image(n - 1, 1460) && !send_image(100, 50));
  image[20000] ^= 1;
  CHECK(!send_image(n, 1460) && img_boot(&boot_flash) && running() == '1');
  image[4] ^= 1;
  CHECK(!send_image(n, 1460));
  for (uint32_t i = 0; i < n; i++) image[i] = (uint8_t)rand();
  CHECK(!send_image(n, 1460) && img_boot(&boot_flash) && running() == '1');
}
static void t_update_power_cuts(void) {
  static uint8_t start[sizeof flash_mem];
  memset(flash_mem, 0xff, sizeof flash_mem);
  uint32_t n = make_image(image, 30000, 1);
  memcpy(flash_mem + IMG_APP, image, n);
  memset(flash_mem + IMG_SETTINGS, 0x55, 4096);
  memcpy(start, flash_mem, sizeof start);
  n = make_image(image, 45000, 2);
  volatile int cut;
  for (cut = 1; cut < 100000; cut++) {  // one cut at every single flash operation, from upload to roll-back
    memcpy(flash_mem, start, sizeof start);
    power = cut;
    volatile bool finished = false;
    if (!setjmp(gone)) {
      if (send_image(n, 1460))
        for (int i = 0; i < 5; i++) img_boot(&boot_flash);
      finished = true;
    }
    power = -1;
    bool ok = img_boot(&boot_flash);
    CHECK(ok && img_valid(&boot_flash, IMG_APP) && (running() == '1' || running() == '2'));
    for (int i = 0; i < 4; i++) ok &= img_boot(&boot_flash);
    CHECK(ok && flash_mem[IMG_SETTINGS] == 0x55 && flash_mem[IMG_SETTINGS + 4095] == 0x55);
    if (failures > 20) return;
    if (finished) break;
  }
  CHECK(cut > 300 && cut < 100000);
}

// --- recorder

static sb_record rec;
static char text[200000];
static size_t report_text(void) {
  uint32_t pos = 0;
  size_t n = 0, got;
  while ((got = rec_text(&rec, &pos, text + n, 2200))) n += got;
  text[n] = 0;
  return n;
}
static void t_record(void) {
  rec_init(&rec, false);
  rec_note(&rec, 5, "first");
  uint8_t serial[64] = {0x5a, 0x09, 0x14, 0x03, 'S', 'E', 'C', 'R', 'E', 'T'}, poll[64] = {0x5a, 0x2c, 1, 1};
  rec_add(&rec, 6, REC_IN, serial, 64);
  uint8_t big[1024];
  memset(big, 0xab, sizeof big);
  rec_add(&rec, 7, REC_DESCRIPTOR, big, sizeof big);
  for (uint32_t i = 0; i < 20000; i++) {
    uint8_t r[64] = {0x5a, 0x12, (uint8_t)i, (uint8_t)(i >> 8)};
    rec_add(&rec, i, i & 1 ? REC_IN : REC_OUT, r, 64);
    if (i % 977 == 0) report_text();
  }
  for (int i = 0; i < 500; i++) rec_add(&rec, 99999, REC_OUT, poll, 64);
  report_text();
  CHECK(!strncmp(text, "5 note first\n6 in 5a091403\n7 desc abab", 38) && strstr(text, "5a2c0101 x500\n"));
  CHECK(!strstr(text, "534543") && strstr(text, "19999 in 5a121f4e"));
  // read in pieces while new records push out old ones: every line is still a whole record, in order
  char piece[2401];
  uint32_t pos = 0, last = 0, t = 100000;
  size_t n, pieces = 0;
  while ((n = rec_text(&rec, &pos, piece, sizeof piece - 1))) {
    piece[n] = 0;
    for (char *l = strtok(piece, "\n"); l; l = strtok(NULL, "\n")) {
      unsigned long at;
      char what[8];
      bool good = sscanf(l, "%lu %7s", &at, what) == 2 && (at >= last || !at) && at < t && (!strcmp(what, "in") || !strcmp(what, "out") || !strcmp(what, "note") || !strcmp(what, "desc"));
      if (!good) CHECK(good);
      last = (uint32_t)at;
    }
    if (pieces++ < 40)
      for (int i = 0; i < 9; i++, t++) {
        uint8_t r[64] = {0x5a, 0x12, (uint8_t)t, 1, (uint8_t)(t >> 8)};
        rec_add(&rec, t, REC_OUT, r, 64);
      }
  }
  CHECK(pieces > 8 && last == t - 1);
  rec_init(&rec, true);
  rec_note(&rec, 1, "again");
  report_text();
  CHECK(strstr(text, "5 note first") && strstr(text, "1 note again"));
  rec.ring_at = 60000;
  rec_init(&rec, true);
  CHECK(rec.first_len == 0);
}

// --- Wi-Fi

static sb_wifi wifi;
static sb_settings set;
static wifi_command step(uint32_t ms) {  // the first command within `ms`
  for (uint32_t end = now + ms; now != end; now++) {
    wifi_command c = wifi_next(&wifi, &set, now);
    if (c) return now++, c;
  }
  return WIFI_NONE;
}
static void t_wifi(void) {
  now = 0;
  memset(&set, 0, sizeof set);
  wifi_start(&wifi, &set, now);
  CHECK(wifi.state == WIFI_HOTSPOT && step(10) == WIFI_AP_ON && step(600000) == WIFI_NONE);
  CHECK(!wifi_submit(&wifi, "", "12345678", now) && !wifi_submit(&wifi, "a", "short", now));
  CHECK(wifi_submit(&wifi, "home", "wrong-password", now) && step(5000) == WIFI_JOIN && !strcmp(wifi.target.ssid, "home"));
  wifi_down(&wifi, &set, WIFI_BAD_PASSWORD, now);
  CHECK(wifi.state == WIFI_HOTSPOT && wifi.ap_on && wifi.result && !set.wifi.ssid[0]);
  CHECK(wifi_submit(&wifi, "home", "right-password", now) && step(5000) == WIFI_JOIN);
  CHECK(wifi_up(&wifi, &set, now) && !strcmp(set.wifi.pass, "right-password"));
  CHECK(step(60000) == WIFI_NONE);  // the phone still needs the hotspot to read the new address
  wifi_page_served(&wifi, false, now);
  CHECK(step(20000) == WIFI_AP_OFF && step(3600000) == WIFI_NONE);
  // changing to a network that does not work brings the old one back
  CHECK(wifi_submit(&wifi, "office", "password1", now) && step(5000) == WIFI_JOIN && !strcmp(wifi.target.ssid, "office"));
  wifi_down(&wifi, &set, WIFI_NOT_FOUND, now);
  CHECK(step(5000) == WIFI_JOIN && !strcmp(wifi.target.ssid, "home"));
  CHECK(!wifi_up(&wifi, &set, now) && !strcmp(set.wifi.ssid, "home"));
  // and to one that does
  wifi_submit(&wifi, "office", "password2", now);
  step(5000);
  CHECK(wifi_up(&wifi, &set, now) && !strcmp(set.wifi.ssid, "office") && !strcmp(set.wifi_before.ssid, "home"));
  // the router is switched off: try both, open the hotspot, keep trying, recover
  wifi_down(&wifi, &set, WIFI_FAILED, now);
  int joins = 0, home = 0;
  bool ap = false;
  for (int i = 0; i < 12; i++) {
    wifi_command c = step(60000);
    if (c == WIFI_JOIN) joins++, home += !strcmp(wifi.target.ssid, "home"), wifi_down(&wifi, &set, WIFI_NOT_FOUND, now);
    if (c == WIFI_AP_ON) ap = true;
  }
  CHECK(ap && joins >= 10 && home >= 4);
  wifi_page_served(&wifi, true, now);  // somebody is on the setup page
  uint32_t at = now;
  CHECK(step(200000) == WIFI_JOIN && now - at >= 120000);
  while (strcmp(wifi.target.ssid, "office")) wifi_down(&wifi, &set, WIFI_FAILED, now), step(60000);
  CHECK(!wifi_up(&wifi, &set, now) && step(200000) == WIFI_AP_OFF);
  // the button opens the hotspot although all is well, and closes it again
  wifi_button(&wifi, now);
  CHECK(step(10) == WIFI_AP_ON && wifi.state == WIFI_ONLINE && step(300000) == WIFI_NONE);
  wifi_page_served(&wifi, false, now);  // a page open at home does not cut it short
  CHECK(step(290000) == WIFI_NONE && step(20000) == WIFI_AP_OFF);
  // no answer at all from the radio
  wifi_down(&wifi, &set, WIFI_FAILED, now);
  CHECK(step(10) == WIFI_JOIN && step(44000) == WIFI_NONE && step(20000) == WIFI_JOIN);
}

// --- web requests

static sb_app app;
static sb_response out;
static void ask_host(const char *line, const char *headers, bool hotspot) {
  char buf[1024];
  http_request r;
  size_t used;
  int n = snprintf(buf, sizeof buf, "%s HTTP/1.1\r\n%s\r\n", line, headers);
  http_parsed p = http_parse(buf, (size_t)n, &r, &used);
  if (p != HTTP_OK) {
    out.status = p == HTTP_BAD ? 400 : 0;
    return;
  }
  app_request(&app, &r, hotspot, &out, now);
  out.body[out.len] = 0;
}
#define ASK(line) ask_host(line, "Host: 192.168.1.50\r\n", false)
#define DO(line) ask_host("POST " line, "Host: 192.168.1.50\r\nX-SB: 1\r\n", false)
static void app_run(uint32_t ms) {
  for (uint32_t end = now + ms; now != end; now++) fake_tick(&card, now), app_tick(&app, now);
}
static void t_web(void) {
  now = 1000;
  power = -1;
  memset(flash_mem, 0xff, sizeof flash_mem);
  rec_init(&rec, false);
  app_init(&app, &card.port, &settings_flash, &boot_flash, &rec, now);
  fake_init(&card, &app.ctl);
  strcpy(app.ap_name, "SoundBlaster-1234");
  ASK("GET /output/speakers");
  CHECK(out.status == 503);
  fake_plug(&card, now);
  app_run(2000);
  CHECK(card.output == 2);
  ASK("GET /profile/games");
  CHECK(out.status == 200 && !strcmp(out.body, "Games"));
  app_run(500);
  CHECK(PAR(1) == 0.25f && PAR(9) == 1 && PAR(0x0b) == -4);
  ASK("GET /profile/next");
  CHECK(!strcmp(out.body, "Music"));
  ASK("GET /profile/No%20effects");
  app_run(500);
  CHECK(out.status == 200 && PAR(0) == 0 && PAR(9) == 0);
  ASK("GET /output/toggle");
  app_run(100);
  CHECK(!strcmp(out.body, "Headphones") && card.output == 4);
  ASK("GET /bass/40");
  ASK("GET /bass/up");
  app_run(100);
  CHECK(!strcmp(out.body, "45") && PAR(0x19) == 0.45f && PAR(0x18) == 1);
  ASK("GET /scout/toggle");
  app_run(100);
  CHECK(card.scout == 1);
  ASK("GET /scout/toggle");
  app_run(100);
  CHECK(card.scout == 0);
  ASK("GET /volume/50");
  app_run(100);
  CHECK(card.volume[0] == -30 * 256);
  ASK("GET /eq/off");
  app_run(100);
  CHECK(out.status == 200 && PAR(9) == 0);
  ASK("GET /direct/on");
  app_run(5000);
  CHECK(card.direct == 1);
  ASK("GET /scout/on");
  app_run(5000);
  CHECK(card.direct == 0 && card.scout == 1);
  ASK("GET /nonsense/on");
  CHECK(out.status == 404);
  ASK("GET /profile/nobody");
  CHECK(out.status == 404);
  ask_host("GET /scout/off", "Host: soundblaster.local\r\nSec-Purpose: prefetch;prerender\r\n", false);
  app_run(100);
  CHECK(card.scout == 1);
  // settings
  DO("/api/set?band0=-35&eq_on=1");
  app_run(200);
  CHECK(out.status == 200 && PAR(0x0b) == -3.5f && PAR(9) == 1);
  DO("/api/set?band0=abc");
  CHECK(out.status == 400);
  ask_host("POST /api/set?band0=10", "Host: 192.168.1.50\r\n", false);
  CHECK(out.status == 403);
  ask_host("GET /api/state", "Host: evil.example\r\n", false);
  CHECK(out.status == 403);
  DO("/api/mode?op=new&name=%D9%84%D9%8A%D9%84%22+x");
  CHECK(out.status == 200 && app.set.profiles.count == 6 && !strcmp(app.set.profiles.item[5].name, "ليل\" x"));
  DO("/api/mode?op=delete&i=0");
  CHECK(out.status == 400 && app.set.profiles.count == 6);
  DO("/api/mode?op=new&name=Night");
  DO("/api/mode?op=delete&i=5");
  CHECK(out.status == 200 && app.set.profiles.count == 6 && app.set.profiles.active == 5);
  DO("/api/mode?op=use&i=-1");
  CHECK(out.status == 200 && app.set.profiles.active == 6);
  DO("/api/mode?op=use&i=");
  CHECK(out.status == 400);
  DO("/api/mode?op=use");
  CHECK(out.status == 400);
  DO("/api/preset?op=delete&i=x");
  CHECK(out.status == 400);
  DO("/api/mode?op=use&i=-2");
  CHECK(out.status == 400);
  ask_host("GET /api/nix", "Host: 192.168.1.50\r\n", false);
  CHECK(out.status == 404);
  DO("/api/nix");
  CHECK(out.status == 404);
  ASK("GET /output/nowhere");
  CHECK(out.status == 404);
  ASK("GET /api/report");
  CHECK(out.kind == BODY_REPORT);
  DO("/api/scan");
  CHECK(app.scan_wanted);
  app.scans = SCAN_MAX;
  for (int i = 0; i < SCAN_MAX; i++) app.scan[i] = (sb_scan){.rssi = -100, .locked = true}, memset(app.scan[i].ssid, 1, 32);
  ASK("GET /api/scan");
  CHECK(out.len < BODY_MAX - 1 && !strcmp(out.body + out.len - 2, "]}"));
  app.scans = 0, app.scan_wanted = false;
  DO("/api/preset?op=new&name=Mine&bands=10,20,30,-40,5,0,0,0,120,-120");
  CHECK(out.status == 200 && app.set.presets == 1 && app.set.preset[0].band[3] == -40 && app.set.preset[0].band[9] == -120);
  DO("/api/preset?op=new&name=Mine&bands=10,20");
  CHECK(out.status == 400);
  DO("/api/preset?op=new&name=Mine&bands=10,20,30,-40,5,0,0,0,120,-120,1");
  CHECK(out.status == 400);
  DO("/api/preset?op=new&name=Mine&bands=10,20,30,-40,5,0,0,0,120,121");
  CHECK(out.status == 400);
  DO("/api/preset?op=new&name=+&bands=10,20,30,-40,5,0,0,0,120,-120");
  CHECK(out.status == 400);
  while (out.status != 409) DO("/api/preset?op=new&name=More&bands=0,0,0,0,0,0,0,0,0,0");
  CHECK(app.set.presets == PRESET_MAX);
  ASK("GET /api/state");
  CHECK(out.len < BODY_MAX - 1000);
  while (app.set.presets > 1) DO("/api/preset?op=delete&i=1");
  DO("/api/preset?op=delete&i=1");
  CHECK(out.status == 400 && !strcmp(app.set.preset[0].name, "Mine"));
  ASK("GET /api/state");
  CHECK(out.status == 200 && strstr(out.body, "\"card\":\"ready\"") && strstr(out.body, "{\"name\":\"Night\",\"icon\":0}"));
  CHECK(strstr(out.body, "\"presets\":[{\"name\":\"Mine\",\"bands\":[10,20,30,-40,5,0,0,0,120,-120]}]") && strstr(out.body, "\"band0\":-35") && out.len < 2500);
  app_run(3000);
  sb_settings s;
  CHECK(store_load(&settings_flash, &s) && s.profiles.count == 6 && s.presets == 1 && s.dolby == DOLBY_NORMAL && s.scout == 1);
  // the two choices the card cannot be asked for come back after a restart, and are told to the card again
  DO("/api/set?dolby=2");
  app_run(3000);
  card.scout = 0;
  app_init(&app, &card.port, &settings_flash, &boot_flash, &rec, now);
  fake_plug(&card, now);
  app_run(3000);
  int16_t v;
  CHECK(ctl_value(&app.ctl, S_DOLBY, &v) && v == DOLBY_NIGHT && ctl_value(&app.ctl, S_SCOUT, &v) && v == 1 && card.scout == 1);
  // hotspot: a phone looking for the internet is sent to the page
  ask_host("GET /generate_204", "Host: connectivitycheck.gstatic.com\r\n", true);
  CHECK(out.status == 302 && !strcmp(out.location, "http://" HOTSPOT_IP_TEXT "/"));
  ask_host("GET /", "Host: " HOTSPOT_IP_TEXT "\r\n", true);
  CHECK(out.status == 200 && out.kind == BODY_PAGE);
  DO("/api/wifi?name=home&password=short");
  CHECK(out.status == 400);
  DO("/api/wifi?name=my%20home&password=pa%26ss+word");
  CHECK(out.status == 200 && !strcmp(app.wifi.target.ssid, "my home") && !strcmp(app.wifi.target.pass, "pa&ss word"));
  ASK("GET /api/state");
  CHECK(!strstr(out.body, "pa&ss"));
  // an update on trial is accepted as soon as somebody reaches the page
  img_state_write(&boot_flash, (img_state){IMG_TRIAL, 1, 0});
  app_init(&app, &card.port, &settings_flash, &boot_flash, &rec, now);
  app_run(60000);
  CHECK(!app.restart && img_state_read(&boot_flash).phase == IMG_TRIAL);
  ASK("GET /api/state");
  app_run(300000);
  CHECK(img_state_read(&boot_flash).phase == IMG_GOOD && !app.restart);
  // and one that nobody can reach starts again, for the bootloader to count
  img_state_write(&boot_flash, (img_state){IMG_TRIAL, 1, 0});
  app_init(&app, &card.port, &settings_flash, &boot_flash, &rec, now);
  app_run(300100);
  CHECK(app.restart);
}
static void t_hotspot(void) {
  static hotspot_leases l;
  uint8_t q[600], a[600];
  memset(q, 0, sizeof q);
  q[0] = 1, q[1] = 1, q[2] = 6, q[28] = 0xaa, q[33] = 1;
  memcpy(q + 236, "\x63\x82\x53\x63\x35\x01\x01\xff", 8);  // discover
  size_t n = dhcp_answer(&l, q, 300, a, sizeof a);
  CHECK(n > 240 && a[0] == 2 && a[16] == 192 && a[19] >= 10 && a[242] == 2);
  uint8_t ip = a[19];
  memcpy(q + 236, "\x63\x82\x53\x63\x35\x01\x03\x32\x04\xc0\xa8\x49\x00\xff", 14);
  q[248] = ip;
  n = dhcp_answer(&l, q, 300, a, sizeof a);
  CHECK(n && a[19] == ip && a[242] == 5);  // ack
  q[248] = 77;  // an address from another network it remembers
  n = dhcp_answer(&l, q, 300, a, sizeof a);
  CHECK(n && a[242] == 6);  // nak: it asks again
  memcpy(q + 236, "\x63\x82\x53\x63\x35\x01\x01\xff", 8);
  for (int i = 0; i < 40; i++) {
    q[33] = (uint8_t)i;
    n = dhcp_answer(&l, q, 300, a, sizeof a);
    CHECK(n && a[19] >= 10 && a[19] < 10 + HOTSPOT_LEASES);
  }
  const char dns[] = "\x12\x34\x01\x00\x00\x01\x00\x00\x00\x00\x00\x00\x03www\x01" "a\x03" "com\x00\x00\x01\x00\x01";
  n = dns_answer((const uint8_t *)dns, sizeof dns - 1, a, sizeof a);
  CHECK(n == sizeof dns - 1 + 16 && a[2] & 0x80 && a[7] == 1 && a[n - 4] == 192 && a[n - 1] == 1);
  memcpy(q, dns, sizeof dns - 1);
  q[sizeof dns - 1 - 3] = 28;  // AAAA: there is none, and say so at once
  n = dns_answer(q, sizeof dns - 1, a, sizeof a);
  CHECK(n == sizeof dns - 1 && a[7] == 0);
  for (int k = 0; k < 300000; k++) {
    size_t len = (size_t)rand() % 400;
    uint8_t *h = malloc(len ? len : 1);
    for (size_t i = 0; i < len; i++) h[i] = (uint8_t)rand();
    if (len > 243) memcpy(h, "\x01\x01\x06", 3), memcpy(h + 236, "\x63\x82\x53\x63", 4);
    size_t cap = (size_t)rand() % 600;
    CHECK(dhcp_answer(&l, h, len, a, cap) <= cap);
    if (len > 12) h[2] = 1, h[4] = 0, h[5] = 1;
    CHECK(dns_answer(h, len, a, cap) <= cap);
    free(h);
  }
}
static void t_http(void) {
  http_request r;
  size_t used;
  char b[2048];
  strcpy(b, "GET /a%2");
  CHECK(http_parse(b, strlen(b), &r, &used) == HTTP_MORE);
  strcpy(b, "POST /x?a=%41&b&c=1+2 HTTP/1.1\r\nhOsT: a\r\nContent-Length: 12\r\n\r\nbody");
  CHECK(http_parse(b, strlen(b), &r, &used) == HTTP_OK && r.post && r.body == 12 && !strcmp(r.host, "a"));
  char *n, *v;
  CHECK(http_arg(&r.query, &n, &v) && !strcmp(v, "A") && http_arg(&r.query, &n, &v) && !strcmp(n, "b") && !*v);
  CHECK(http_arg(&r.query, &n, &v) && !strcmp(v, "1 2") && !http_arg(&r.query, &n, &v));
  strcpy(b, "GET / HTTP/1.1\r\nTransfer-Encoding: chunked\r\n\r\n");
  CHECK(http_parse(b, strlen(b), &r, &used) == HTTP_BAD);
  strcpy(b, "\r\n\r\n");
  CHECK(http_parse(b, strlen(b), &r, &used) == HTTP_BAD);
  CHECK(http_is_own_host("192.168.1.5:80") && http_is_own_host("SoundBlaster.local") && http_is_own_host("sb") &&
        !http_is_own_host("a.com") && !http_is_own_host("1.2.3.4.evil.com") && !http_is_own_host(".local.com"));
  const char *seed = "POST /api/set?bass=%41&x=1 HTTP/1.1\r\nHost: a\r\nX-SB: 1\r\nContent-Length: 5\r\n\r\n";
  for (int k = 0; k < 300000; k++) {
    size_t len = strlen(seed);
    char *h = malloc(len);
    memcpy(h, seed, len);
    for (int m = 0; m < 3; m++) h[(size_t)rand() % len] = "%&=?/ \r\n:\0aZ\xff"[rand() % 13];
    if (http_parse(h, len, &r, &used) == HTTP_OK)
      while (http_arg(&r.query, &n, &v)) {}
    free(h);
  }
}

// Both lists full, every name as long as it gets in JSON: the answer must still be whole. And nothing is lost in a restart.
static void t_full(void) {
  now = 1000;
  power = -1;
  memset(flash_mem, 0xff, sizeof flash_mem);
  rec_init(&rec, false);
  app_init(&app, &card.port, &settings_flash, &boot_flash, &rec, now);
  fake_init(&card, &app.ctl);
  DO("/api/mode?op=new&name=early");
  CHECK(out.status == 409 && app.set.profiles.count == 5);  // no card, no values
  fake_plug(&card, now);
  app_run(3000);
#define QUOTES "%22%22%22%22%22%22%22%22%22%22%22%22%22%22%22%22%22%22%22%22"
  for (int i = 0; i < PROFILE_MAX - 5; i++) DO("/api/mode?op=new&name=" QUOTES);
  CHECK(out.status == 200 && app.set.profiles.count == PROFILE_MAX);
  DO("/api/mode?op=new&name=x");
  CHECK(out.status == 409);
  for (int i = 0; i < PRESET_MAX; i++) DO("/api/preset?op=new&name=" QUOTES "&bands=-120,-120,-120,-120,-120,-120,-120,-120,-120,-120");
  CHECK(out.status == 200 && app.set.presets == PRESET_MAX);
  DO("/api/preset?op=new&name=x&bands=0,0,0,0,0,0,0,0,0,0");
  CHECK(out.status == 409);
  memset(app.wifi.target.ssid, 1, 32);
  app.wifi.state = WIFI_JOINING;
  ASK("GET /api/state");
  CHECK(out.len < BODY_MAX - 1 && out.body[out.len - 1] == '}' && strstr(out.body, "\"up\":"));
  app_run(3000);
  DO("/api/preset?op=delete&i=0");
  DO("/api/restart");
  app_run(1000);  // the platform starts again now
  sb_settings s;
  CHECK(app.restart && store_load(&settings_flash, &s) && s.presets == PRESET_MAX - 1);
}

int main(void) {
  srand(1);
#define T(f) (test_name = #f, f())
  T(t_bytes), T(t_start), T(t_fast_taps), T(t_order), T(t_direct_round_trip), T(t_absent), T(t_knob), T(t_stale_report);
  T(t_trouble), T(t_volume), T(t_unknown), T(t_wedged), T(t_slow_transfers), T(t_late_ack), T(t_missing_questions), T(t_faults_everywhere), T(t_clock_wraps);
  T(t_names), T(t_store), T(t_update), T(t_update_power_cuts), T(t_record), T(t_wifi), T(t_http), T(t_hotspot), T(t_web), T(t_full);
  printf("%d checks, %d failed\n", checks, failures);
  return failures != 0;
}
