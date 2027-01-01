#include "http.h"

#include <string.h>

static int hex(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  c |= 32;
  return c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

static void decode(char *s, bool plus) {
  char *to = s;
  for (; *s; s++) {
    int a, b;
    if (*s == '%' && (a = hex(s[1])) >= 0 && (b = hex(s[2])) >= 0) {
      char c = (char)(a << 4 | b);
      if (c) *to++ = c;
      s += 2;
    } else {
      *to++ = plus && *s == '+' ? ' ' : *s;
    }
  }
  *to = 0;
}

static bool same(const char *a, const char *lower) {
  for (; *lower; a++, lower++)
    if ((*a >= 'A' && *a <= 'Z' ? *a + 32 : *a) != *lower) return false;
  return !*a;
}

http_parsed http_parse(char *buf, size_t len, http_request *r, size_t *used) {
  size_t end = 0;
  for (size_t i = 0; i + 3 < len; i++)
    if (!memcmp(buf + i, "\r\n\r\n", 4)) {
      end = i + 4;
      break;
    }
  if (!end) return HTTP_MORE;
  if (memchr(buf, 0, end)) return HTTP_BAD;
  *used = end;
  memset(r, 0, sizeof *r);
  r->host = "";
  buf[end - 2] = 0;  // an empty line closes the headers
  char *line = buf, *next = strstr(line, "\r\n");
  if (!next) return HTTP_BAD;
  *next = 0;
  if (!strncmp(line, "POST ", 5)) r->post = true, line += 5;
  else if (!strncmp(line, "GET ", 4)) line += 4;
  else if (!strncmp(line, "HEAD ", 5)) r->head = true, line += 5;
  else return HTTP_BAD;
  char *stop = strchr(line, ' ');
  if (*line != '/' || !stop || strncmp(stop, " HTTP/1.", 8)) return HTTP_BAD;
  *stop = 0;
  r->path = line;
  r->query = strchr(line, '?');
  if (r->query) *r->query++ = 0;
  else r->query = stop;
  decode(r->path, false);
  for (line = next + 2; *line; line = next + 2) {
    next = strstr(line, "\r\n");
    if (!next) break;
    *next = 0;
    char *value = strchr(line, ':');
    if (!value) return HTTP_BAD;
    *value++ = 0;
    while (*value == ' ' || *value == '\t') value++;
    if (same(line, "host")) r->host = value;
    if (same(line, "x-sb")) r->ours = *value == '1';
    if ((same(line, "purpose") || same(line, "sec-purpose")) && !strncmp(value, "prefetch", 8)) r->prefetch = true;
    if (same(line, "transfer-encoding")) return HTTP_BAD;
    if (same(line, "content-length")) {
      if (*value < '0' || *value > '9') return HTTP_BAD;
      for (; *value >= '0' && *value <= '9'; value++) {
        if (r->body > 100000000) return HTTP_BAD;
        r->body = r->body * 10 + (uint32_t)(*value - '0');
      }
    }
  }
  return HTTP_OK;
}

bool http_arg(char **q, char **name, char **value) {
  while (**q == '&') ++*q;
  if (!**q) return false;
  *name = *q;
  char *end = strchr(*q, '&');
  *q = end ? end + 1 : *q + strlen(*q);
  if (end) *end = 0;
  char *eq = strchr(*name, '=');
  if (eq) *eq = 0;
  *value = eq ? eq + 1 : *name + strlen(*name);
  decode(*name, true);
  decode(*value, true);
  return true;
}

bool http_is_own_host(const char *h) {
  char name[64];
  size_t n = 0;
  if (*h == '[') return true;
  while (h[n] && h[n] != ':' && n < sizeof name - 1) name[n] = h[n], n++;
  name[n] = 0;
  if (!strpbrk(name, ".")) return true;
  if (strspn(name, "0123456789.") == n) return true;
  return n > 6 && same(name + n - 6, ".local");
}
