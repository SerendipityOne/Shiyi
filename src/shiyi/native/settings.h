#pragma once

#include <gio/gio.h>
#include <json-c/json.h>

/* 让 JSON 根对象随 GLib 自动指针一起释放。 */
G_DEFINE_AUTOPTR_CLEANUP_FUNC(json_object, json_object_put)

/* 免密钥接口使用固定地址，与用户的模型配置隔离。 */
#define PROVIDER_MICROSOFT "Microsoft"
/* 旧配置沿用原来的 Chat Completions 协议。 */
#define PROVIDER_CHAT "ChatCompletions"

extern const char *const hotkey_names[4];

gboolean is_wayland_session(void);
const char *json_text(json_object *object, const char *key);
void set_text(json_object *object, const char *key, const char *text);
gboolean uses_microsoft(json_object *settings);
char *program_path(const char *name);
json_object *settings_load(GError **error);
gboolean settings_validate(json_object *settings, GError **error);
gboolean settings_save(json_object *settings, GError **error);
gboolean autostart_enabled(void);
gboolean autostart_set(gboolean enabled, GError **error);
void log_event(const char *operation, const char *detail);
