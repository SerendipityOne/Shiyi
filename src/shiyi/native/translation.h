#pragma once
#include "settings.h"

typedef void (*TranslationCallback)(const char *text);

void translate(json_object *settings, const char *text, TranslationCallback append, TranslationCallback finish);
void test_connection(json_object *settings, TranslationCallback finish);
void cancel_connection_test(void);
void stop_translation(void);
gboolean translating(void);
