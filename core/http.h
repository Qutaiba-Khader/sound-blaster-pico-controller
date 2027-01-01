// Just enough HTTP/1.1: one request per connection, parsed in place.
#pragma once
#include "port.h"

typedef struct {
  bool post, head;
  char *path;   // decoded, without the query
  char *query;  // raw; take it apart with http_arg
  const char *host;
  bool ours;      // carries X-SB: 1, which a foreign web page cannot add without asking first
  bool prefetch;  // the browser is only guessing that somebody will press the link
  uint32_t body;  // Content-Length
} http_request;

typedef enum { HTTP_MORE, HTTP_OK, HTTP_BAD } http_parsed;
// `buf` holds `len` bytes received so far and is changed. *used = where the body starts.
http_parsed http_parse(char *buf, size_t len, http_request *r, size_t *used);
// The next name=value pair of the query, decoded in place. False at the end.
bool http_arg(char **query, char **name, char **value);
bool http_is_own_host(const char *host);  // an address, a bare name or *.local: not somebody else's domain
