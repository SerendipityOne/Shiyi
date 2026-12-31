#pragma once
#include "settings.h"

typedef void (*TranslationCallback)(const char *text);

void translate(json_object *settings, const char *text, TranslationCallback append, TranslationCallback finish);
void stop_translation(void);
gboolean translating(void);
