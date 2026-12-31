#include "ui.h"
#include "hotkeys.h"
#include "translation.h"

static const char *fields[] = { "Endpoint", "Model", "ApiKey",
                                "InputHotkey", "SelectionHotkey", "OcrHotkey", "OcrCopyHotkey" };
static GtkWidget *entries[G_N_ELEMENTS(fields)];
static GtkWidget *chat_option, *chat_labels[3], *chat_inputs[3];
static GtkWidget *test_button, *service_note;
static GtkWidget *autostart;
static GtkWidget *warning;

/* 编辑参数时撤销旧结论，避免把上一次成功误认为新模型也可用。 */
static void reset_test(void)
{
    cancel_connection_test();
    gtk_widget_set_sensitive(test_button, TRUE);
    gtk_label_set_text(GTK_LABEL(service_note), "密钥明文保存在本机。测试会发送 Hello，可能产生少量费用。");
}

/* 在同一对话框内往返切换时保留输入，只有自定义服务才显示密钥和连接测试。 */
static void provider_changed(GtkToggleButton *option, gpointer data)
{
    gboolean is_chat = gtk_toggle_button_get_active(option);
    reset_test();
    for (size_t i = 0; i < G_N_ELEMENTS(chat_labels); i++) {
        gtk_widget_set_visible(chat_labels[i], is_chat);
        gtk_widget_set_visible(chat_inputs[i], is_chat);
    }
    if (!is_chat)
        gtk_label_set_text(GTK_LABEL(service_note), "实验性服务，待译文字会发送给微软。接口可能限流或停用。");
}

/* 保存和测试读取同一份表单快照，测试不写配置或注册快捷键。 */
static json_object *form_settings(json_object *settings, GError **error)
{
    g_autoptr(json_object) next = NULL;
    json_object_deep_copy(settings, &next, NULL);
    gboolean is_chat = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(chat_option));
    set_text(next, "Provider", is_chat ? PROVIDER_CHAT : PROVIDER_MICROSOFT);
    /* 隐藏的模型字段沿用已保存的值，避免覆盖之前的配置。 */
    size_t first = is_chat ? 0 : G_N_ELEMENTS(chat_labels);
    for (size_t i = first; i < G_N_ELEMENTS(fields); i++) {
        g_autofree char *text = g_strdup(gtk_entry_get_text(GTK_ENTRY(entries[i])));
        set_text(next, fields[i], g_strstrip(text));
    }
    if (!settings_validate(next, error)) return NULL;
    return g_steal_pointer(&next);
}

/* 测试结果只在当前表单内展示，保留主窗口的翻译状态。 */
static void test_finished(const char *message)
{
    gtk_widget_set_sensitive(test_button, TRUE);
    gtk_label_set_text(GTK_LABEL(service_note), message);
}

/* 使用当前输入的服务参数，不必先保存尚未确认可用的配置。 */
static void check_connection(GtkButton *button, gpointer data)
{
    json_object **settings = data;
    g_autoptr(GError) error = NULL;
    g_autoptr(json_object) draft = form_settings(*settings, &error);
    if (!draft) {
        test_finished(error->message);
        return;
    }
    gtk_widget_set_sensitive(test_button, FALSE);
    gtk_label_set_text(GTK_LABEL(service_note), "正在测试连接…");
    test_connection(draft, test_finished);
}

/* 在修改配置文件前验证整组热键，写入失败时把注册恢复到原配置。 */
static gboolean save_settings(json_object **settings, GError **error)
{
    g_autoptr(json_object) next = form_settings(*settings, error);
    if (!next || !hotkeys_apply(next, error)) return FALSE;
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

/* 密钥只在密码输入框编辑。小屏幕通过滚动区域保留全部设置入口。 */
GtkWidget *settings_dialog(GtkWindow *owner, json_object **settings)
{
    GtkWidget *dialog = gtk_dialog_new_with_buttons("拾译设置", owner,
        GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
        "取消", GTK_RESPONSE_CANCEL, "保存", GTK_RESPONSE_ACCEPT, NULL);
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
    const char *labels[] = { "完整接口地址", "模型", "API Key",
                             "打开输入窗口", "翻译选中文字", "截图 OCR 并翻译", "截图 OCR 并复制" };
    GtkWidget *grid = gtk_grid_new();
    gtk_grid_set_column_spacing(GTK_GRID(grid), 18);
    gtk_grid_set_row_spacing(GTK_GRID(grid), 9);
    gtk_box_pack_start(GTK_BOX(box), grid, FALSE, FALSE, 0);
    /* 文字分段按钮避免因下拉箭头额外加载 SVG 渲染库。 */
    GtkWidget *options = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_box_set_homogeneous(GTK_BOX(options), TRUE);
    gtk_style_context_add_class(gtk_widget_get_style_context(options), GTK_STYLE_CLASS_LINKED);
    GtkWidget *microsoft = gtk_radio_button_new_with_label(NULL, "微软翻译（免密钥）");
    chat_option = gtk_radio_button_new_with_label_from_widget(GTK_RADIO_BUTTON(microsoft), "自定义");
    gtk_toggle_button_set_mode(GTK_TOGGLE_BUTTON(microsoft), FALSE);
    gtk_toggle_button_set_mode(GTK_TOGGLE_BUTTON(chat_option), FALSE);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(chat_option), !uses_microsoft(*settings));
    gtk_box_pack_start(GTK_BOX(options), microsoft, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(options), chat_option, TRUE, TRUE, 0);
    gtk_grid_attach(GTK_GRID(grid), options, 1, 0, 1, 1);
    int line = 0;
    for (size_t i = 0; i < G_N_ELEMENTS(fields); i++) {
        if (i == 0 || i == G_N_ELEMENTS(chat_labels)) {
            GtkWidget *heading = gtk_label_new(i == 0 ? "翻译服务" : "全局快捷键");
            gtk_widget_set_halign(heading, GTK_ALIGN_START);
            gtk_style_context_add_class(gtk_widget_get_style_context(heading), "heading");
            gtk_grid_attach(GTK_GRID(grid), heading, 0, line++, i == 0 ? 1 : 2, 1);
            if (i == 0) gtk_label_set_mnemonic_widget(GTK_LABEL(heading), microsoft);
        }
        GtkWidget *label = gtk_label_new(labels[i]);
        gtk_widget_set_halign(label, GTK_ALIGN_START);
        gtk_grid_attach(GTK_GRID(grid), label, 0, line, 1, 1);
        entries[i] = gtk_entry_new();
        gtk_widget_set_hexpand(entries[i], TRUE);
        gtk_label_set_mnemonic_widget(GTK_LABEL(label), entries[i]);
        GtkWidget *field = entries[i];
        if (i == 2) {
            gtk_entry_set_visibility(GTK_ENTRY(entries[i]), FALSE);
            gtk_entry_set_input_purpose(GTK_ENTRY(entries[i]), GTK_INPUT_PURPOSE_PASSWORD);
            field = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
            gtk_box_pack_start(GTK_BOX(field), entries[i], TRUE, TRUE, 0);
            test_button = gtk_button_new_with_label("测试连接");
            gtk_box_pack_start(GTK_BOX(field), test_button, FALSE, FALSE, 0);
            g_signal_connect(test_button, "clicked", G_CALLBACK(check_connection), settings);
        }
        gtk_entry_set_text(GTK_ENTRY(entries[i]), json_text(*settings, fields[i]));
        if (i < G_N_ELEMENTS(chat_labels)) {
            chat_labels[i] = label;
            chat_inputs[i] = field;
            gtk_widget_show_all(field);
            gtk_widget_set_no_show_all(label, TRUE);
            gtk_widget_set_no_show_all(field, TRUE);
            g_signal_connect_swapped(entries[i], "changed", G_CALLBACK(reset_test), NULL);
        }
        gtk_grid_attach(GTK_GRID(grid), field, 1, line++, 1, 1);
        if (i == 2 || i + 1 == G_N_ELEMENTS(fields)) {
            GtkWidget *note = gtk_label_new(NULL);
            if (i == 2) {
                service_note = note;
                g_signal_connect(chat_option, "toggled", G_CALLBACK(provider_changed), NULL);
                provider_changed(GTK_TOGGLE_BUTTON(chat_option), NULL);
            } else gtk_label_set_text(GTK_LABEL(note), "使用 Ctrl、Alt 或 Super 组合键，例如 Ctrl+Alt+E。");
            gtk_style_context_add_class(gtk_widget_get_style_context(note), "dim-label");
            gtk_label_set_line_wrap(GTK_LABEL(note), TRUE);
            gtk_widget_set_halign(note, GTK_ALIGN_START);
            gtk_grid_attach(GTK_GRID(grid), note, 0, line++, 2, 1);
        }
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
