#pragma once
#include "settings.h"

typedef void (*TranslationCallback)(const char *text);

void translate(json_object *service, const char *key, int direction, const char *text,
               TranslationCallback append, TranslationCallback finish);
void test_connection(json_object *service, const char *key, TranslationCallback finish);
void cancel_connection_test(void);
void discard_translation(void);
void stop_translation(void);
gboolean translating(void);
