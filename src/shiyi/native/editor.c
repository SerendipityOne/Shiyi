#include "ui.h"
#include "hotkeys.h"
#include "translation.h"
#include "credentials.h"
#include <string.h>

static GtkWidget *entries[G_N_ELEMENTS(hotkey_names)];
static GtkWidget *autostart, *warning, *service_list, *preferences;
static json_object **configuration;

/* 同时只打开一个模态编辑器，表单独立于已经保存的服务。 */
typedef struct {
    Provider provider;
    size_t index;
    gboolean needs_key;
    char *confirmed_endpoint;
    GtkWidget *dialog, *name, *endpoint, *model, *app, *key, *storage, *host, *test, *note;
} ServiceForm;
static ServiceForm form;
static void refresh_services(void);

/* 编辑服务时即时显示请求主机。测试结论只对刚才提交的参数有效。 */
static void reset_test(void)
{
    cancel_connection_test();
    gtk_widget_set_sensitive(form.test, TRUE);
    if (form.provider == CHAT) {
        g_autofree char *address = g_strdup(gtk_entry_get_text(GTK_ENTRY(form.endpoint)));
        g_autoptr(GUri) uri = g_uri_parse(g_strstrip(address), G_URI_FLAGS_NONE, NULL);
        const char *host = uri ? g_uri_get_host(uri) : NULL;
        g_autofree char *label = g_strdup_printf("服务主机  %s", host && *host ? host : "等待填写完整地址");
        gtk_label_set_text(GTK_LABEL(form.host), label);
        gtk_widget_set_tooltip_text(form.host, host);
    }
    const char *storage = gtk_combo_box_get_active_id(GTK_COMBO_BOX(form.storage));
    const char *hint = "测试只发送 Hello，可能消耗额度。可直接保存。";
    if (g_strcmp0(storage, "local") == 0) hint = "密钥将以明文保存在个人配置中。测试只发送 Hello。";
    if (g_strcmp0(storage, "session") == 0) hint = "退出托盘后需重新输入密钥。测试只发送 Hello。";
    gtk_label_set_text(GTK_LABEL(form.note), hint);
}

/* 不在测试时修改实际配置，也不让输入框外的空格进入签名。 */
static void read_field(json_object *service, const char *name, GtkWidget *entry)
{
    g_autofree char *text = g_strdup(gtk_entry_get_text(GTK_ENTRY(entry)));
    set_text(service, name, g_strstrip(text));
}

/* 测试连接也会发送密钥。只显示主机和端口，按完整地址记录本次确认。 */
static gboolean confirm_private_http(const char *endpoint)
{
    if (g_strcmp0(form.confirmed_endpoint, endpoint) == 0) return TRUE;
    g_autoptr(GUri) uri = g_uri_parse(endpoint, G_URI_FLAGS_NONE, NULL);
    const char *host = g_uri_get_host(uri);
    int port = g_uri_get_port(uri);
    g_autofree char *server = g_strdup_printf(strchr(host, ':') ? "[%s]:%d" : "%s:%d",
                                             host, port < 0 ? 80 : port);
    GtkWidget *question = gtk_message_dialog_new(GTK_WINDOW(form.dialog),
        GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT, GTK_MESSAGE_WARNING, GTK_BUTTONS_NONE,
        "允许未加密的内网连接？");
    gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(question),
        "%s\n原文和 API Key 会以明文传输。请确认当前网络和服务可信。", server);
    gtk_dialog_add_buttons(GTK_DIALOG(question), "取消", GTK_RESPONSE_CANCEL,
                           "确认并继续", GTK_RESPONSE_ACCEPT, NULL);
    gtk_dialog_set_default_response(GTK_DIALOG(question), GTK_RESPONSE_CANCEL);
    int choice = gtk_dialog_run(GTK_DIALOG(question));
    gtk_widget_destroy(question);
    if (choice != GTK_RESPONSE_ACCEPT) return FALSE;
    g_free(form.confirmed_endpoint);
    form.confirmed_endpoint = g_strdup(endpoint);
    return TRUE;
}

/* 服务 ID 不随用户重命名而变化，重名会导致切换时无法区分发送目的地。 */
static json_object *read_service(const char *key, GError **error)
{
    json_object *list = json_object_object_get(*configuration, "Services");
    json_object *old = json_object_array_get_idx(list, form.index);
    g_autoptr(json_object) service = json_object_new_object();
    g_autofree char *id = old ? NULL : g_uuid_string_random();
    set_text(service, "Id", old ? json_text(old, "Id") : id);
    set_text(service, "Provider", provider_ids[form.provider]);
    read_field(service, "Name", form.name);
    if (form.provider == CHAT) {
        read_field(service, "Endpoint", form.endpoint);
        read_field(service, "Model", form.model);
    } else read_field(service, "AppId", form.app);
    gboolean is_private_http;
    if (!service_validate(service, &is_private_http, error)) return NULL;
    for (size_t i = 0; i < json_object_array_length(list); ++i) {
        if (i != form.index && g_str_equal(json_text(json_object_array_get_idx(list, i), "Name"), json_text(service, "Name"))) {
            g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_EXISTS, "该名称已被使用，请换一个名称。");
            return NULL;
        }
    }
    if (!*key && form.needs_key) {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "未读取到原密钥，请重新填写。");
        return NULL;
    }
    if ((!*key && form.provider != CHAT) || strpbrk(key, "\r\n")) {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "请填写有效的密钥。");
        return NULL;
    }
    if (is_private_http) {
        if (!confirm_private_http(json_text(service, "Endpoint"))) {
            g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_CANCELLED, "已取消内网 HTTP 连接确认。");
            return NULL;
        }
        set_text(service, "ConfirmedHttpEndpoint", form.confirmed_endpoint);
    }
    set_text(service, "Storage", *key ? gtk_combo_box_get_active_id(GTK_COMBO_BOX(form.storage)) : "none");
    return g_steal_pointer(&service);
}

/* 测试只更新编辑器，不影响主窗口中的译文。 */
static void test_finished(const char *message)
{
    gtk_widget_set_sensitive(form.test, TRUE);
    gtk_label_set_text(GTK_LABEL(form.note), message);
}

/* 使用当前表单快照，允许用户在保存前验证服务。 */
static void check_connection(void)
{
    g_autofree char *key = g_strdup(gtk_entry_get_text(GTK_ENTRY(form.key)));
    g_autoptr(GError) error = NULL;
    g_autoptr(json_object) draft = read_service(g_strstrip(key), &error);
    if (!draft) {
        test_finished(error->message);
        return;
    }
    gtk_widget_set_sensitive(form.test, FALSE);
    gtk_label_set_text(GTK_LABEL(form.note), "正在测试连接…");
    test_connection(draft, key, test_finished);
}

/* 只有用户明确选择后才允许把密钥写入明文配置。取消时保留表单。 */
static const char *choose_fallback(gboolean can_create)
{
    GtkWidget *question = gtk_message_dialog_new(GTK_WINDOW(form.dialog), GTK_DIALOG_MODAL,
        GTK_MESSAGE_WARNING, GTK_BUTTONS_NONE, "%s",
        can_create ? "尚未创建系统默认密钥环" : "系统密钥环不可用或已锁定");
    gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(question),
        "%s仅本次使用会在退出托盘时清除密钥。本地保存会将密钥明文写入个人配置文件。",
        can_create ? "你可以在系统窗口中设置密钥环密码。创建后，拾译会将此密钥存入系统默认密钥环。\n" : "");
    gtk_dialog_add_buttons(GTK_DIALOG(question), "取消", GTK_RESPONSE_CANCEL,
                           "本地保存", 1, "仅本次使用", 2, NULL);
    if (can_create) gtk_dialog_add_button(GTK_DIALOG(question), "创建密钥环…", 3);
    int choice = gtk_dialog_run(GTK_DIALOG(question));
    gtk_widget_destroy(question);
    if (choice == 3) return "keyring";
    return choice == 1 ? "local" : choice == 2 ? "session" : NULL;
}

/* 锁定或未运行密钥环时提供可选退路，磁盘写入失败仍需用户修正。 */
static gboolean save_service(void)
{
    cancel_connection_test();
    g_autofree char *key = g_strdup(gtk_entry_get_text(GTK_ENTRY(form.key)));
    g_autoptr(GError) error = NULL;
    g_autoptr(json_object) draft = read_service(g_strstrip(key), &error);
    if (draft && service_commit(configuration, form.index, draft, key, &error)) return TRUE;
    gboolean can_create = g_error_matches(error, G_IO_ERROR, G_IO_ERROR_NOT_INITIALIZED);
    if (can_create || g_error_matches(error, G_IO_ERROR, G_IO_ERROR_NOT_CONNECTED)) {
        const char *choice = choose_fallback(can_create);
        if (!choice) {
            reset_test();
            return FALSE;
        }
        if (g_str_equal(choice, "keyring") && !create_default_keyring()) {
            test_finished("未创建密钥环，密钥未保存。可重新选择保存方式。");
            return FALSE;
        }
        g_clear_error(&error);
        gtk_combo_box_set_active_id(GTK_COMBO_BOX(form.storage), choice);
        set_text(draft, "Storage", choice);
        if (service_commit(configuration, form.index, draft, key, &error)) return TRUE;
    }
    test_finished(error->message);
    return FALSE;
}

/* 各平台只创建需要的字段，密钥控件在填值前即切换到密码模式。 */
static GtkWidget *form_entry(GtkGrid *grid, int row, const char *title, const char *text, gboolean is_key)
{
    GtkWidget *label = gtk_label_new(title);
    gtk_widget_set_halign(label, GTK_ALIGN_START);
    gtk_grid_attach(grid, label, 0, row, 1, 1);
    GtkWidget *entry = gtk_entry_new();
    gtk_widget_set_hexpand(entry, TRUE);
    if (is_key) {
        gtk_entry_set_visibility(GTK_ENTRY(entry), FALSE);
        gtk_entry_set_input_purpose(GTK_ENTRY(entry), GTK_INPUT_PURPOSE_PASSWORD);
    }
    if (text) gtk_entry_set_text(GTK_ENTRY(entry), text);
    gtk_label_set_mnemonic_widget(GTK_LABEL(label), entry);
    gtk_grid_attach(grid, entry, 1, row, 1, 1);
    g_signal_connect_swapped(entry, "changed", G_CALLBACK(reset_test), NULL);
    return entry;
}

/* 同一界面承载新增和修改，关闭后断开尚未完成的测试回调。 */
static void edit_service(Provider provider, size_t index)
{
    json_object *old = json_object_array_get_idx(json_object_object_get(*configuration, "Services"), index);
    g_autofree char *title = g_strdup_printf("%s · %s", old ? "编辑服务" : "添加服务", provider_names[provider]);
    form = (ServiceForm){ .provider = provider, .index = index };
    form.confirmed_endpoint = g_strdup(json_text(old, "ConfirmedHttpEndpoint"));
    form.dialog = gtk_dialog_new_with_buttons(title, GTK_WINDOW(preferences),
        GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
        "取消", GTK_RESPONSE_CANCEL, "保存", GTK_RESPONSE_ACCEPT, NULL);
    gtk_window_set_default_size(GTK_WINDOW(form.dialog), 488, -1);
    gtk_widget_set_name(form.dialog, "preferences");
    GtkGrid *grid = GTK_GRID(gtk_grid_new());
    gtk_grid_set_column_spacing(grid, 16);
    gtk_grid_set_row_spacing(grid, 12);
    gtk_container_set_border_width(GTK_CONTAINER(grid), 18);
    gtk_container_add(GTK_CONTAINER(gtk_dialog_get_content_area(GTK_DIALOG(form.dialog))), GTK_WIDGET(grid));
    int row = 0;
    form.name = form_entry(grid, row++, "服务名称", old ? json_text(old, "Name") : provider_names[provider], FALSE);
    gtk_entry_set_max_length(GTK_ENTRY(form.name), 40);
    if (provider == CHAT) {
        form.endpoint = form_entry(grid, row++, "完整接口地址", json_text(old, "Endpoint"), FALSE);
        gtk_entry_set_placeholder_text(GTK_ENTRY(form.endpoint), "https://…/v1/chat/completions");
        form.host = gtk_label_new(NULL);
        gtk_label_set_xalign(GTK_LABEL(form.host), 0);
        gtk_label_set_ellipsize(GTK_LABEL(form.host), PANGO_ELLIPSIZE_MIDDLE);
        gtk_style_context_add_class(gtk_widget_get_style_context(form.host), "dim-label");
        gtk_grid_attach(grid, form.host, 1, row++, 1, 1);
        form.model = form_entry(grid, row++, "模型", json_text(old, "Model"), FALSE);
    } else {
        const char *ids[] = { "APP ID", "应用 ID", "AccessKey ID", "Access Key ID" };
        form.app = form_entry(grid, row++, ids[provider], json_text(old, "AppId"), FALSE);
    }
    const char *keys[] = { "密钥", "应用密钥", "AccessKey Secret", "Secret Access Key", "API Key（可选）" };
    g_autofree char *password = old ? credential_read(old) : NULL;
    if (old && !password && unlock_keyring(old)) password = credential_read(old);
    /* 读不到已有密钥时，不能把一次重命名保存成无需鉴权的服务。 */
    form.needs_key = old && !password;
    form.key = form_entry(grid, row++, keys[provider], password, TRUE);
    GtkWidget *label = gtk_label_new("密钥保存");
    gtk_widget_set_halign(label, GTK_ALIGN_START);
    gtk_grid_attach(grid, label, 0, row, 1, 1);
    form.storage = gtk_combo_box_text_new();
    GtkComboBoxText *storage = GTK_COMBO_BOX_TEXT(form.storage);
    gtk_combo_box_text_append(storage, "keyring", "系统密钥环（推荐）");
    gtk_combo_box_text_append(storage, "session", "仅本次使用");
    gtk_combo_box_text_append(storage, "local", "本地保存（明文）");
    const char *mode = json_text(old, "Storage");
    if (!mode || g_str_equal(mode, "none") || g_str_equal(mode, "legacy")) mode = "keyring";
    gtk_combo_box_set_active_id(GTK_COMBO_BOX(storage), mode);
    gtk_grid_attach(grid, form.storage, 1, row++, 1, 1);
    g_signal_connect_swapped(form.storage, "changed", G_CALLBACK(reset_test), NULL);
    form.note = gtk_label_new(NULL);
    gtk_label_set_line_wrap(GTK_LABEL(form.note), TRUE);
    gtk_label_set_xalign(GTK_LABEL(form.note), 0);
    gtk_label_set_max_width_chars(GTK_LABEL(form.note), 46);
    gtk_style_context_add_class(gtk_widget_get_style_context(form.note), "dim-label");
    gtk_grid_attach(grid, form.note, 0, row, 2, 1);
    form.test = gtk_button_new_with_label("测试连接");
    g_signal_connect_swapped(form.test, "clicked", G_CALLBACK(check_connection), NULL);
    gtk_grid_attach(grid, form.test, 0, ++row, 1, 1);
    gtk_style_context_add_class(gtk_widget_get_style_context(
        gtk_dialog_get_widget_for_response(GTK_DIALOG(form.dialog), GTK_RESPONSE_ACCEPT)), "primary");
    reset_test();
    if (form.needs_key) test_finished("未读取到原密钥，请重新填写。");
    gtk_widget_show_all(form.dialog);
    /* 托盘退出时编辑器可能在密钥存储选择期间被隐藏，不再进入模态循环。 */
    while (gtk_widget_get_visible(form.dialog) &&
           gtk_dialog_run(GTK_DIALOG(form.dialog)) == GTK_RESPONSE_ACCEPT && !save_service()) {}
    cancel_connection_test();
    gtk_widget_destroy(form.dialog);
    g_clear_pointer(&form.confirmed_endpoint, g_free);
    refresh_services();
}

/* 菜单里的预置项只提供协议模板，不直接启用任何服务。 */
static void add_service(GtkMenuItem *item, gpointer data)
{
    json_object *list = json_object_object_get(*configuration, "Services");
    edit_service(GPOINTER_TO_INT(data), json_object_array_length(list));
}

/* 编辑原项时固定协议，避免把已保存的密钥交给另一家服务。 */
static void edit_existing(GtkButton *button, gpointer data)
{
    size_t index = GPOINTER_TO_UINT(data);
    json_object *service = json_object_array_get_idx(json_object_object_get(*configuration, "Services"), index);
    edit_service(service_provider(service), index);
}

/* 明确确认后同时移除选中服务及其凭据。删除当前项会回到离线模式。 */
static void remove_service(GtkButton *button, gpointer data)
{
    size_t index = GPOINTER_TO_UINT(data);
    json_object *service = json_object_array_get_idx(json_object_object_get(*configuration, "Services"), index);
    GtkWidget *question = gtk_message_dialog_new(GTK_WINDOW(preferences), GTK_DIALOG_MODAL,
        GTK_MESSAGE_QUESTION, GTK_BUTTONS_NONE, "删除「%s」和已保存的密钥？", json_text(service, "Name"));
    gtk_dialog_add_buttons(GTK_DIALOG(question), "取消", GTK_RESPONSE_CANCEL, "删除", GTK_RESPONSE_ACCEPT, NULL);
    int answer = gtk_dialog_run(GTK_DIALOG(question));
    gtk_widget_destroy(question);
    if (answer != GTK_RESPONSE_ACCEPT) return;
    g_autoptr(GError) error = NULL;
    if (!service_commit(configuration, index, NULL, NULL, &error))
        gtk_label_set_text(GTK_LABEL(warning), error->message);
    else refresh_services();
}

/* 只展示手动添加的账号，密钥和完整地址不会出现在列表中。 */
static void refresh_services(void)
{
    g_autoptr(GList) children = gtk_container_get_children(GTK_CONTAINER(service_list));
    for (GList *item = children; item; item = item->next) gtk_widget_destroy(item->data);
    json_object *list = json_object_object_get(*configuration, "Services");
    if (!json_object_array_length(list)) {
        GtkWidget *note = gtk_label_new("当前仅使用本地 OCR。添加服务后可在主窗口切换。");
        gtk_label_set_line_wrap(GTK_LABEL(note), TRUE);
        gtk_label_set_xalign(GTK_LABEL(note), 0);
        gtk_style_context_add_class(gtk_widget_get_style_context(note), "dim-label");
        gtk_container_add(GTK_CONTAINER(service_list), note);
    }
    for (size_t i = 0; i < json_object_array_length(list); i++) {
        json_object *service = json_object_array_get_idx(list, i);
        GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
        gtk_container_add(GTK_CONTAINER(service_list), row);
        const char *name = json_text(service, "Name");
        GtkWidget *label = gtk_label_new(name);
        gtk_widget_set_tooltip_text(label, name);
        gtk_label_set_ellipsize(GTK_LABEL(label), PANGO_ELLIPSIZE_END);
        gtk_label_set_xalign(GTK_LABEL(label), 0);
        gtk_box_pack_start(GTK_BOX(row), label, TRUE, TRUE, 0);
        const char *storage = json_text(service, "Storage");
        const char *kind = g_str_equal(storage, "session") ? "临时" :
                           g_str_equal(storage, "keyring") ? "密钥环" :
                           g_str_equal(storage, "none") ? "无密钥" : "本地明文";
        GtkWidget *hint = gtk_label_new(kind);
        gtk_style_context_add_class(gtk_widget_get_style_context(hint), "dim-label");
        gtk_container_add(GTK_CONTAINER(row), hint);
        GtkWidget *edit = gtk_button_new_with_label("编辑");
        GtkWidget *remove = gtk_button_new_with_label("删除");
        g_signal_connect(edit, "clicked", G_CALLBACK(edit_existing), GUINT_TO_POINTER(i));
        g_signal_connect(remove, "clicked", G_CALLBACK(remove_service), GUINT_TO_POINTER(i));
        gtk_container_add(GTK_CONTAINER(row), edit);
        gtk_container_add(GTK_CONTAINER(row), remove);
    }
    gtk_widget_show_all(service_list);
}

/* 服务在各自的对话框里独立保存，关闭偏好页不回滚服务编辑。 */
static void build_services(GtkWidget *box)
{
    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 0);
    GtkWidget *heading = gtk_label_new("翻译服务");
    gtk_style_context_add_class(gtk_widget_get_style_context(heading), "heading");
    gtk_box_pack_start(GTK_BOX(row), heading, FALSE, FALSE, 0);
    GtkWidget *add = gtk_menu_button_new();
    gtk_button_set_label(GTK_BUTTON(add), "＋ 添加服务  ▾");
    GtkWidget *menu = gtk_menu_new();
    for (int i = 0; i < PROVIDER_COUNT; ++i) {
        GtkWidget *item = gtk_menu_item_new_with_label(provider_names[i]);
        g_signal_connect(item, "activate", G_CALLBACK(add_service), GINT_TO_POINTER(i));
        gtk_menu_shell_append(GTK_MENU_SHELL(menu), item);
    }
    gtk_widget_show_all(menu);
    gtk_menu_button_set_popup(GTK_MENU_BUTTON(add), menu);
    gtk_box_pack_end(GTK_BOX(row), add, FALSE, FALSE, 0);
    service_list = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_box_pack_start(GTK_BOX(box), service_list, FALSE, FALSE, 0);
    refresh_services();
}

/* 修改快捷键之前验证整组绑定。若写入失败则恢复原绑定。 */
static gboolean save_settings(json_object **settings, GError **error)
{
    g_autoptr(json_object) next = NULL;
    json_object_deep_copy(*settings, &next, NULL);
    if (!is_wayland_session())
        for (size_t i = 0; i < G_N_ELEMENTS(entries); ++i) read_field(next, hotkey_names[i], entries[i]);
    if (!hotkeys_apply(next, error)) return FALSE;
    if (!settings_save(next, error)) {
        g_autoptr(GError) rollback = NULL;
        if (!hotkeys_apply(*settings, &rollback)) g_warning("恢复热键失败：%s", rollback->message);
        return FALSE;
    }
    json_object_put(*settings);
    *settings = g_steal_pointer(&next);
    if (!autostart_set(gtk_switch_get_active(GTK_SWITCH(autostart)), error)) return FALSE;
    report_autostart();
    return TRUE;
}

/* 校验失败时保留已输入的内容，允许就地修正。 */
static void on_response(GtkDialog *dialog, int response, gpointer data)
{
    if (response == GTK_RESPONSE_ACCEPT) {
        g_autoptr(GError) error = NULL;
        if (!save_settings(data, &error)) {
            gtk_label_set_text(GTK_LABEL(warning), error->message);
            log_event("settings.error", g_quark_to_string(error->domain));
            return;
        }
        show_status("设置已保存。");
    }
    gtk_widget_destroy(GTK_WIDGET(dialog));
}

/* 只打开桌面对应的设置页，按键选择和冲突处理交给系统。 */
static void open_keyboard_settings(GtkButton *button, gpointer data)
{
    g_autoptr(GError) error = NULL;
    gboolean is_ukui = GPOINTER_TO_INT(data);
    /* stdout 是拾译与托盘的会话管道，设置进程继承它会让托盘等不到界面退出。 */
    g_autoptr(GSubprocess) settings = g_subprocess_new(G_SUBPROCESS_FLAGS_STDOUT_SILENCE, &error,
        is_ukui ? "ukui-control-center" : "gnome-control-center",
        is_ukui ? "-m" : "keyboard", is_ukui ? "shortcut" : NULL, NULL);
    if (!settings) {
        log_event("settings.keyboard", g_quark_to_string(error->domain));
        gtk_label_set_text(GTK_LABEL(warning), "请在系统设置中打开快捷键页面。");
    }
}

/* 切换到其他命令或系统设置后，避免旧按钮继续提示已复制。 */
static gboolean reset_copy_label(GtkWidget *button, GdkEventFocus *event, gpointer data)
{
    gtk_button_set_label(GTK_BUTTON(button), data);
    return FALSE;
}

/* 使用标签中的完整命令，视觉上省略的路径也可以直接粘贴。 */
static void copy_command(GtkButton *button, gpointer data)
{
    const char *command = gtk_label_get_text(GTK_LABEL(data));
    gtk_clipboard_set_text(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD), command, -1);
    gtk_widget_grab_focus(GTK_WIDGET(button));
    gtk_button_set_label(button, "已复制");
}

/* 窄窗口中只省略展示文字，复制时保留完整命令或目录。 */
static GtkWidget *copy_row(const char *text, const char *action)
{
    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *label = gtk_label_new(text);
    gtk_label_set_ellipsize(GTK_LABEL(label), PANGO_ELLIPSIZE_START);
    gtk_label_set_xalign(GTK_LABEL(label), 0);
    gtk_widget_set_tooltip_text(label, text);
    gtk_box_pack_start(GTK_BOX(row), label, TRUE, TRUE, 0);
    GtkWidget *copy = gtk_button_new_with_label(action);
    g_signal_connect(copy, "clicked", G_CALLBACK(copy_command), label);
    g_signal_connect(copy, "focus-out-event", G_CALLBACK(reset_copy_label), (gpointer)action);
    gtk_box_pack_end(GTK_BOX(row), copy, FALSE, FALSE, 0);
    return row;
}

/* Wayland 由系统运行命令。便携包使用本次启动的实际路径，包括其中的空格。 */
static void wayland_shortcuts(GtkGrid *grid, int line)
{
    const char *desktop = g_getenv("XDG_CURRENT_DESKTOP");
    gboolean is_ukui = is_ukui_desktop();
    g_autofree char *path = program_path("shiyi");
    gboolean is_kare = is_ukui && is_kare_install(path);
    g_autofree char *center = g_find_program_in_path(is_ukui ? "ukui-control-center" : "gnome-control-center");
    /* V11 从 KARE 启动控制中心会显示空白页。桌面选择器需指向容器导出的应用目录。 */
    if (is_kare) {
        GtkWidget *title = gtk_label_new("应用目录");
        gtk_widget_set_halign(title, GTK_ALIGN_START);
        gtk_grid_attach(grid, title, 0, line, 1, 1);
        gtk_grid_attach(grid, copy_row("/opt/system/resource/applications", "复制路径"), 1, line++, 1, 1);
    } else if (center && (is_ukui || (desktop && strstr(desktop, "GNOME")))) {
        GtkWidget *open = gtk_button_new_with_label(is_ukui ? "打开系统快捷键设置" : "打开系统键盘设置");
        gtk_widget_set_halign(open, GTK_ALIGN_END);
        g_signal_connect(open, "clicked", G_CALLBACK(open_keyboard_settings), GINT_TO_POINTER(is_ukui));
        gtk_grid_attach(grid, open, 1, line - 1, 1, 1);
    }
    const char *titles[] = { "打开输入窗口", "选中取词（实验）", "截图识别 / 翻译", "仅识别并复制" };
    /* 仅系统包安装了对应的应用文件，便携包不能误绑定到另一个安装。 */
    gboolean has_entries = is_ukui && g_str_equal(path, "/usr/lib/shiyi/shiyi") &&
        g_file_test("/usr/share/applications/shiyi-input.desktop", G_FILE_TEST_IS_REGULAR);
    g_autofree char *executable = g_str_equal(path, "/usr/lib/shiyi/shiyi")
        ? g_strdup("/usr/bin/shiyi") : g_shell_quote(path);
    for (size_t i = 0; i < G_N_ELEMENTS(hotkey_actions); i++) {
        GtkWidget *title = gtk_label_new(titles[i]);
        gtk_widget_set_halign(title, GTK_ALIGN_START);
        gtk_grid_attach(grid, title, 0, line, 1, 1);
        if (has_entries) {
            const char *names[] = { "拾译 · 输入", "拾译 · 取词", "拾译 · 截图", "拾译 · 仅 OCR" };
            GtkWidget *entry = gtk_label_new(names[i]);
            gtk_widget_set_halign(entry, GTK_ALIGN_START);
            gtk_grid_attach(grid, entry, 1, line++, 1, 1);
            continue;
        }
        g_autofree char *command = g_strconcat(executable, " --", hotkey_actions[i], NULL);
        gtk_grid_attach(grid, copy_row(command, "复制命令"), 1, line++, 1, 1);
    }
    const char *guide_text = "复制命令后，在桌面系统设置的键盘快捷键中添加自定义绑定。";
    if (is_kare)
        guide_text = "在系统「设置 → 快捷键 → 自定义快捷键」中添加。选择程序时，双击地址栏粘贴上方目录，回车后搜索 shiyi。纯 OCR 可试 Ctrl+Alt+Y。";
    else if (is_ukui)
        guide_text = has_entries
            ? "在「自定义快捷键」中添加，选择上方对应的应用。Ctrl+Alt+E 通常已被占用，纯 OCR 可试 Ctrl+Alt+Y。"
            : "UKUI 需要选择应用文件。请使用对应系统的拾译安装包，其中包含四个快捷键入口。";
    GtkWidget *guide = gtk_label_new(guide_text);
    gtk_style_context_add_class(gtk_widget_get_style_context(guide), "dim-label");
    gtk_label_set_line_wrap(GTK_LABEL(guide), TRUE);
    gtk_widget_set_halign(guide, GTK_ALIGN_START);
    gtk_grid_attach(grid, guide, 0, line, 2, 1);
}

/* 密钥只在密码输入框编辑。小屏幕通过滚动区域保留全部设置入口。 */
GtkWidget *settings_dialog(GtkWindow *owner, json_object **settings)
{
    GtkWidget *dialog = gtk_dialog_new_with_buttons("拾译设置", owner,
        GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
        "关闭", GTK_RESPONSE_CANCEL, "保存偏好", GTK_RESPONSE_ACCEPT, NULL);
    configuration = settings;
    preferences = dialog;
    gtk_widget_set_name(dialog, "preferences");
    gtk_window_set_default_size(GTK_WINDOW(dialog), 520, 612);
    gtk_window_set_position(GTK_WINDOW(dialog), GTK_WIN_POS_CENTER_ON_PARENT);
    GtkWidget *content = gtk_dialog_get_content_area(GTK_DIALOG(dialog));
    gtk_container_set_border_width(GTK_CONTAINER(content), 14);
    GtkWidget *scroller = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroller), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_box_pack_start(GTK_BOX(content), scroller, TRUE, TRUE, 0);
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_container_set_border_width(GTK_CONTAINER(box), 6);
    gtk_container_add(GTK_CONTAINER(scroller), box);
    build_services(box);
    const char *labels[] = { "打开输入窗口", "选中取词", "截图识别 / 翻译", "截图 OCR 并复制" };
    GtkGrid *grid = GTK_GRID(gtk_grid_new());
    gtk_grid_set_column_spacing(grid, 18);
    gtk_grid_set_row_spacing(grid, 9);
    gtk_box_pack_start(GTK_BOX(box), GTK_WIDGET(grid), FALSE, FALSE, 0);
    GtkWidget *heading = gtk_label_new("全局快捷键");
    gtk_widget_set_halign(heading, GTK_ALIGN_START);
    gtk_style_context_add_class(gtk_widget_get_style_context(heading), "heading");
    gtk_grid_attach(grid, heading, 0, 0, 1, 1);
    if (is_wayland_session()) {
        wayland_shortcuts(grid, 1);
    } else {
        for (size_t i = 0; i < G_N_ELEMENTS(entries); i++) {
            GtkWidget *title = gtk_label_new(labels[i]);
            gtk_widget_set_halign(title, GTK_ALIGN_START);
            gtk_grid_attach(grid, title, 0, i + 1, 1, 1);
            entries[i] = gtk_entry_new();
            gtk_widget_set_hexpand(entries[i], TRUE);
            gtk_label_set_mnemonic_widget(GTK_LABEL(title), entries[i]);
            gtk_entry_set_text(GTK_ENTRY(entries[i]), json_text(*settings, hotkey_names[i]));
            gtk_grid_attach(grid, entries[i], 1, i + 1, 1, 1);
        }
        GtkWidget *hint = gtk_label_new("使用 Ctrl、Alt 或 Super 组合键，例如 Ctrl+Alt+E。");
        gtk_style_context_add_class(gtk_widget_get_style_context(hint), "dim-label");
        gtk_widget_set_halign(hint, GTK_ALIGN_START);
        gtk_grid_attach(grid, hint, 0, G_N_ELEMENTS(entries) + 1, 2, 1);
    }
    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 3);
    GtkWidget *label = gtk_label_new("登录后自动启动");
    gtk_box_pack_start(GTK_BOX(row), label, FALSE, FALSE, 0);
    autostart = gtk_switch_new();
    gtk_label_set_mnemonic_widget(GTK_LABEL(label), autostart);
    gtk_switch_set_active(GTK_SWITCH(autostart), autostart_enabled());
    gtk_box_pack_end(GTK_BOX(row), autostart, FALSE, FALSE, 0);
    warning = gtk_label_new(NULL);
    gtk_label_set_line_wrap(GTK_LABEL(warning), TRUE);
    gtk_style_context_add_class(gtk_widget_get_style_context(warning), "error");
    gtk_box_pack_start(GTK_BOX(content), warning, FALSE, FALSE, 3);
    GtkWidget *save = gtk_dialog_get_widget_for_response(GTK_DIALOG(dialog), GTK_RESPONSE_ACCEPT);
    gtk_style_context_add_class(gtk_widget_get_style_context(save), "primary");
    g_signal_connect(dialog, "response", G_CALLBACK(on_response), settings);
    g_signal_connect_swapped(dialog, "destroy", G_CALLBACK(cancel_connection_test), NULL);
    return dialog;
}
