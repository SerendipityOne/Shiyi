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

/* 桌面标识可以有多个。截图和快捷键引导必须对同一组 UKUI 会话生效。 */
gboolean is_ukui_desktop(void)
{
    const char *desktop = g_getenv("XDG_CURRENT_DESKTOP");
    g_auto(GStrv) names = g_strsplit(desktop ? desktop : "", ":", -1);
    return g_strv_contains((const char *const *)names, "UKUI");
}

/* KARE 容器内外的可执行路径不同，便携包不能误用已安装版本的入口。 */
gboolean is_kare_install(const char *path)
{
    return g_str_equal(path, "/usr/lib/shiyi/shiyi") && g_strcmp0(g_getenv("KARE_APP"), "True") == 0;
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

const char *const provider_ids[] = { "Baidu", "Youdao", "Aliyun", "Volcengine", "ChatCompletions" };
const char *const provider_names[] = { "百度翻译", "有道翻译", "阿里云翻译", "火山引擎", "自定义 API" };

/* 旧版 ChatCompletions 沿用原协议名，未知协议在加载时拒绝。 */
Provider service_provider(json_object *service)
{
    const char *id = json_text(service, "Provider");
    for (int i = 0; i < PROVIDER_COUNT; ++i)
        if (g_strcmp0(id, provider_ids[i]) == 0) return i;
    return PROVIDER_COUNT;
}

/* 空标识表示仅 OCR，找不到服务时不得自动选择另一家。 */
json_object *active_service(json_object *settings)
{
    const char *id = json_text(settings, "ActiveService");
    json_object *services = json_object_object_get(settings, "Services");
    if (!id || !*id) return NULL;
    for (size_t i = 0; i < json_object_array_length(services); i++) {
        json_object *service = json_object_array_get_idx(services, i);
        if (g_strcmp0(json_text(service, "Id"), id) == 0) return service;
    }
    return NULL;
}

/* 内网 HTTP 仅接受 RFC 1918 或 IPv6 ULA 字面地址，域名仍需 HTTPS。 */
static gboolean endpoint_valid(const char *endpoint, gboolean *is_private_http)
{
    g_autoptr(GUri) uri = g_uri_parse(endpoint, G_URI_FLAGS_NONE, NULL);
    if (!uri || g_uri_get_userinfo(uri) || g_uri_get_fragment(uri)) return FALSE;
    const char *host = g_uri_get_host(uri);
    if (!host || !*host) return FALSE;
    if (g_str_equal(g_uri_get_scheme(uri), "https")) return TRUE;
    if (!g_str_equal(g_uri_get_scheme(uri), "http")) return FALSE;
    if (!g_ascii_strcasecmp(host, "localhost")) return TRUE;
    g_autoptr(GInetAddress) address = g_inet_address_new_from_string(host);
    if (!address) return FALSE;
    if (g_inet_address_get_is_loopback(address)) return TRUE;
    if (g_inet_address_get_family(address) == G_SOCKET_FAMILY_IPV4)
        *is_private_http = g_inet_address_get_is_site_local(address);
    else
        *is_private_http = (g_inet_address_to_bytes(address)[0] & 0xfe) == 0xfc;
    return *is_private_http;
}

/* 表单和配置读取共用地址判定，内网明文连接需由调用方核对用户确认。 */
gboolean service_validate(json_object *service, gboolean *is_private_http, GError **error)
{
    *is_private_http = FALSE;
    const char *name = json_text(service, "Name");
    const char *endpoint = json_text(service, "Endpoint");
    const char *model = json_text(service, "Model");
    const char *app = json_text(service, "AppId");
    Provider provider = service_provider(service);
    const char *message = NULL;
    if (provider == PROVIDER_COUNT)
        message = "翻译服务类型无效。";
    else if (!name || !name[strspn(name, " \t\r\n")] || g_str_equal(name, "仅 OCR"))
        message = "请填写服务名称，不能使用「仅 OCR」。";
    else if (provider == CHAT && (!endpoint || !endpoint_valid(endpoint, is_private_http)))
        message = "请填写完整的 HTTPS 地址。HTTP 仅支持本机或私有内网 IP。";
    else if (provider == CHAT && (!model || !model[strspn(model, " \t\r\n")]))
        message = "请填写模型名称。";
    else if (provider != CHAT && (!app || !*app || strpbrk(app, " \t\r\n")))
        message = "请填写应用 ID 或访问密钥 ID。";
    if (!message) return TRUE;
    g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, message);
    return FALSE;
}

/* 密钥环和临时密钥只能保存引用，不能把凭据随界面偏好写回文件。 */
static gboolean valid_storage(json_object *service)
{
    const char *storage = json_text(service, "Storage");
    if (!storage) return FALSE;
    if (g_str_equal(storage, "local") || g_str_equal(storage, "legacy")) {
        const char *key = json_text(service, "ApiKey");
        return key && *key && !strpbrk(key, "\r\n");
    }
    if (json_object_object_get_ex(service, "ApiKey", NULL)) return FALSE;
    if (g_str_equal(storage, "keyring")) {
        const char *ref = json_text(service, "KeyRef");
        return ref && *ref;
    }
    return g_str_equal(storage, "session") ||
           (g_str_equal(storage, "none") && service_provider(service) == CHAT);
}

/* 拒绝重复标识，避免把一个账号的凭据用于另一项服务。 */
static gboolean settings_validate(json_object *settings, GError **error)
{
    json_object *services = json_object_object_get(settings, "Services");
    json_object *direction = json_object_object_get(settings, "Direction");
    const char *active = json_text(settings, "ActiveService");
    const char *message = NULL;
    if (!active || !json_object_is_type(services, json_type_array))
        message = "翻译服务列表无效。";
    else if (json_object_object_get_ex(settings, "WaylandScreenshotNoticeSeen", NULL) &&
             !json_object_is_type(json_object_object_get(settings, "WaylandScreenshotNoticeSeen"), json_type_boolean))
        message = "Wayland 截图提示的配置格式无效。";
    else if (!json_object_is_type(direction, json_type_int) ||
             json_object_get_int(direction) < 0 || json_object_get_int(direction) > 2)
        message = "翻译方向无效。";
    else if (!json_object_is_type(json_object_object_get(settings, "IsPinned"), json_type_boolean))
        message = "置顶选项的配置格式无效。";
    for (size_t i = 0; i < G_N_ELEMENTS(hotkey_names); i++)
        if (!json_text(settings, hotkey_names[i])) message = "快捷键的配置格式无效。";
    g_autoptr(GHashTable) ids = g_hash_table_new(g_str_hash, g_str_equal);
    for (size_t i = 0; !message && i < json_object_array_length(services); i++) {
        json_object *service = json_object_array_get_idx(services, i);
        gboolean is_private_http;
        if (!service_validate(service, &is_private_http, error)) return FALSE;
        if (is_private_http && g_strcmp0(json_text(service, "ConfirmedHttpEndpoint"), json_text(service, "Endpoint")))
            message = "内网 HTTP 地址与确认记录不符，请核对服务配置。";
        const char *id = json_text(service, "Id");
        if (!id || !*id || !g_hash_table_add(ids, (gpointer)id) || !valid_storage(service))
            message = "翻译服务标识或密钥配置无效。";
    }
    if (!message && *active && !active_service(settings)) message = "已选服务不存在。";
    if (!message) return TRUE;
    g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, message);
    return FALSE;
}

/* 旧版只存一组模型。微软用户保留曾配置过的模型，但不自动联网。 */
static gboolean import_legacy(json_object *settings, GError **error)
{
    const char *provider = json_text(settings, "Provider");
    const char *endpoint = json_text(settings, "Endpoint");
    const char *model = json_text(settings, "Model");
    const char *key = json_text(settings, "ApiKey");
    gboolean was_chat = provider ? g_str_equal(provider, provider_ids[CHAT])
                                 : (key || endpoint || model);
    const char *old_fields[] = { "Provider", "Endpoint", "Model", "ApiKey" };
    for (size_t i = 0; i < G_N_ELEMENTS(old_fields); i++) {
        const char *field = old_fields[i];
        if (json_object_object_get_ex(settings, field, NULL) && !json_text(settings, field)) {
            g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "旧服务字段格式无效。");
            return FALSE;
        }
    }
    if (provider && !was_chat && !g_str_equal(provider, "Microsoft")) {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "未知的旧翻译服务。");
        return FALSE;
    }

    json_object *services = json_object_new_array();
    json_object_object_add(settings, "Services", services);
    set_text(settings, "ActiveService", "");
    const char *default_url = "https://api.deepseek.com/chat/completions";
    if (was_chat || (key && *key) || (endpoint && !g_str_equal(endpoint, default_url)) ||
        (model && !g_str_equal(model, "deepseek-v4-flash"))) {
        json_object *service = json_object_new_object();
        json_object_array_add(services, service);
        g_autofree char *id = g_uuid_string_random();
        set_text(service, "Id", id);
        set_text(service, "Provider", provider_ids[CHAT]);
        set_text(service, "Name", endpoint && !g_str_equal(endpoint, default_url) ? "自定义" : "DeepSeek");
        set_text(service, "Endpoint", endpoint ? endpoint : default_url);
        set_text(service, "Model", model ? model : "deepseek-v4-flash");
        set_text(service, "Storage", key && *key ? "legacy" : "session");
        if (key && *key) set_text(service, "ApiKey", key);
        if (was_chat) set_text(settings, "ActiveService", id);
    }
    for (size_t i = 0; i < G_N_ELEMENTS(old_fields); ++i) json_object_object_del(settings, old_fields[i]);
    json_object_object_del(settings, "MicrosoftGuideDismissed");
    return TRUE;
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
    } else settings = json_object_new_object();

    if (!json_object_object_get_ex(settings, "Services", NULL) && !import_legacy(settings, error))
        return NULL;
    const char *defaults[] = { "Ctrl+Alt+Space", "Ctrl+Alt+G", "Ctrl+Alt+O", "Ctrl+Alt+E" };
    for (size_t i = 0; i < G_N_ELEMENTS(hotkey_names); i++)
        if (!json_object_object_get_ex(settings, hotkey_names[i], NULL))
            set_text(settings, hotkey_names[i], defaults[i]);
    if (!json_object_object_get_ex(settings, "Direction", NULL))
        json_object_object_add(settings, "Direction", json_object_new_int(0));
    if (!json_object_object_get_ex(settings, "IsPinned", NULL))
        json_object_object_add(settings, "IsPinned", json_object_new_boolean(FALSE));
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
           !g_key_file_get_boolean(item, "Desktop Entry", "Hidden", NULL) &&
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
    /* 银河麒麟的 KARE 只在容器内提供 /usr/lib/shiyi，登录桌面需调用它导出的启动脚本。 */
    if (is_kare_install(path)) {
        g_free(path);
        path = g_strdup("/opt/kare/usr/bin/shiyi");
    }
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
    /* 其他桌面通过标准的 Hidden 字段识别已关闭的启动项。 */
    g_key_file_set_boolean(item, group, "Hidden", !enabled);
    g_key_file_set_boolean(item, group, "X-GNOME-Autostart-enabled", enabled);
    return g_key_file_save_to_file(item, file, error);
}
