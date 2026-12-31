#include "settings.h"
#include <glib/gstdio.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>

const char *const hotkey_names[] = { "InputHotkey", "SelectionHotkey", "OcrHotkey", "OcrCopyHotkey" };
static const char marker[] = "# Managed by Shiyi";

/* Wayland 会话也可能设置 DISPLAY，不能因此在 XWayland 上抢占快捷键。 */
gboolean is_wayland_session(void)
{
    return g_strcmp0(g_getenv("XDG_SESSION_TYPE"), "wayland") == 0;
}

/* 从实际程序目录定位同一运行包，兼容应用菜单和任意工作目录。 */
char *program_path(const char *name)
{
    g_autofree char *path = g_file_read_link("/proc/self/exe", NULL);
    if (!path) g_error("无法定位应用程序目录");
    g_autofree char *dir = g_path_get_dirname(path);
    return g_build_filename(dir, name, NULL);
}

/* 服务端的非字符串字段不能当作可展示的文本。 */
const char *json_text(json_object *object, const char *key)
{
    json_object *value = json_object_object_get(object, key);
    return json_object_is_type(value, json_type_string) ? json_object_get_string(value) : NULL;
}

/* 控件内容的生命周期短于配置和请求，交给 JSON 对象持有副本。 */
void set_text(json_object *object, const char *key, const char *text)
{
    json_object_object_add(object, key, json_object_new_string(text));
}

/* 引导和请求使用同一项已保存的服务选择，不根据密钥猜测。 */
gboolean uses_microsoft(json_object *settings)
{
    return g_str_equal(json_text(settings, "Provider"), PROVIDER_MICROSOFT);
}

/* 明文 HTTP 只允许回环地址，保持原有本地服务兼容性。 */
static gboolean endpoint_valid(const char *endpoint)
{
    g_autoptr(GUri) uri = g_uri_parse(endpoint, G_URI_FLAGS_NONE, NULL);
    if (!uri || g_uri_get_userinfo(uri) || g_uri_get_fragment(uri)) return FALSE;
    const char *host = g_uri_get_host(uri);
    if (!host || !*host) return FALSE;
    if (g_str_equal(g_uri_get_scheme(uri), "https")) return TRUE;
    if (!g_str_equal(g_uri_get_scheme(uri), "http")) return FALSE;
    g_autoptr(GInetAddress) address = g_inet_address_new_from_string(host);
    return !g_ascii_strcasecmp(host, "localhost") || (address && g_inet_address_get_is_loopback(address));
}

/* 文件和设置对话框共用同一个入口，方向值与旧版枚举顺序一致。 */
gboolean settings_validate(json_object *settings, GError **error)
{
    const char *provider = json_text(settings, "Provider");
    const char *endpoint = json_text(settings, "Endpoint");
    const char *model = json_text(settings, "Model");
    json_object *direction = json_object_object_get(settings, "Direction");
    const char *message = NULL;
    if (!provider || (!g_str_equal(provider, PROVIDER_CHAT) && !g_str_equal(provider, PROVIDER_MICROSOFT)))
        message = "翻译服务无效。";
    else if (!json_object_is_type(json_object_object_get(settings, "MicrosoftGuideDismissed"), json_type_boolean))
        message = "微软翻译引导选项的配置格式无效。";
    else if (json_object_object_get_ex(settings, "WaylandScreenshotNoticeSeen", NULL) &&
             !json_object_is_type(json_object_object_get(settings, "WaylandScreenshotNoticeSeen"), json_type_boolean))
        message = "Wayland 截图提示的配置格式无效。";
    else if (!endpoint || !endpoint_valid(endpoint))
        message = "请填写完整的 HTTPS 接口地址，本地回环服务也可使用 HTTP。";
    else if (!model || !*model || strspn(model, " \t\r\n") == strlen(model))
        message = "请填写模型名称。";
    else if (!json_object_is_type(direction, json_type_int) ||
             json_object_get_int(direction) < 0 || json_object_get_int(direction) > 2)
        message = "翻译方向无效。";
    else if (!json_text(settings, "ApiKey") ||
             !json_object_is_type(json_object_object_get(settings, "IsPinned"), json_type_boolean))
        message = "密钥或置顶选项的配置格式无效。";
    for (size_t i = 0; i < G_N_ELEMENTS(hotkey_names); i++)
        if (!json_text(settings, hotkey_names[i])) message = "快捷键的配置格式无效。";
    if (!message) return TRUE;
    g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, message);
    return FALSE;
}

/* 只在字段缺失时填入默认值，损坏的文件不可被默认配置覆盖。 */
json_object *settings_load(GError **error)
{
    g_autofree char *path = g_build_filename(g_get_user_config_dir(), "shiyi", "settings.json", NULL);
    g_autoptr(json_object) settings = NULL;
    if (g_file_test(path, G_FILE_TEST_EXISTS)) {
        g_autofree char *contents = NULL;
        if (!g_file_get_contents(path, &contents, NULL, error)) return NULL;
        struct json_tokener *parser = json_tokener_new();
        json_tokener_set_flags(parser, JSON_TOKENER_STRICT | JSON_TOKENER_VALIDATE_UTF8);
        settings = json_tokener_parse_ex(parser, contents, -1);
        json_tokener_free(parser);
        if (!json_object_is_type(settings, json_type_object)) {
            g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "配置文件格式无效，原文件已保留。");
            return NULL;
        }
    } else {
        /* 只有全新安装默认使用微软，旧配置即使缺少密钥也不改变文字的发送目的地。 */
        settings = json_object_new_object();
        set_text(settings, "Provider", PROVIDER_MICROSOFT);
    }

    const char *names[] = { "Provider", "Endpoint", "Model", "ApiKey",
                            hotkey_names[0], hotkey_names[1], hotkey_names[2], hotkey_names[3] };
    const char *defaults[] = { PROVIDER_CHAT, "https://api.deepseek.com/chat/completions", "deepseek-v4-flash", "",
                               "Ctrl+Alt+Space", "Ctrl+Alt+G", "Ctrl+Alt+O", "Ctrl+Alt+E" };
    for (size_t i = 0; i < G_N_ELEMENTS(names); i++)
        if (!json_object_object_get_ex(settings, names[i], NULL)) set_text(settings, names[i], defaults[i]);
    if (!json_object_object_get_ex(settings, "Direction", NULL))
        json_object_object_add(settings, "Direction", json_object_new_int(0));
    if (!json_object_object_get_ex(settings, "IsPinned", NULL))
        json_object_object_add(settings, "IsPinned", json_object_new_boolean(FALSE));
    if (!json_object_object_get_ex(settings, "MicrosoftGuideDismissed", NULL))
        json_object_object_add(settings, "MicrosoftGuideDismissed", json_object_new_boolean(FALSE));
    if (!settings_validate(settings, error)) return NULL;
    return g_steal_pointer(&settings);
}

/* 旧配置可能来自手动迁移，写入密钥和日志之前收紧目录权限。 */
static char *private_directory(GError **error)
{
    char *dir = g_build_filename(g_get_user_config_dir(), "shiyi", NULL);
    if (g_mkdir_with_parents(dir, 0700) == 0 && g_chmod(dir, 0700) == 0) return dir;
    g_set_error(error, G_FILE_ERROR, g_file_error_from_errno(errno), "无法准备配置目录：%s", g_strerror(errno));
    g_free(dir);
    return NULL;
}

/* 同目录原子替换，写入失败时保留原配置。 */
gboolean settings_save(json_object *settings, GError **error)
{
    g_autofree char *dir = private_directory(error);
    if (!dir) return FALSE;
    g_autofree char *file = g_build_filename(dir, "settings.json", NULL);
    const char *json = json_object_to_json_string_ext(settings, JSON_C_TO_STRING_PRETTY | JSON_C_TO_STRING_NOSLASHESCAPE);
    return g_file_set_contents_full(file, json, -1, G_FILE_SET_CONTENTS_CONSISTENT, 0600, error);
}

/* 日志仅记录阶段、耗时和错误类别，不接收原文、凭据或服务响应。 */
void log_event(const char *operation, const char *detail)
{
    g_autoptr(GError) error = NULL;
    g_autofree char *dir = private_directory(&error);
    if (!dir) {
        g_warning("%s", error->message);
        return;
    }
    g_autofree char *file = g_build_filename(dir, "application.log", NULL);
    GStatBuf st;
    if (g_stat(file, &st) == 0 && st.st_size > 1024 * 1024) {
        g_autofree char *previous = g_strconcat(file, ".previous", NULL);
        if (g_rename(file, previous)) g_warning("日志滚动失败：%s", g_strerror(errno));
    }
    g_autoptr(GDateTime) now = g_date_time_new_now_local();
    g_autofree char *stamp = g_date_time_format_iso8601(now);
    FILE *stream = g_fopen(file, "a");
    if (!stream) {
        g_warning("无法打开应用日志：%s", g_strerror(errno));
        return;
    }
    fprintf(stream, "%s %s %s\n", stamp, operation, detail);
    if (fclose(stream)) g_warning("无法写入应用日志：%s", g_strerror(errno));
}

/* 托盘和设置窗口始终读取同一个登录启动项。 */
gboolean autostart_enabled(void)
{
    g_autofree char *file = g_build_filename(g_get_user_config_dir(), "autostart", "shiyi.desktop", NULL);
    g_autoptr(GKeyFile) item = g_key_file_new();
    return g_key_file_load_from_file(item, file, G_KEY_FILE_NONE, NULL) &&
           g_key_file_get_boolean(item, "Desktop Entry", "X-GNOME-Autostart-enabled", NULL);
}

/* Exec 先由 desktop 文件解码，再按引号解析，百分号需成对转义。 */
gboolean autostart_set(gboolean enabled, GError **error)
{
    if (enabled == autostart_enabled()) return TRUE;
    g_autofree char *dir = g_build_filename(g_get_user_config_dir(), "autostart", NULL);
    g_autofree char *file = g_build_filename(dir, "shiyi.desktop", NULL);
    if (g_file_test(file, G_FILE_TEST_EXISTS)) {
        g_autofree char *original = NULL;
        if (!g_file_get_contents(file, &original, NULL, error)) return FALSE;
        if (!g_str_has_prefix(original, marker)) {
            g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_EXISTS, "同名启动项由其他程序创建，已保留。");
            return FALSE;
        }
    }
    if (g_mkdir_with_parents(dir, 0700) != 0) {
        g_set_error(error, G_FILE_ERROR, g_file_error_from_errno(errno), "无法创建自启目录：%s", g_strerror(errno));
        return FALSE;
    }
    g_autofree char *path = program_path("shiyi");
    g_autoptr(GString) command = g_string_new("\"");
    for (const char *p = path; *p; p++) {
        if (strchr("\\\"$\x60", *p)) g_string_append_c(command, '\\');
        if (*p == '%') g_string_append_c(command, '%');
        g_string_append_c(command, *p);
    }
    g_string_append(command, "\" --background");
    g_autoptr(GKeyFile) item = g_key_file_new();
    const char *group = "Desktop Entry";
    g_key_file_set_comment(item, NULL, NULL, marker + 1, NULL);
    g_key_file_set_string(item, group, "Type", "Application");
    g_key_file_set_string(item, group, "Name", "拾译");
    g_key_file_set_boolean(item, group, "Terminal", FALSE);
    /* 用户卸载软件后，桌面应跳过保留在个人目录的自启项。 */
    g_key_file_set_string(item, group, "TryExec", path);
    g_key_file_set_string(item, group, "Exec", command->str);
    g_key_file_set_boolean(item, group, "X-GNOME-Autostart-enabled", enabled);
    return g_key_file_save_to_file(item, file, error);
}
