#include "ui.h"
#include "hotkeys.h"
#include "translation.h"
#include "capture.h"
#include <gdk/gdkx.h>
#include <gio/gunixinputstream.h>
#include <stdio.h>
#include <string.h>

static GtkWidget *window, *dialog;
static GtkWidget *input, *output, *status, *submit, *pin, *direction;
static json_object *settings;
static guint idle_timer;
static const char *directions[] = { "自动中英互译", "译成简体中文", "译成英文" };

static void dispatch(const char *command);

/* 读取整个缓冲区，不受当前选区和滚动位置影响。 */
static char *buffer_text(GtkWidget *view)
{
    GtkTextBuffer *buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(view));
    GtkTextIter begin, end;
    gtk_text_buffer_get_bounds(buffer, &begin, &end);
    return gtk_text_buffer_get_text(buffer, &begin, &end, FALSE);
}

/* 所有正文替换都经过文本缓冲区，避免把用户输入当成标记语言。 */
static void replace_text(GtkWidget *view, const char *text)
{
    gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(view)), text, -1);
}

/* 状态变化只更新文字，不主动唤起隐藏窗口。 */
void show_status(const char *message)
{
    gtk_label_set_text(GTK_LABEL(status), message);
}

/* 托盘勾选只反映已经写入的状态。 */
void report_autostart(void)
{
    g_print("autostart %d\n", autostart_enabled());
}

/* 只在内存中传递当前会话，配置和密钥不经过管道。 */
static gboolean release_if_idle(gpointer data)
{
    if (capturing() || translating() || dialog) return G_SOURCE_CONTINUE;
    g_autofree char *original = buffer_text(input);
    g_autofree char *translated = buffer_text(output);
    g_autoptr(json_object) session = json_object_new_object();
    set_text(session, "Input", original);
    set_text(session, "Output", translated);
    set_text(session, "Status", gtk_label_get_text(GTK_LABEL(status)));
    printf("session %s\n", json_object_to_json_string_ext(session, JSON_C_TO_STRING_PLAIN));
    idle_timer = 0;
    gtk_main_quit();
    return G_SOURCE_REMOVE;
}

/* 首次从热键进入截图再取消时，主窗口可能从未显示，也要计时退出。 */
static gboolean hide_window(void)
{
    gtk_widget_hide(window);
    if (!idle_timer) idle_timer = g_timeout_add(300000, release_if_idle, NULL);
    return TRUE;
}

/* 使用服务器时间戳让全局热键唤起的窗口能够获取输入焦点。 */
static void present(GtkWidget *widget)
{
    gtk_widget_show_all(widget);
    guint32 time = gdk_x11_get_server_time(gtk_widget_get_window(widget));
    gtk_window_present_with_time(GTK_WINDOW(widget), time);
}

/* GTK 窗口尺寸不含自绘标题栏。将它计入可见高度，排除四周的透明阴影。 */
static gboolean center_on_map(GtkWidget *widget, GdkEvent *event, gpointer data)
{
    GdkDisplay *display = gtk_widget_get_display(widget);
    GdkSeat *seat = gdk_display_get_default_seat(display);
    int x, y;
    gdk_device_get_position(gdk_seat_get_pointer(seat), NULL, &x, &y);
    GdkMonitor *monitor = gdk_display_get_monitor_at_point(display, x, y);
    GdkRectangle area;
    int width, height;
    gdk_monitor_get_geometry(monitor, &area);
    gtk_window_get_size(GTK_WINDOW(widget), &width, &height);
    height += gtk_widget_get_allocated_height(gtk_window_get_titlebar(GTK_WINDOW(widget)));
    gtk_window_move(GTK_WINDOW(widget), area.x + (area.width - width) / 2,
                    area.y + (area.height - height) / 2);
    return FALSE;
}

/* 无论从哪个入口唤起，原文框都能直接接收键盘输入。 */
static void show_input(void)
{
    g_clear_handle_id(&idle_timer, g_source_remove);
    present(window);
    gtk_widget_grab_focus(input);
}

/* GNOME 拖动标题栏时会暂时抓取键盘，GTK 此时报告失活，但 X11 焦点仍在浮窗上。 */
static gboolean hide_if_inactive(gpointer data)
{
    if (!gtk_widget_get_visible(window) || gtk_window_is_active(GTK_WINDOW(window)) ||
        dialog || gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(pin)) ||
        gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(direction))) return G_SOURCE_REMOVE;

    GdkWindow *toplevel = gtk_widget_get_window(window);
    Window focus;
    int revert;
    XGetInputFocus(GDK_WINDOW_XDISPLAY(toplevel), &focus, &revert);
    if (focus != GDK_WINDOW_XID(toplevel)) hide_window();
    return G_SOURCE_REMOVE;
}

/* 只监听顶层窗口的激活状态，切换文本框不会收起浮窗。 */
static void active_changed(GObject *widget, GParamSpec *spec, gpointer data)
{
    if (!gtk_window_is_active(GTK_WINDOW(window))) g_idle_add(hide_if_inactive, NULL);
}

/* 只追加本次收到的文本，不复制之前的整段译文，不移动用户选区。 */
static void append_translation(const char *text)
{
    GtkTextBuffer *buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(output));
    GtkTextIter end;
    gtk_text_buffer_get_end_iter(buffer, &end);
    gtk_text_buffer_insert(buffer, &end, text, -1);
}

/* 正常结束、停止和失败共用同一个按钮状态。 */
static void translation_finished(const char *message)
{
    gtk_button_set_label(GTK_BUTTON(submit), "翻译");
    show_status(message);
}

/* 取词和截图翻译会直接替换当前请求，纯 OCR 不进入此流程。 */
static void start_translation(void)
{
    g_autofree char *original = buffer_text(input);
    replace_text(output, "");
    show_status("正在翻译…");
    gtk_button_set_label(GTK_BUTTON(submit), "停止");
    translate(settings, original, append_translation, translation_finished);
}

/* Ctrl+Enter 和按钮均按请求状态切换提交或停止。 */
static void submit_clicked(void)
{
    if (translating()) stop_translation();
    else start_translation();
}

/* 置顶仅抑制失焦隐藏，Esc 始终允许主动收起。 */
static gboolean on_key(GtkWidget *widget, GdkEventKey *event, gpointer data)
{
    if (event->keyval == GDK_KEY_Escape) return hide_window();
    if ((event->state & GDK_CONTROL_MASK) &&
        (event->keyval == GDK_KEY_Return || event->keyval == GDK_KEY_KP_Enter)) {
        submit_clicked();
        return TRUE;
    }
    return FALSE;
}

/* 取消截图保持隐藏，错误才需要唤起窗口说明原因。 */
static void captured(const char *text, const char *error)
{
    if (!text && !error) {
        show_status("已取消截图。");
        return;
    }
    show_input();
    if (error) {
        show_status(error);
        log_event("capture.error", "text unavailable");
        return;
    }
    replace_text(input, text);
    start_translation();
}

/* 由 xclip 持有 CLIPBOARD，界面空闲退出后仍能粘贴。成功时保留原来的翻译会话。 */
static void copy_ocr_result(const char *text, const char *error)
{
    if (!text) {
        if (error) captured(NULL, error);
        return;
    }

    /* 后台通过标准输出的 EOF 判断界面退出，不能让 xclip 继承这条管道。 */
    GSubprocessFlags flags = G_SUBPROCESS_FLAGS_STDIN_PIPE | G_SUBPROCESS_FLAGS_STDOUT_SILENCE |
                             G_SUBPROCESS_FLAGS_STDERR_SILENCE;
    g_autoptr(GError) failure = NULL;
    g_autoptr(GSubprocess) clipboard = g_subprocess_new(flags, &failure, "xclip", "-selection", "clipboard", "-in", NULL);
    if (!clipboard || !g_subprocess_communicate_utf8(clipboard, text, NULL, NULL, NULL, &failure) ||
        !g_subprocess_get_successful(clipboard)) {
        log_event("clipboard.error", failure ? g_quark_to_string(failure->domain) : "xclip");
        show_input();
        show_status("无法复制识别文字，请检查 xclip。");
    }
}

/* 仅去除换行符，保留空格、译文和当前状态。 */
static void remove_line_breaks(void)
{
    g_autofree char *text = buffer_text(input);
    char *write = text;
    const char *read = text;
    while (*read) {
        gunichar c = g_utf8_get_char(read);
        /* 原地压缩时写入多字节字符可能覆盖当前位置，必须先移动读指针。 */
        read = g_utf8_next_char(read);
        if (c != '\r' && c != '\n' && c != '\f' && c != 0x85 && c != 0x2028 && c != 0x2029)
            write += g_unichar_to_utf8(c, write);
    }
    *write = 0;
    replace_text(input, text);
}

/* 手动粘贴只填充输入框，等待用户明确提交。 */
static void on_pasted(GtkClipboard *clipboard, const char *text, gpointer data)
{
    if (text && *text) replace_text(input, text);
    else show_status("剪贴板中没有文字。");
}

/* 手动粘贴使用 CLIPBOARD，全局取词另读 PRIMARY。 */
static void paste(void)
{
    gtk_clipboard_request_text(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD), on_pasted, NULL);
}

/* 允许复制手动停止后保留下来的部分译文。 */
static void copy_translation(void)
{
    g_autofree char *text = buffer_text(output);
    if (!*text) {
        show_status("没有可复制的译文。");
        return;
    }
    gtk_clipboard_set_text(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD), text, -1);
    show_status("译文已复制。");
}

/* 方向和置顶只更新对应偏好，保存失败时提示用户。 */
static void save_preference(const char *key, json_object *value)
{
    json_object_object_add(settings, key, value);
    g_autoptr(GError) error = NULL;
    if (!settings_save(settings, &error)) {
        log_event("settings.error", g_quark_to_string(error->domain));
        show_status(error->message);
    }
}

/* 置顶立即生效，隐藏窗口时仍可在下次唤起恢复。 */
static void pin_changed(GtkToggleButton *button, gpointer data)
{
    gboolean active = gtk_toggle_button_get_active(button);
    gtk_window_set_keep_above(GTK_WINDOW(window), active);
    save_preference("IsPinned", json_object_new_boolean(active));
}

/* 文字下拉菜单只需常用字形，避免为箭头加载整套 SVG 渲染库。 */
static void direction_label(int index)
{
    g_autofree char *label = g_strconcat(directions[index], "  ▾", NULL);
    gtk_button_set_label(GTK_BUTTON(direction), label);
}

/* 切换方向等待下一次提交才重新翻译。 */
static void direction_changed(GtkMenuItem *item, gpointer data)
{
    int index = GPOINTER_TO_INT(data);
    direction_label(index);
    save_preference("Direction", json_object_new_int(index));
}

/* 单独保持设置对话框引用，避免重复弹窗和误判失焦。 */
static void open_settings(void)
{
    if (!dialog) {
        dialog = settings_dialog(GTK_WINDOW(window), &settings);
        g_signal_connect(dialog, "destroy", G_CALLBACK(gtk_widget_destroyed), &dialog);
    }
    present(dialog);
}

/* 热键、按钮和托盘都从同一处进入截图流程。 */
static void take_screenshot(void)
{
    dispatch("screenshot");
}

/* 提示只覆盖空输入框，不参与选区、复制和翻译请求。 */
static void update_placeholder(GtkTextBuffer *buffer, gpointer data)
{
    gtk_widget_set_visible(data, gtk_text_buffer_get_char_count(buffer) == 0);
}

/* 两区独立滚动，额外留给译文的高度不随输出长度变化。 */
static GtkWidget *text_area(GtkWidget *box, GtkWidget *label, gboolean editable)
{
    GtkWidget *overlay = gtk_overlay_new();
    gtk_box_pack_start(GTK_BOX(box), overlay, TRUE, TRUE, 0);
    GtkWidget *scroll = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_min_content_height(GTK_SCROLLED_WINDOW(scroll), editable ? 76 : 124);
    gtk_container_add(GTK_CONTAINER(overlay), scroll);
    GtkWidget *view = gtk_text_view_new();
    gtk_text_view_set_editable(GTK_TEXT_VIEW(view), editable);
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(view), GTK_WRAP_WORD_CHAR);
    gtk_text_view_set_pixels_below_lines(GTK_TEXT_VIEW(view), 4);
    gtk_text_view_set_pixels_inside_wrap(GTK_TEXT_VIEW(view), 4);
    gtk_text_view_set_left_margin(GTK_TEXT_VIEW(view), 8);
    gtk_text_view_set_right_margin(GTK_TEXT_VIEW(view), 8);
    gtk_text_view_set_top_margin(GTK_TEXT_VIEW(view), 5);
    gtk_container_add(GTK_CONTAINER(scroll), view);
    gtk_label_set_mnemonic_widget(GTK_LABEL(label), view);
    if (editable) {
        GtkWidget *hint = gtk_label_new("在此输入或粘贴文字…");
        gtk_widget_set_name(hint, "placeholder");
        gtk_widget_set_halign(hint, GTK_ALIGN_START);
        gtk_widget_set_valign(hint, GTK_ALIGN_START);
        gtk_widget_set_no_show_all(hint, TRUE);
        gtk_overlay_add_overlay(GTK_OVERLAY(overlay), hint);
        gtk_overlay_set_overlay_pass_through(GTK_OVERLAY(overlay), hint, TRUE);
        GtkTextBuffer *buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(view));
        g_signal_connect(buffer, "changed", G_CALLBACK(update_placeholder), hint);
        update_placeholder(buffer, hint);
    }
    return view;
}

/* 保持工具栏操作为原生按钮，复用热键对应的处理函数。 */
static GtkWidget *action_button(const char *label, GCallback action)
{
    GtkWidget *button = gtk_button_new_with_label(label);
    g_signal_connect_swapped(button, "clicked", action, NULL);
    return button;
}

/* 由 GTK 标题栏接管拖动，避免系统标题与应用名占用两行。 */
static void build_header(void)
{
    GtkWidget *bar = gtk_header_bar_new();
    gtk_header_bar_set_has_subtitle(GTK_HEADER_BAR(bar), FALSE);
    gtk_header_bar_set_custom_title(GTK_HEADER_BAR(bar), gtk_label_new(NULL));
    gtk_window_set_titlebar(GTK_WINDOW(window), bar);

    g_autofree char *path = program_path("Assets/shiyi.png");
    g_autoptr(GError) error = NULL;
    if (!gtk_window_set_icon_from_file(GTK_WINDOW(window), path, &error))
        g_warning("加载拾译图标失败：%s", error->message);
    g_autoptr(GFile) file = g_file_new_for_path(path);
    g_autoptr(GIcon) icon = g_file_icon_new(file);
    GtkWidget *logo = gtk_image_new_from_gicon(icon, GTK_ICON_SIZE_LARGE_TOOLBAR);
    gtk_image_set_pixel_size(GTK_IMAGE(logo), 32);
    gtk_header_bar_pack_start(GTK_HEADER_BAR(bar), logo);
    GtkWidget *title = gtk_label_new("拾译");
    gtk_widget_set_name(title, "brand");
    gtk_header_bar_pack_start(GTK_HEADER_BAR(bar), title);
    gtk_header_bar_pack_start(GTK_HEADER_BAR(bar), gtk_label_new("Shiyi"));

    GtkWidget *close = action_button("×", G_CALLBACK(hide_window));
    gtk_widget_set_name(close, "close");
    gtk_widget_set_tooltip_text(close, "收起窗口 (Esc)");
    atk_object_set_name(gtk_widget_get_accessible(close), "收起窗口");
    gtk_header_bar_pack_end(GTK_HEADER_BAR(bar), close);
    gtk_header_bar_pack_end(GTK_HEADER_BAR(bar), action_button("设置", G_CALLBACK(open_settings)));
    pin = gtk_toggle_button_new_with_label("置顶");
    gtk_header_bar_pack_end(GTK_HEADER_BAR(bar), pin);
    gboolean pinned = json_object_get_boolean(json_object_object_get(settings, "IsPinned"));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(pin), pinned);
    gtk_window_set_keep_above(GTK_WINDOW(window), pinned);
    g_signal_connect(pin, "toggled", G_CALLBACK(pin_changed), NULL);
}

/* 方向选择紧邻原文，截图和手动翻译使用相同的目标语言。 */
static void build_source(GtkWidget *box)
{
    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 0);
    GtkWidget *label = gtk_label_new("原文");
    gtk_widget_set_name(label, "section");
    gtk_widget_set_valign(label, GTK_ALIGN_CENTER);
    gtk_box_pack_start(GTK_BOX(row), label, FALSE, FALSE, 0);
    direction = gtk_menu_button_new();
    gtk_widget_set_name(direction, "direction");
    gtk_widget_set_tooltip_text(direction, "翻译方向");
    GtkWidget *menu = gtk_menu_new();
    for (size_t i = 0; i < G_N_ELEMENTS(directions); i++) {
        GtkWidget *item = gtk_menu_item_new_with_label(directions[i]);
        g_signal_connect(item, "activate", G_CALLBACK(direction_changed), GINT_TO_POINTER(i));
        gtk_menu_shell_append(GTK_MENU_SHELL(menu), item);
    }
    gtk_widget_show_all(menu);
    gtk_menu_button_set_popup(GTK_MENU_BUTTON(direction), menu);
    direction_label(json_object_get_int(json_object_object_get(settings, "Direction")));
    gtk_box_pack_end(GTK_BOX(row), direction, FALSE, FALSE, 0);
    input = text_area(box, label, TRUE);

    row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_name(row, "actions");
    gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), action_button("截图翻译", G_CALLBACK(take_screenshot)), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), action_button("粘贴", G_CALLBACK(paste)), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), action_button("去换行", G_CALLBACK(remove_line_breaks)), FALSE, FALSE, 0);
    submit = action_button("翻译", G_CALLBACK(submit_clicked));
    gtk_widget_set_tooltip_text(submit, "Ctrl+Enter 翻译或停止");
    gtk_style_context_add_class(gtk_widget_get_style_context(submit), "primary");
    gtk_box_pack_end(GTK_BOX(row), submit, FALSE, FALSE, 0);
}

/* 状态和复制操作都留在译文上方，长文滚动时仍可操作。 */
static void build_result(GtkWidget *box)
{
    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 0);
    GtkWidget *label = gtk_label_new("译文");
    gtk_widget_set_name(label, "section");
    gtk_widget_set_valign(label, GTK_ALIGN_CENTER);
    gtk_box_pack_start(GTK_BOX(row), label, FALSE, FALSE, 0);
    status = gtk_label_new(NULL);
    gtk_widget_set_name(status, "status");
    gtk_label_set_xalign(GTK_LABEL(status), 0);
    gtk_label_set_line_wrap(GTK_LABEL(status), TRUE);
    gtk_label_set_line_wrap_mode(GTK_LABEL(status), PANGO_WRAP_WORD_CHAR);
    gtk_box_pack_start(GTK_BOX(row), status, TRUE, TRUE, 0);
    GtkWidget *copy = action_button("复制", G_CALLBACK(copy_translation));
    gtk_widget_set_tooltip_text(copy, "复制译文");
    gtk_box_pack_end(GTK_BOX(row), copy, FALSE, FALSE, 0);
    output = text_area(box, label, FALSE);
    show_status(*json_text(settings, "ApiKey") ? "Ctrl+Enter 翻译 · Esc 收起" : "在设置中填写 API Key 即可翻译");
}

/* 两个文本区共享一块可缩放的浮窗，样式和图标仅在界面进程加载。 */
static void build_window(void)
{
    g_autoptr(GtkCssProvider) style = gtk_css_provider_new();
    g_autofree char *path = program_path("Assets/shiyi.css");
    g_autoptr(GError) error = NULL;
    if (!gtk_css_provider_load_from_path(style, path, &error))
        g_warning("加载拾译样式失败：%s", error->message);
    gtk_style_context_add_provider_for_screen(gdk_screen_get_default(), GTK_STYLE_PROVIDER(style),
                                              GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_widget_set_name(window, "shiyi");
    gtk_window_set_title(GTK_WINDOW(window), "拾译");
    gtk_window_set_position(GTK_WINDOW(window), GTK_WIN_POS_CENTER);
    gtk_window_set_default_size(GTK_WINDOW(window), 560, 520);
    gtk_widget_set_size_request(window, 440, 400);
    build_header();
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_container_add(GTK_CONTAINER(window), box);
    GtkWidget *source = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_widget_set_name(source, "source");
    gtk_box_pack_start(GTK_BOX(box), source, TRUE, TRUE, 0);
    build_source(source);
    GtkWidget *result = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_widget_set_name(result, "result");
    gtk_box_pack_start(GTK_BOX(box), result, TRUE, TRUE, 0);
    build_result(result);
    g_signal_connect(window, "map-event", G_CALLBACK(center_on_map), NULL);
    g_signal_connect(window, "key-press-event", G_CALLBACK(on_key), NULL);
    g_signal_connect(window, "notify::is-active", G_CALLBACK(active_changed), NULL);
    g_signal_connect_swapped(window, "delete-event", G_CALLBACK(hide_window), NULL);
}

/* 后台首次唤醒和界面存活期间的快捷键共用一个命令入口。 */
static void dispatch(const char *command)
{
    if (!settings) {
        present(window);
        return;
    }
    if (g_str_equal(command, "autostart")) {
        g_autoptr(GError) error = NULL;
        if (!autostart_set(!autostart_enabled(), &error)) {
            show_status(error->message);
            show_input();
        }
        report_autostart();
        return;
    }
    if (capturing()) return;
    if (dialog) {
        present(dialog);
        return;
    }
    gboolean copy_only = g_str_equal(command, "ocr-copy");
    if (g_str_equal(command, "input")) show_input();
    else if (g_str_equal(command, "settings")) {
        show_input();
        open_settings();
    } else if (g_str_equal(command, "selection")) capture_text(FALSE, captured);
    else if (copy_only || g_str_equal(command, "screenshot")) {
        hide_window();
        capture_text(TRUE, copy_only ? copy_ocr_result : captured);
    }
}

/* 托盘退出或管道 EOF 都要结束界面，避免后台消失后遗留窗口。 */
static void on_command(GObject *source, GAsyncResult *result, gpointer data)
{
    GDataInputStream *commands = G_DATA_INPUT_STREAM(source);
    g_autoptr(GError) error = NULL;
    g_autofree char *line = g_data_input_stream_read_line_finish(commands, result, NULL, &error);
    if (error) g_warning("读取后台命令失败：%s", error->message);
    if (!line || g_str_equal(line, "quit")) {
        gtk_main_quit();
        return;
    }
    dispatch(line);
    g_data_input_stream_read_line_async(commands, G_PRIORITY_DEFAULT, NULL, on_command, NULL);
}

/* 首行由同一运行包生成，内容只在后台进程存活期间保留。 */
static void initialize(const char *snapshot)
{
    g_autoptr(GError) error = NULL;
    settings = settings_load(&error);
    if (!settings) {
        log_event("startup.error", "settings");
        window = gtk_message_dialog_new(NULL, GTK_DIALOG_MODAL, GTK_MESSAGE_ERROR, GTK_BUTTONS_CLOSE,
                                        "无法读取配置，原文件已保留。\n%s", error->message);
        gtk_window_set_title(GTK_WINDOW(window), "拾译 启动失败");
        g_signal_connect(window, "response", G_CALLBACK(gtk_main_quit), NULL);
        return;
    }
    build_window();
    if (snapshot && *snapshot) {
        g_autoptr(json_object) session = json_tokener_parse(snapshot);
        replace_text(input, json_text(session, "Input"));
        replace_text(output, json_text(session, "Output"));
        show_status(json_text(session, "Status"));
    }
    if (!hotkeys_open(dispatch, &error) || !hotkeys_apply(settings, &error))
        show_status(error->message);
    log_event("application.start", "x11");
}

/* GTK 和网络运行库只加载到按需创建的界面进程。 */
int main(int argc, char **argv)
{
    g_set_prgname("shiyi");
    g_set_application_name("拾译");
    setvbuf(stdout, NULL, _IOLBF, 0);
    gtk_init(&argc, &argv);
    g_autoptr(GInputStream) pipe = g_unix_input_stream_new(0, FALSE);
    g_autoptr(GDataInputStream) commands = g_data_input_stream_new(pipe);
    g_autofree char *snapshot = g_data_input_stream_read_line(commands, NULL, NULL, NULL);
    if (!snapshot) return 1;
    initialize(snapshot);
    g_data_input_stream_read_line_async(commands, G_PRIORITY_DEFAULT, NULL, on_command, NULL);
    gtk_main();
    cancel_capture();
    stop_translation();
    hotkeys_release();
    json_object_put(settings);
    log_event("application.exit", "normal");
    return 0;
}
