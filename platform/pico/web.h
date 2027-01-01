// A small web server on lwIP: one request per connection, everything it answers comes from core/app.c.
#pragma once
#include "app.h"

bool web_start(sb_app *app);
