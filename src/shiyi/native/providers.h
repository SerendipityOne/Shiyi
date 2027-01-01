#pragma once
#include "settings.h"
#include <libsoup/soup.h>

SoupMessage *provider_request(json_object *service, const char *key, int direction, const char *text);
char *provider_translation(Provider provider, GBytes *body, guint status, const char **failure);
