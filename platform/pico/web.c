#include "web.h"

#include <stdio.h>
#include <string.h>

#include "lwip/tcp.h"
#include "page.h"  // made from web/index.html by tools/page.py: page_gz, page_tag
#include "pico/time.h"

enum { HEAD_MAX = 2048, CONNECTIONS = 10, IDLE_POLLS = 20 };  // a poll comes every half second

typedef struct {
  struct tcp_pcb *pcb;
  char head[HEAD_MAX];
  size_t have;
  bool answered, upload;
  bool drain;  // an upload was refused: swallow the rest, or the browser sees a broken connection instead of the reason
  uint32_t body;  // still to come
  // what is being sent after the header
  const uint8_t *page;
  size_t left;
  bool report;
  uint32_t report_at;
  uint8_t idle;
} connection;

static sb_app *app;
static connection pool[CONNECTIONS];
static sb_response answer;  // used for one answer at a time: its text is copied into lwIP at once

static uint32_t ms(void) { return to_ms_since_boot(get_absolute_time()); }

static err_t finish(connection *c) {
  struct tcp_pcb *pcb = c->pcb;
  c->pcb = NULL;
  tcp_arg(pcb, NULL);
  tcp_recv(pcb, NULL);
  tcp_sent(pcb, NULL);
  tcp_err(pcb, NULL);
  tcp_poll(pcb, NULL, 0);
  if (tcp_close(pcb) == ERR_OK) return ERR_OK;
  tcp_abort(pcb);
  return ERR_ABRT;
}

static err_t more(connection *c) {
  while (c->left) {
    size_t n = tcp_sndbuf(c->pcb);
    if (n > c->left) n = c->left;
    if (n > 2 * TCP_MSS) n = 2 * TCP_MSS;
    if (!n || tcp_write(c->pcb, c->page, (u16_t)n, 0) != ERR_OK) break;
    c->page += n;
    c->left -= n;
  }
  while (c->report && tcp_sndbuf(c->pcb) >= 2400) {
    static char text[2400];
    uint32_t at = c->report_at;
    size_t n = rec_text(app->rec, &c->report_at, text, sizeof text);
    if (!n) {
      c->report = false;
    } else if (tcp_write(c->pcb, text, (u16_t)n, TCP_WRITE_FLAG_COPY) != ERR_OK) {
      c->report_at = at;
      break;
    }
  }
  tcp_output(c->pcb);
  if (c->left || c->report) return ERR_OK;
  if (!c->drain) return finish(c);
  if (c->body != UINT32_MAX) tcp_shutdown(c->pcb, 0, 1);
  c->body = UINT32_MAX;  // said goodbye once
  return ERR_OK;
}

static err_t respond(connection *c, const http_request *r) {
  static const struct { int status; const char *text; } words[] = {
      {200, "OK"}, {302, "Found"}, {400, "Bad Request"}, {403, "Forbidden"}, {404, "Not Found"}, {409, "Conflict"}, {503, "Service Unavailable"}};
  const char *word = "OK";
  for (size_t i = 0; i < sizeof words / sizeof *words; i++)
    if (words[i].status == answer.status) word = words[i].text;
  char head[400];
  int n = snprintf(head, sizeof head, "HTTP/1.1 %d %s\r\nConnection: close\r\nX-Content-Type-Options: nosniff\r\nX-Frame-Options: DENY\r\n", answer.status, word);
  if (answer.location) n += snprintf(head + n, sizeof head - (size_t)n, "Location: %s\r\n", answer.location);
  if (answer.kind == BODY_PAGE)
    n += snprintf(head + n, sizeof head - (size_t)n, "Content-Type: text/html; charset=utf-8\r\nContent-Encoding: gzip\r\nCache-Control: no-cache\r\nContent-Length: %u\r\n\r\n", (unsigned)sizeof page_gz);
  else if (answer.kind == BODY_REPORT)
    n += snprintf(head + n, sizeof head - (size_t)n, "Content-Type: text/plain\r\nCache-Control: no-store\r\nContent-Disposition: attachment; filename=\"sound-blaster-report.txt\"\r\n\r\n");
  else
    n += snprintf(head + n, sizeof head - (size_t)n, "Content-Type: %s\r\nCache-Control: no-store\r\nContent-Length: %u\r\n\r\n", answer.type, (unsigned)answer.len);
  c->answered = true;
  if (tcp_write(c->pcb, head, (u16_t)n, TCP_WRITE_FLAG_COPY) != ERR_OK) return finish(c);
  if (r && r->head) return more(c);
  if (answer.kind == BODY_PAGE) c->page = page_gz, c->left = sizeof page_gz;
  else if (answer.kind == BODY_REPORT) c->report = true, c->report_at = 0;
  else if (answer.len && tcp_write(c->pcb, answer.body, (u16_t)answer.len, TCP_WRITE_FLAG_COPY) != ERR_OK) return finish(c);
  return more(c);
}

static err_t take_body(connection *c, const uint8_t *d, size_t len) {
  if (len > c->body) len = c->body;
  c->body -= (uint32_t)len;
  app_body(app, d, len);
  if (c->body) return ERR_OK;
  c->upload = false;
  app_upload_done(app, &answer, ms());
  return respond(c, NULL);
}

static err_t take(connection *c, const uint8_t *d, size_t len) {
  if (c->answered) return ERR_OK;  // the rest of a request that is already answered
  if (c->upload) return take_body(c, d, len);
  size_t n = len < HEAD_MAX - c->have ? len : HEAD_MAX - c->have;
  memcpy(c->head + c->have, d, n);
  c->have += n;
  http_request r;
  size_t used;
  http_parsed p = http_parse(c->head, c->have, &r, &used);
  if (p == HTTP_MORE && c->have < HEAD_MAX) return ERR_OK;
  if (p != HTTP_OK) {
    answer = (sb_response){.status = 400, .type = "text/plain"};
    return respond(c, NULL);
  }
  static const uint8_t own[4] = {HOTSPOT_IP};
  bool hotspot = !memcmp(&ip_2_ip4(&c->pcb->local_ip)->addr, own, 4);
  bool upload = app_is_upload(&r) && !app->upload.active;
  if (app_is_upload(&r) && !upload) {
    answer = (sb_response){.status = 409, .type = "text/plain"};
    c->drain = true;
    return respond(c, &r);
  }
  app_request(app, &r, hotspot, &answer, ms());
  if (upload && answer.status != 200) c->drain = true;
  if (!upload || answer.status != 200) return respond(c, &r);
  c->upload = true;
  c->body = r.body;
  // What came together with the header: first from the header buffer, then what did not fit into it.
  size_t rest = c->have - used;
  err_t e = rest ? take_body(c, (const uint8_t *)c->head + used, rest) : ERR_OK;
  if (e != ERR_OK || !c->pcb || n == len) return e;
  return take(c, d + n, len - n);
}

static void lost(connection *c) {
  if (c->upload) app->upload.active = false;
  c->upload = false;
}

static err_t on_data(void *arg, struct tcp_pcb *pcb, struct pbuf *p, err_t err) {
  connection *c = arg;
  if (!p) {
    lost(c);
    return finish(c);
  }
  err_t e = err;
  c->idle = 0;
  tcp_recved(pcb, p->tot_len);
  for (struct pbuf *q = p; q && e == ERR_OK && c->pcb == pcb; q = q->next) e = take(c, q->payload, q->len);
  pbuf_free(p);
  return e;
}

static err_t on_sent(void *arg, struct tcp_pcb *pcb, u16_t len) {
  (void)pcb;
  (void)len;
  connection *c = arg;
  c->idle = 0;
  return c->answered ? more(c) : ERR_OK;
}

static err_t on_poll(void *arg, struct tcp_pcb *pcb) {
  connection *c = arg;
  if (++c->idle < IDLE_POLLS) return c->answered ? more(c) : ERR_OK;
  lost(c);
  c->pcb = NULL;
  tcp_abort(pcb);
  return ERR_ABRT;
}

static void on_error(void *arg, err_t err) {  // the connection is gone already
  (void)err;
  connection *c = arg;
  if (!c) return;
  lost(c);
  c->pcb = NULL;
}

static err_t on_connect(void *arg, struct tcp_pcb *pcb, err_t err) {
  (void)arg;
  if (err != ERR_OK || !pcb) return ERR_VAL;
  // Browsers open connections in advance and say nothing on them: when all places are taken, the quietest one goes.
  int place = -1;
  for (int i = 0; i < CONNECTIONS; i++) {
    if (!pool[i].pcb) {
      place = i;
      break;
    }
    if (!pool[i].have && (place < 0 || pool[i].idle > pool[place].idle)) place = i;
  }
  if (place >= 0) {
    connection *c = &pool[place];
    if (c->pcb) {
      struct tcp_pcb *old = c->pcb;
      tcp_arg(old, NULL);
      tcp_abort(old);
    }
    memset(c, 0, sizeof *c);
    c->pcb = pcb;
    tcp_arg(pcb, c);
    tcp_recv(pcb, on_data);
    tcp_sent(pcb, on_sent);
    tcp_err(pcb, on_error);
    tcp_poll(pcb, on_poll, 1);
    tcp_nagle_disable(pcb);
    return ERR_OK;
  }
  tcp_abort(pcb);
  return ERR_ABRT;
}

bool web_start(sb_app *a) {
  app = a;
  struct tcp_pcb *pcb = tcp_new_ip_type(IPADDR_TYPE_ANY);
  if (!pcb || tcp_bind(pcb, IP_ANY_TYPE, 80) != ERR_OK) return false;
  pcb = tcp_listen_with_backlog(pcb, CONNECTIONS);
  if (!pcb) return false;
  tcp_accept(pcb, on_connect);
  return true;
}
