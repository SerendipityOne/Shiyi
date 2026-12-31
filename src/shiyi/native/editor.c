#include "ui.h"
#include "hotkeys.h"

static const char *fields[] = { "Endpoint", "Model", "ApiKey",
                                "InputHotkey", "SelectionHotkey", "OcrHotkey", "OcrCopyHotkey" };
static GtkWidget *entries[G_N_ELEMENTS(fields)];
static GtkWidget *autostart;
static GtkWidget *warning;

/* 在修改配置文件前验证整组热键，写入失败时把注册恢复到原配置。 */
static gboolean save_settings(json_object **settings, GError **error)
{
    g_autoptr(json_object) next = NULL;
    json_object_deep_copy(*settings, &next, NULL);
    for (size_t i = 0; i < G_N_ELEMENTS(fields); i++) {
        g_autofree char *text = g_strdup(gtk_entry_get_text(GTK_ENTRY(entries[i])));
        set_text(next, fields[i], g_strstrip(text));
    }
    if (!settings_validate(next, error) || !hotkeys_apply(next, error)) return FALSE;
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
    int line = 0;
    for (size_t i = 0; i < G_N_ELEMENTS(fields); i++) {
        if (i == 0 || i == 3) {
            GtkWidget *heading = gtk_label_new(i == 0 ? "翻译服务" : "全局快捷键");
            gtk_widget_set_halign(heading, GTK_ALIGN_START);
            gtk_style_context_add_class(gtk_widget_get_style_context(heading), "heading");
            gtk_grid_attach(GTK_GRID(grid), heading, 0, line++, 2, 1);
        }
        GtkWidget *label = gtk_label_new(labels[i]);
        gtk_widget_set_halign(label, GTK_ALIGN_START);
        gtk_grid_attach(GTK_GRID(grid), label, 0, line, 1, 1);
        entries[i] = gtk_entry_new();
        gtk_widget_set_hexpand(entries[i], TRUE);
        gtk_label_set_mnemonic_widget(GTK_LABEL(label), entries[i]);
        if (i == 2) {
            gtk_entry_set_visibility(GTK_ENTRY(entries[i]), FALSE);
            gtk_entry_set_input_purpose(GTK_ENTRY(entries[i]), GTK_INPUT_PURPOSE_PASSWORD);
        }
        gtk_entry_set_text(GTK_ENTRY(entries[i]), json_text(*settings, fields[i]));
        gtk_grid_attach(GTK_GRID(grid), entries[i], 1, line++, 1, 1);
        if (i == 2 || i + 1 == G_N_ELEMENTS(fields)) {
            GtkWidget *note = gtk_label_new(i == 2 ? "密钥以明文保存在本机个人配置中，不写入日志。"
                                                   : "使用 Ctrl、Alt 或 Super 组合键，例如 Ctrl+Alt+E。");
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
    return dialog;
}
