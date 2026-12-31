#include "ui.h"
#include "hotkeys.h"
#include "translation.h"
#include "capture.h"
#include <gdk/gdkx.h>
#include <gio/gunixinputstream.h>
#include <stdio.h>
#include <string.h>

static GtkWidget *window, *dialog, *welcome, *welcome_hint, *dismiss;
static GtkWidget *input, *output, *status, *submit, *pin, *direction;
static json_object *settings;
static guint idle_timer;
static GtkWidget *clipboard_window;
static GdkMonitor *target_monitor;
static guint focus_timer;
static gint64 focus_deadline;
static gboolean had_focus;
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
    if (capturing() || translating() || dialog || focus_timer) return G_SOURCE_CONTINUE;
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
    if (!clipboard_window) g_clear_handle_id(&focus_timer, g_source_remove);
    gtk_widget_hide(window);
    had_focus = FALSE;
    if (!idle_timer) idle_timer = g_timeout_add(300000, release_if_idle, NULL);
    return TRUE;
}

/* X11 使用服务器时间戳，Wayland 由合成器决定是否允许激活窗口。 */
static void present(GtkWidget *widget)
{
    gtk_widget_show_all(widget);
    if (is_wayland_session()) gtk_window_present(GTK_WINDOW(widget));
    else gtk_window_present_with_time(GTK_WINDOW(widget), gdk_x11_get_server_time(gtk_widget_get_window(widget)));
}

/* 无按键坐标的命令和目标屏断开后的结果都跟随当前指针。 */
static GdkMonitor *pointer_monitor(void)
{
    GdkDisplay *display = gtk_widget_get_display(window);
    GdkSeat *seat = gdk_display_get_default_seat(display);
    int x, y;
    gdk_device_get_position(gdk_seat_get_pointer(seat), NULL, &x, &y);
    return gdk_display_get_monitor_at_point(display, x, y);
}

/* 显示器由 GDK 持有。保留设备而非屏幕编号，切换主屏或重新排序时仍能回到原屏。 */
static void monitor_removed(GdkDisplay *display, GdkMonitor *monitor, gpointer data)
{
    if (monitor == target_monitor) target_monitor = NULL;
}

/* GTK 窗口尺寸不含自绘标题栏。将它计入可见高度，排除四周的透明阴影。 */
static gboolean center_on_map(GtkWidget *widget, GdkEvent *event, gpointer data)
{
    GdkMonitor *monitor = target_monitor ? target_monitor : pointer_monitor();
    if (!monitor) return FALSE;
    GdkRectangle area, workarea;
    int width, height;
    gdk_monitor_get_geometry(monitor, &area);
    gdk_monitor_get_workarea(monitor, &workarea);
    gtk_window_get_size(GTK_WINDOW(widget), &width, &height);
    int title_height = gtk_widget_get_allocated_height(gtk_window_get_titlebar(GTK_WINDOW(widget)));
    height += title_height;
    /* 从大屏唤回小屏时，只在放不下时收缩浮窗，给桌面面板留出空间。 */
    if (width > workarea.width || height > workarea.height) {
        area = workarea;
        width = MIN(width, area.width);
        height = MIN(height, area.height);
        gtk_window_resize(GTK_WINDOW(widget), width, height - title_height);
    }
    gtk_window_move(GTK_WINDOW(widget), area.x + (area.width - width) / 2,
                    area.y + (area.height - height) / 2);
    return FALSE;
}

/* 无论从哪个入口唤起，原文框都能直接接收键盘输入。 */
static void show_input(void)
{
    g_clear_handle_id(&idle_timer, g_source_remove);
    /* 置顶浮窗再次被快捷键唤起时不会重新触发 map。 */
    if (!is_wayland_session() && gtk_widget_get_mapped(window)) center_on_map(window, NULL, NULL);
    present(window);
    gtk_widget_grab_focus(input);
}

/* 拖动时 GNOME 会暂时抓取键盘，按各自桌面保留的窗口激活状态判断是否真的离开。 */
static gboolean hide_if_inactive(gpointer data)
{
    if (!gtk_widget_get_visible(window) || gtk_window_is_active(GTK_WINDOW(window)) ||
        dialog || gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(pin)) ||
        gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(direction))) return G_SOURCE_REMOVE;

    GdkWindow *toplevel = gtk_widget_get_window(window);
    if (is_wayland_session()) {
        if (had_focus && !(gdk_window_get_state(toplevel) & GDK_WINDOW_STATE_FOCUSED)) hide_window();
        return G_SOURCE_REMOVE;
    }
    Window focus;
    int revert;
    XGetInputFocus(GDK_WINDOW_XDISPLAY(toplevel), &focus, &revert);
    if (focus != GDK_WINDOW_XID(toplevel)) hide_window();
    return G_SOURCE_REMOVE;
}

/* 只监听顶层窗口的激活状态，切换文本框不会收起浮窗。 */
static void active_changed(GObject *widget, GParamSpec *spec, gpointer data)
{
    if (gtk_window_is_active(GTK_WINDOW(window))) had_focus = TRUE;
    else g_idle_add(hide_if_inactive, NULL);
}

/* Wayland 的键盘离开和窗口失活可能分开发送，等桌面确认失活后再检查一次。 */
static gboolean window_state_changed(GtkWidget *widget, GdkEventWindowState *event, gpointer data)
{
    if ((event->changed_mask & GDK_WINDOW_STATE_FOCUSED) && !(event->new_window_state & GDK_WINDOW_STATE_FOCUSED))
        g_idle_add(hide_if_inactive, NULL);
    return FALSE;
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
    show_status(uses_microsoft(settings) ? "正在使用微软翻译…" : "正在翻译…");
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

/* 试用只回填可编辑的原文。取消时回到原窗口，保留已有内容和剪贴板。 */
static void preview_ocr_result(const char *text, const char *error)
{
    if (error) {
        captured(NULL, error);
        return;
    }
    show_input();
    if (text) replace_text(input, text);
    show_status(text ? "识别完成，可编辑后复制原文。" : "已取消截图。");
}

/* Wayland 上手动复制时窗口已有焦点。X11 仍由 xclip 在界面退出后持有文字。 */
static gboolean copy_source_text(const char *text)
{
    if (is_wayland_session()) {
        gtk_clipboard_set_text(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD), text, -1);
        return TRUE;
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
        show_status("无法复制原文，请检查 xclip。");
        return FALSE;
    }
    return TRUE;
}

/* Wayland 只请求 PRIMARY，不把用户先前复制的内容作为缺失选区的替代。 */
static void selection_received(GtkClipboard *clipboard, const char *text, gpointer data)
{
    if (!gtk_widget_get_visible(window)) return;
    if (!text || !text[strspn(text, " \t\r\n")]) {
        show_status("未获取到选中文字，请手动粘贴。");
        return;
    }
    replace_text(input, text);
    start_translation();
}

/* GNOME 会拒绝未聚焦客户端的剪贴板操作。等到焦点生效，超时则让用户手动操作。 */
static gboolean clipboard_ready(gpointer data)
{
    const char *text = data;
    GtkWidget *target = text ? clipboard_window : window;
    gboolean active = gtk_window_is_active(GTK_WINDOW(target));
    if (!active && g_get_monotonic_time() < focus_deadline) return G_SOURCE_CONTINUE;
    focus_timer = 0;
    if (text) {
        if (active) copy_source_text(text);
        gtk_widget_destroy(clipboard_window);
        clipboard_window = NULL;
        if (!active) {
            log_event("clipboard.error", "wayland focus");
            show_input();
            replace_text(input, text);
            show_status("自动复制受限，请点击「复制原文」。");
        }
    } else if (active) {
        gtk_clipboard_request_text(gtk_clipboard_get(GDK_SELECTION_PRIMARY), selection_received, NULL);
    } else show_status("未获取到选中文字，请手动粘贴。");
    return G_SOURCE_REMOVE;
}

/* 只在用户主动请求纯 OCR 时短暂映射透明窗口，避免显示或覆盖原来的翻译会话。 */
static void wayland_clipboard(const char *ocr_text)
{
    if (ocr_text) {
        clipboard_window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
        gtk_window_set_decorated(GTK_WINDOW(clipboard_window), FALSE);
        gtk_window_set_default_size(GTK_WINDOW(clipboard_window), 1, 1);
        gtk_widget_set_opacity(clipboard_window, 0);
        present(clipboard_window);
    } else show_input();
    focus_deadline = g_get_monotonic_time() + 1500 * G_TIME_SPAN_MILLISECOND;
    focus_timer = g_timeout_add_full(G_PRIORITY_DEFAULT, 40, clipboard_ready, g_strdup(ocr_text), g_free);
}

/* 全局纯 OCR 只复制识别结果，绝不进入翻译流程。 */
static void copy_ocr_result(const char *text, const char *error)
{
    if (error) captured(NULL, error);
    else if (text && is_wayland_session()) wayland_clipboard(text);
    else if (text) copy_source_text(text);
}

/* 复制编辑后的完整原文，不从上一次 OCR 结果读取。 */
static void copy_source(void)
{
    g_autofree char *text = buffer_text(input);
    if (!*text) show_status("没有可复制的原文。");
    else if (copy_source_text(text)) show_status("原文已复制。");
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

/* Wayland 只控制失焦隐藏，沿用同一项用户偏好。 */
static void pin_changed(GtkToggleButton *button, gpointer data)
{
    gboolean active = gtk_toggle_button_get_active(button);
    if (!is_wayland_session()) gtk_window_set_keep_above(GTK_WINDOW(window), active);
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

/* 关闭微软提示不影响模型服务缺少密钥时的配置入口。 */
static void update_welcome(void)
{
    gboolean is_microsoft = uses_microsoft(settings);
    const char *key = json_text(settings, "ApiKey");
    gboolean dismissed = json_object_get_boolean(json_object_object_get(settings, "MicrosoftGuideDismissed"));
    gtk_label_set_text(GTK_LABEL(welcome_hint), is_microsoft ? "翻译会将文字发送给微软" : "本地识别无需密钥");
    gtk_widget_set_visible(dismiss, is_microsoft);
    gtk_widget_set_visible(welcome, is_microsoft ? !dismissed : key[strspn(key, " \t\r\n")] == '\0');
}

/* 只记录用户主动关闭的操作，试用 OCR 和正常翻译不会自动收起提示。 */
static void dismiss_welcome(void)
{
    save_preference("MicrosoftGuideDismissed", json_object_new_boolean(TRUE));
    update_welcome();
}

/* Wayland 的默认窗口装饰会为关闭图标加载 SVG 库。对话框已有取消按钮和 Esc。 */
static void track_dialog(void)
{
    if (is_wayland_session()) {
        GtkWidget *bar = gtk_header_bar_new();
        gtk_header_bar_set_has_subtitle(GTK_HEADER_BAR(bar), FALSE);
        gtk_header_bar_set_custom_title(GTK_HEADER_BAR(bar), gtk_label_new(gtk_window_get_title(GTK_WINDOW(dialog))));
        gtk_window_set_titlebar(GTK_WINDOW(dialog), bar);
    }
    g_signal_connect(dialog, "destroy", G_CALLBACK(gtk_widget_destroyed), &dialog);
}

/* 单独保持设置对话框引用，避免重复弹窗和误判失焦。 */
static void open_settings(void)
{
    if (!dialog) {
        dialog = settings_dialog(GTK_WINDOW(window), &settings);
        track_dialog();
        g_signal_connect_swapped(dialog, "destroy", G_CALLBACK(update_welcome), NULL);
    }
    present(dialog);
}

/* 只有明确继续后才记住提示。首次从快捷键进入再取消时，也启动空闲回收。 */
static void screenshot_notice_response(GtkDialog *notice, int response, gpointer data)
{
    CaptureResult complete = data;
    gtk_widget_destroy(GTK_WIDGET(notice));
    if (response != GTK_RESPONSE_ACCEPT) {
        if (!gtk_widget_get_visible(window)) hide_window();
        return;
    }
    save_preference("WaylandScreenshotNoticeSeen", json_object_new_boolean(TRUE));
    hide_window();
    capture_text(CAPTURE_AFTER_HIDE, NULL, complete);
}

/* 三种入口共享首次提示，避免第一次截图后用户才发现系统留存了图片。 */
static void start_screenshot(CaptureResult complete)
{
    if (is_wayland_session() &&
        !json_object_get_boolean(json_object_object_get(settings, "WaylandScreenshotNoticeSeen"))) {
        dialog = gtk_dialog_new_with_buttons("拾译 · 首次使用 Wayland 截图", GTK_WINDOW(window),
            GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT, "取消", GTK_RESPONSE_CANCEL,
            "继续截图", GTK_RESPONSE_ACCEPT, NULL);
        GtkWidget *description = gtk_label_new(
            "在系统截图界面框选文字，按 Enter 确认，Esc 取消。\n\n"
            "GNOME 会保存截图并将图片写入剪贴板。\n"
            "拾译在本机识别，只有翻译时才发送文字。");
        GtkWidget *content = gtk_dialog_get_content_area(GTK_DIALOG(dialog));
        gtk_container_set_border_width(GTK_CONTAINER(content), 16);
        gtk_box_set_spacing(GTK_BOX(content), 16);
        gtk_container_add(GTK_CONTAINER(content), description);
        gtk_dialog_set_default_response(GTK_DIALOG(dialog), GTK_RESPONSE_ACCEPT);
        track_dialog();
        g_signal_connect(dialog, "response", G_CALLBACK(screenshot_notice_response), complete);
        present(dialog);
        return;
    }
    gboolean was_visible = gtk_widget_get_visible(window);
    hide_window();
    capture_text(was_visible ? CAPTURE_AFTER_HIDE : CAPTURE_SCREEN, target_monitor, complete);
}

/* 两个窗口按钮都取浮窗占据面积最大的屏幕，隐藏动画期间不再跟随指针。 */
static void screenshot_from_window(CaptureResult complete)
{
    if (capturing() || focus_timer) return;
    if (!is_wayland_session())
        target_monitor = gdk_display_get_monitor_at_window(gtk_widget_get_display(window), gtk_widget_get_window(window));
    start_screenshot(complete);
}

/* 按钮从浮窗所在屏取图，与快捷键的指针选屏分开。 */
static void take_screenshot(void)
{
    screenshot_from_window(captured);
}

/* 试用与截图翻译共用框选和识别，完成后不调用翻译接口。 */
static void try_ocr(void)
{
    screenshot_from_window(preview_ocr_result);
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
    pin = gtk_toggle_button_new_with_label(is_wayland_session() ? "保持显示" : "置顶");
    gtk_header_bar_pack_end(GTK_HEADER_BAR(bar), pin);
    gboolean pinned = json_object_get_boolean(json_object_object_get(settings, "IsPinned"));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(pin), pinned);
    if (!is_wayland_session()) gtk_window_set_keep_above(GTK_WINDOW(window), pinned);
    g_signal_connect(pin, "toggled", G_CALLBACK(pin_changed), NULL);
}

/* 唤起窗口时会调用 show_all，不能让它重新展开已收起的引导条。 */
static void build_welcome(GtkWidget *box)
{
    welcome = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_name(welcome, "welcome");
    gtk_box_pack_start(GTK_BOX(box), welcome, FALSE, FALSE, 0);
    welcome_hint = gtk_label_new(NULL);
    gtk_label_set_xalign(GTK_LABEL(welcome_hint), 0);
    gtk_label_set_line_wrap(GTK_LABEL(welcome_hint), TRUE);
    gtk_box_pack_start(GTK_BOX(welcome), welcome_hint, TRUE, TRUE, 0);
    GtkWidget *trial = action_button("试试截图识别", G_CALLBACK(try_ocr));
    gtk_style_context_add_class(gtk_widget_get_style_context(trial), "primary");
    gtk_box_pack_start(GTK_BOX(welcome), trial, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(welcome), action_button("配置翻译", G_CALLBACK(open_settings)), FALSE, FALSE, 0);
    dismiss = action_button("×", G_CALLBACK(dismiss_welcome));
    gtk_widget_set_tooltip_text(dismiss, "不再显示微软翻译提示");
    gtk_box_pack_start(GTK_BOX(welcome), dismiss, FALSE, FALSE, 0);
    gtk_widget_show_all(welcome);
    gtk_widget_set_no_show_all(welcome, TRUE);
    update_welcome();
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
    gtk_box_pack_start(GTK_BOX(row), action_button("复制原文", G_CALLBACK(copy_source)), FALSE, FALSE, 0);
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
    show_status("Ctrl+Enter 翻译 · Esc 收起");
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
    if (!is_wayland_session()) gtk_window_set_position(GTK_WINDOW(window), GTK_WIN_POS_CENTER);
    gtk_window_set_default_size(GTK_WINDOW(window), 560, 520);
    gtk_widget_set_size_request(window, 440, 400);
    build_header();
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_container_add(GTK_CONTAINER(window), box);
    build_welcome(box);
    GtkWidget *source = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_widget_set_name(source, "source");
    gtk_box_pack_start(GTK_BOX(box), source, TRUE, TRUE, 0);
    build_source(source);
    GtkWidget *result = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_widget_set_name(result, "result");
    gtk_box_pack_start(GTK_BOX(box), result, TRUE, TRUE, 0);
    build_result(result);
    if (is_wayland_session()) g_signal_connect(window, "window-state-event", G_CALLBACK(window_state_changed), NULL);
    else {
        g_signal_connect(window, "map-event", G_CALLBACK(center_on_map), NULL);
        g_signal_connect(gtk_widget_get_display(window), "monitor-removed", G_CALLBACK(monitor_removed), NULL);
    }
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
    if (capturing() || focus_timer) return;
    if (dialog) {
        present(dialog);
        return;
    }
    /* X11 热键附带物理像素坐标，GDK 按逻辑坐标查找屏幕。普通命令不带坐标。 */
    char action[16];
    if (!is_wayland_session()) {
        int x, y;
        if (sscanf(command, "%15s %d %d", action, &x, &y) == 3) {
            int scale = gdk_window_get_scale_factor(gdk_get_default_root_window());
            target_monitor = gdk_display_get_monitor_at_point(gtk_widget_get_display(window), x / scale, y / scale);
            command = action;
        } else target_monitor = pointer_monitor();
    }
    gboolean copy_only = g_str_equal(command, "ocr-copy");
    if (g_str_equal(command, "input")) show_input();
    else if (g_str_equal(command, "settings")) {
        show_input();
        open_settings();
    } else if (g_str_equal(command, "selection")) {
        if (is_wayland_session()) wayland_clipboard(NULL);
        else capture_text(CAPTURE_SELECTION, NULL, captured);
    } else if (copy_only || g_str_equal(command, "screenshot"))
        start_screenshot(copy_only ? copy_ocr_result : captured);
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
    log_event("application.start", is_wayland_session() ? "wayland" : "x11");
}

/* GTK 和网络运行库只加载到按需创建的界面进程。 */
int main(int argc, char **argv)
{
    g_set_prgname("shiyi");
    g_set_application_name("拾译");
    setvbuf(stdout, NULL, _IOLBF, 0);
    gdk_set_allowed_backends(is_wayland_session() ? "wayland" : "x11");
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
