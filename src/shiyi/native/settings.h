#pragma once

#include <gio/gio.h>
#include <json-c/json.h>

/* 让 JSON 根对象随 GLib 自动指针一起释放。 */
G_DEFINE_AUTOPTR_CLEANUP_FUNC(json_object, json_object_put)

/* 数组顺序对应设置中的添加菜单，配置中只持久化稳定的协议名。 */
typedef enum { BAIDU, YOUDAO, ALIYUN, VOLCENGINE, CHAT, PROVIDER_COUNT } Provider;
extern const char *const provider_ids[PROVIDER_COUNT];
extern const char *const provider_names[PROVIDER_COUNT];
Provider service_provider(json_object *service);
json_object *active_service(json_object *settings);
gboolean service_validate(json_object *service, gboolean *is_private_http, GError **error);

extern const char *const hotkey_names[4];

gboolean is_wayland_session(void);
gboolean is_ukui_desktop(void);
gboolean is_kare_install(const char *path);
const char *json_text(json_object *object, const char *key);
void set_text(json_object *object, const char *key, const char *text);
char *program_path(const char *name);
json_object *settings_load(GError **error);
gboolean settings_save(json_object *settings, GError **error);
gboolean autostart_enabled(void);
gboolean autostart_set(gboolean enabled, GError **error);
void log_event(const char *operation, const char *detail);
