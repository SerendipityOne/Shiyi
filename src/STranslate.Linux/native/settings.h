#pragma once

#include <gio/gio.h>
#include <json-c/json.h>

/* 让 JSON 根对象随 GLib 自动指针一起释放。 */
G_DEFINE_AUTOPTR_CLEANUP_FUNC(json_object, json_object_put)

extern const char *const hotkey_names[4];

const char *json_text(json_object *object, const char *key);
void set_text(json_object *object, const char *key, const char *text);
char *program_path(const char *name);
json_object *settings_load(GError **error);
gboolean settings_validate(json_object *settings, GError **error);
gboolean settings_save(json_object *settings, GError **error);
gboolean autostart_enabled(void);
gboolean autostart_set(gboolean enabled, GError **error);
void log_event(const char *operation, const char *detail);
