// The whole device on a PC: the core, the page, the pretend G8, a pretend radio and a pretend flash, on a real port.
//   test/sim.sh 8080     then open http://localhost:8080
// http://localhost:8080/sim/<word> plays the outside world: plug unplug knob button deaf wedge heal crashed
#include <arpa/inet.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include "app.h"
#include "fake.h"

static uint8_t flash[IMG_SETTINGS + IMG_SETTINGS_SECTORS * FLASH_SECTOR];
static void erase(void *c, uint32_t at, uint32_t n) { (void)c; memset(flash + at, 0xff, n); }
static void program(void *c, uint32_t at, const uint8_t *d, uint32_t n) { (void)c; for (uint32_t i = 0; i < n; i++) flash[at + i] &= d[i]; }
static bool save(void *c, int s, const uint8_t *d, size_t n) { uint32_t at = IMG_SETTINGS + (uint32_t)s * FLASH_SECTOR; erase(c, at, FLASH_SECTOR); program(c, at, d, (uint32_t)n); return true; }
static const img_flash images = {flash, erase, program, NULL, NULL};
static const sb_flash settings = {flash + IMG_SETTINGS, IMG_SETTINGS_SECTORS, save, NULL};

static sb_app app;
static sb_record rec;
static fake_card card;
static sb_response answer;
static char build[40];
static uint32_t base_ms, join_at, scan_at;

static uint32_t clock_ms(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return (uint32_t)(t.tv_sec * 1000 + t.tv_nsec / 1000000);
}
static uint32_t now(void) { return clock_ms() - base_ms; }

// The real USB port writes everything down; so does this one.
static bool send_report(void *ctx, const uint8_t r[SB_REPORT_LEN]) {
  if (!card.port.send_report(ctx, r)) return false;
  rec_add(&rec, now(), REC_OUT, r, SB_REPORT_LEN);
  return true;
}
static bool control(void *ctx, const sb_setup *s, uint8_t *data) { return card.port.control(ctx, s, data); }
static const sb_port port = {send_report, control, &card};

static void start(void) {
  base_ms = clock_ms();
  join_at = scan_at = 0;
  app_init(&app, &port, &settings, &images, &rec, 0);
  fake_init(&card, &app.ctl);
  rec_note(&rec, 0, "start");
  const img_header *h = (const void *)(flash + IMG_APP);
  snprintf(build, sizeof build, "%s", img_header_ok(h) ? h->version : "sim");
  app.build = build;
  strcpy(app.ap_name, "SoundBlaster-1234");
  strcpy(app.host, "soundblaster.local");
  fake_plug(&card, 0);
}

static void radio(uint32_t t) {
  if (wifi_next(&app.wifi, &app.set, t) == WIFI_JOIN) join_at = t + 2000;
  if (join_at && t >= join_at) {
    join_at = 0;
    bool there = strcmp(app.wifi.target.ssid, "Gone"), ok = there && strcmp(app.wifi.target.pass, "wrong-password");
    if (ok) {
      strcpy(app.ip, "192.168.1.50");
      app.rssi = -58;
      if (wifi_up(&app.wifi, &app.set, t)) app.dirty = true, app.dirty_at = t;
    } else {
      wifi_down(&app.wifi, &app.set, there ? WIFI_BAD_PASSWORD : WIFI_NOT_FOUND, t);
    }
    app.ctl.revision++;
  }
  if (app.scan_wanted) app.scan_wanted = false, app.scanning = true, app.scans = 0, scan_at = t + 1500;
  if (app.scanning && t >= scan_at) {
    static const sb_scan s[] = {{"Living Room", -48, true}, {"Neighbour \"5\" <b>", -71, true}, {"Cafe", -80, false}, {"Gone", -88, true}};
    memcpy(app.scan, s, sizeof s);
    app.scans = 4;
    app.scanning = false;
  }
}

static void outside(const char *word, uint32_t t) {
  if (!strcmp(word, "unplug")) fake_unplug(&card, t);
  if (!strcmp(word, "plug")) fake_plug(&card, t);
  if (!strcmp(word, "knob")) card.volume[0] = card.volume[1] = -15 * 256;
  if (!strcmp(word, "button")) card.output = card.output == 2 ? 4 : 2;
  if (!strcmp(word, "deaf")) card.deaf = true;
  if (!strcmp(word, "wedge")) card.stall = 1 << 30;
  if (!strcmp(word, "heal")) {  // its power was taken away and came back
    card.deaf = false;
    card.stall = 0;
    fake_unplug(&card, t);
    fake_plug(&card, t);
  }
  if (!strcmp(word, "crashed")) app.safe = true;
}

static void send_all(int s, const void *d, size_t n) {
  for (const char *p = d; n;) {
    ssize_t k = send(s, p, n, MSG_NOSIGNAL);
    if (k <= 0) return;
    p += k;
    n -= (size_t)k;
  }
}

static void respond(int s, const char *page) {
  char head[300];
  static char file[300000];
  const char *body = answer.body;
  size_t len = answer.len;
  if (answer.kind == BODY_PAGE) {
    FILE *f = fopen(page, "rb");
    len = f ? fread(file, 1, sizeof file, f) : 0;
    if (f) fclose(f);
    body = file;
    answer.type = "text/html; charset=utf-8";
  } else if (answer.kind == BODY_REPORT) {
    uint32_t at = 0;
    size_t k;
    len = 0;
    while ((k = rec_text(&rec, &at, file + len, 2400))) len += k;
    body = file;
  }
  int n = snprintf(head, sizeof head, "HTTP/1.1 %d X\r\nConnection: close\r\nContent-Type: %s\r\nContent-Length: %zu\r\n%s%s\r\n\r\n", answer.status, answer.type, len,
                   answer.location ? "Location: " : "X-Sim: 1", answer.location ? answer.location : "");
  send_all(s, head, (size_t)n);
  send_all(s, body, len);
}

static void serve(int s, const char *page) {
  static char b[9000];
  size_t have = 0, used = 0;
  http_request r;
  http_parsed p = HTTP_MORE;
  while (p == HTTP_MORE && have < 2048) {
    ssize_t k = recv(s, b + have, 2048 - have, 0);
    if (k <= 0) return;
    have += (size_t)k;
    p = http_parse(b, have, &r, &used);
  }
  if (p != HTTP_OK) return;
  if (!strncmp(r.path, "/sim/", 5)) {
    outside(r.path + 5, now());
    answer = (sb_response){.status = 200, .type = "text/plain"};
  } else {
    app_request(&app, &r, false, &answer, now());
    if (app_is_upload(&r) && answer.status == 200) {
      uint32_t left = r.body, k = (uint32_t)(have - used);
      app_body(&app, (uint8_t *)b + used, k);
      for (left -= k; left; left -= k) {
        ssize_t g = recv(s, b, sizeof b, 0);
        if (g <= 0) return;
        k = (uint32_t)g;
        app_body(&app, (uint8_t *)b, k);
      }
      app_upload_done(&app, &answer, now());
    }
  }
  respond(s, page);
}

int main(int argc, char **argv) {
  int number = argc > 1 ? atoi(argv[1]) : 8080, one = 1, l = socket(AF_INET, SOCK_STREAM, 0);
  const char *page = argc > 2 ? argv[2] : "web/index.html";
  setsockopt(l, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
  struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons((uint16_t)number), .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
  if (bind(l, (struct sockaddr *)&a, sizeof a) || listen(l, 16)) return perror("port"), 1;
  memset(flash, 0xff, sizeof flash);
  rec_init(&rec, false);
  start();
  printf("http://localhost:%d\n", number);
  fflush(stdout);
  struct pollfd f[30] = {{l, POLLIN, 0}};
  int open = 1;
  for (uint32_t last = now();;) {
    // Browsers open connections in advance and say nothing on them: those must not hold up the others.
    poll(f, (nfds_t)open, 1);
    for (int i = open - 1; i > 0; i--) {
      if (!f[i].revents) continue;
      struct timeval t = {2, 0};
      setsockopt(f[i].fd, SOL_SOCKET, SO_RCVTIMEO, &t, sizeof t);
      serve(f[i].fd, page);
      shutdown(f[i].fd, SHUT_WR);
      char rest[4096];  // of a refused upload, or the browser sees a broken connection instead of the reason
      while (recv(f[i].fd, rest, sizeof rest, 0) > 0) {}
      close(f[i].fd);
      f[i] = f[--open];
    }
    if (f[0].revents && open < 30) f[open++] = (struct pollfd){accept(l, NULL, NULL), POLLIN, 0};
    for (uint32_t t = now(); last != t; last++) fake_tick(&card, last), app_tick(&app, last);
    radio(last);
    if (app.restart && (int32_t)(last - app.restart_at) >= 0) {
      img_boot(&images);
      start();
      last = now();
    }
  }
}
