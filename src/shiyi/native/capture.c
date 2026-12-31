#include "capture.h"
#include "settings.h"
#include <gdk/gdkx.h>
#include <cairo-xlib.h>
#include <stdlib.h>
#include <string.h>

static CaptureResult completed;
static GSubprocess *tool;
static guint timeout;
static gboolean screenshot;
static GtkWidget *overlay;
static GdkRectangle monitor_area;
static guint pending_overlay;
static gulong layout_handler;
static cairo_surface_t *snapshot, *backdrop;
static Pixmap pixels, backdrop_pixels;
static int scale;
static int width, height;
static int start_x, start_y;
static gboolean dragging;
static GdkRectangle selection;
static GDBusConnection *portal;
static guint response_id;
static const char portal_name[] = "org.freedesktop.portal.Desktop";

/* 回调可能立即显示窗口，须先解除截图期间的唤起限制。 */
static void finish(const char *text, const char *error)
{
    CaptureResult callback = completed;
    completed = NULL;
    callback(text, error);
}

/* 超时和托盘退出都结束当前任务拥有的外部程序。 */
void cancel_capture(void)
{
    if (tool) g_subprocess_force_exit(tool);
}

/* 框选期间和 OCR 运行期间共用一个忙碌状态。 */
gboolean capturing(void)
{
    return completed != NULL;
}

/* 取词仅等三秒，OCR 最长九十秒。 */
static gboolean expire_tool(gpointer data)
{
    timeout = 0;
    cancel_capture();
    return G_SOURCE_REMOVE;
}

/* 只把有效的 UTF-8 文字交给翻译或复制操作，错误输出不参与处理。 */
static void on_text(GObject *source, GAsyncResult *result, gpointer data)
{
    g_autoptr(GBytes) output = NULL;
    g_autoptr(GError) error = NULL;
    gboolean success = g_subprocess_communicate_finish(tool, result, &output, NULL, &error)
                       && g_subprocess_get_successful(tool);
    g_clear_object(&tool);
    if (!timeout) {
        finish(NULL, "取词或截图超时，请重试。");
        return;
    }
    g_clear_handle_id(&timeout, g_source_remove);
    if (!success || !g_bytes_get_size(output)) {
        finish(NULL, screenshot ? "选区中没有识别到文字，请选择清晰的中英文文本。" :
                                  "没有有效的选中文字，请选中文字或手动粘贴。");
        return;
    }
    g_autofree char *text = g_strndup(g_bytes_get_data(output, NULL), g_bytes_get_size(output));
    if (screenshot) g_strstrip(text);
    if (!g_utf8_validate(text, -1, NULL) || !text[strspn(text, " \r\n\t")]) {
        finish(NULL, "未获取到有效的文本。");
        return;
    }
    finish(text, NULL);
}

/* 截图只将 PNG 经管道送给 Tesseract，X11 取词只读 PRIMARY。 */
static void run_tool(GBytes *image)
{
    g_autoptr(GError) error = NULL;
    GSubprocessFlags flags = G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_SILENCE;
    if (screenshot)
        tool = g_subprocess_new(flags | G_SUBPROCESS_FLAGS_STDIN_PIPE, &error,
                                "tesseract", "stdin", "stdout", "-l", "eng+chi_sim+chi_tra", NULL);
    else
        tool = g_subprocess_new(flags, &error, "xclip", "-selection", "primary", "-out", NULL);
    if (!tool) {
        finish(NULL, error->message);
        return;
    }
    timeout = g_timeout_add_seconds(screenshot ? 90 : 3, expire_tool, NULL);
    g_subprocess_communicate_async(tool, image, NULL, on_text, NULL);
}

/* GNOME 保存的截图属于用户，读取后不移动或删除文件。 */
static void screenshot_loaded(GObject *source, GAsyncResult *result, gpointer data)
{
    g_autoptr(GError) error = NULL;
    g_autoptr(GBytes) image = g_file_load_bytes_finish(G_FILE(source), result, NULL, &error);
    if (!image) {
        log_event("screenshot.read", g_quark_to_string(error->domain));
        finish(NULL, "无法读取系统截图，请重试。");
        return;
    }
    run_tool(image);
}

/* 只有系统确认的截图才进入 OCR。取消时不读取剪贴板里的旧图片。 */
static void screenshot_response(GDBusConnection *bus, const char *sender, const char *path,
                                const char *interface, const char *signal, GVariant *params, gpointer data)
{
    g_dbus_connection_signal_unsubscribe(bus, response_id);
    response_id = 0;
    guint response;
    g_autoptr(GVariant) results = NULL;
    g_variant_get(params, "(u@a{sv})", &response, &results);
    /* GNOME 46 按 Esc 也返回 2（未提供文件）。不要在取消后重新弹出翻译窗口。 */
    if (response == 1 || response == 2) {
        if (response == 2) log_event("screenshot.portal", "cancelled or no image");
        finish(NULL, NULL);
        return;
    }
    const char *uri;
    if (response != 0 || !g_variant_lookup(results, "uri", "&s", &uri) || !g_str_has_prefix(uri, "file://")) {
        log_event("screenshot.portal", "no local image");
        finish(NULL, "系统未提供截图，请检查截图权限或重新框选。");
        return;
    }
    g_autoptr(GFile) image = g_file_new_for_uri(uri);
    g_file_load_bytes_async(image, NULL, screenshot_loaded, NULL);
}

/* 方法回复只表示请求已受理，用户选择的结果由 Request.Response 返回。 */
static void screenshot_requested(GObject *source, GAsyncResult *result, gpointer data)
{
    g_autoptr(GError) error = NULL;
    g_autoptr(GVariant) reply = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), result, &error);
    if (reply) return;
    g_dbus_connection_signal_unsubscribe(portal, response_id);
    response_id = 0;
    log_event("screenshot.portal", g_quark_to_string(error->domain));
    finish(NULL, "无法打开系统截图，请检查 GNOME 桌面门户服务。");
}

/* 按门户协议先订阅本次请求的对象路径，再请 GNOME 显示交互式框选。 */
static gboolean request_screenshot(gpointer data)
{
    g_autoptr(GError) error = NULL;
    if (!portal) portal = g_bus_get_sync(G_BUS_TYPE_SESSION, NULL, &error);
    if (!portal) {
        log_event("screenshot.bus", g_quark_to_string(error->domain));
        finish(NULL, "无法连接桌面会话总线。");
        return G_SOURCE_REMOVE;
    }
    g_autofree char *sender = g_strdup(g_dbus_connection_get_unique_name(portal) + 1);
    g_strdelimit(sender, ".", '_');
    g_autofree char *token = g_strdup_printf("shiyi%u", g_random_int());
    g_autofree char *path = g_strdup_printf("/org/freedesktop/portal/desktop/request/%s/%s", sender, token);
    response_id = g_dbus_connection_signal_subscribe(portal, portal_name, "org.freedesktop.portal.Request",
        "Response", path, NULL, G_DBUS_SIGNAL_FLAGS_NONE, screenshot_response, NULL, NULL);
    GVariantBuilder options;
    g_variant_builder_init(&options, G_VARIANT_TYPE_VARDICT);
    g_variant_builder_add(&options, "{sv}", "interactive", g_variant_new_boolean(TRUE));
    g_variant_builder_add(&options, "{sv}", "handle_token", g_variant_new_string(token));
    g_dbus_connection_call(portal, portal_name, "/org/freedesktop/portal/desktop",
        "org.freedesktop.portal.Screenshot", "Screenshot", g_variant_new("(sa{sv})", "", &options),
        G_VARIANT_TYPE("(o)"), G_DBUS_CALL_FLAGS_NONE, -1, NULL, screenshot_requested, NULL);
    return G_SOURCE_REMOVE;
}

/* 映射窗口前就给 X11 一张带遮罩的底图，首帧和拖动时复用它，OCR 原图保持不变。 */
static void prepare_backdrop(GdkWindow *target)
{
    Display *display = GDK_WINDOW_XDISPLAY(target);
    Window xid = GDK_WINDOW_XID(target);
    GdkVisual *visual = gdk_window_get_visual(target);
    backdrop_pixels = XCreatePixmap(display, xid, width, height, gdk_visual_get_depth(visual));
    backdrop = cairo_xlib_surface_create(display, backdrop_pixels, gdk_x11_visual_get_xvisual(visual), width, height);
    cairo_t *cr = cairo_create(backdrop);
    cairo_set_source_surface(cr, snapshot, 0, 0);
    cairo_paint(cr);
    cairo_set_source_rgba(cr, 0.10, 0.10, 0.10, 0.35);
    cairo_paint(cr);
    cairo_destroy(cr);
    cairo_surface_flush(backdrop);
    XSetWindowBackgroundPixmap(display, xid, backdrop_pixels);
}

/* 遮罩、原色预览和 OCR 共用底图像素坐标。边框保持两个 GTK 逻辑像素宽，画在选区外。 */
static gboolean draw_selection(GtkWidget *widget, cairo_t *cr, gpointer data)
{
    cairo_save(cr);
    cairo_scale(cr, 1.0 / scale, 1.0 / scale);
    cairo_set_source_surface(cr, backdrop, 0, 0);
    cairo_paint(cr);
    if (dragging && selection.width > 0 && selection.height > 0) {
        cairo_set_source_surface(cr, snapshot, 0, 0);
        cairo_rectangle(cr, selection.x, selection.y, selection.width, selection.height);
        cairo_fill(cr);
        cairo_set_source_rgb(cr, 0.08, 0.72, 0.65);
        cairo_set_line_width(cr, 2 * scale);
        cairo_rectangle(cr, selection.x - scale, selection.y - scale,
                        selection.width + 2 * scale, selection.height + 2 * scale);
        cairo_stroke(cr);
    }
    cairo_restore(cr);
    return TRUE;
}

/* 指针可能落在半个逻辑像素处。先换算到底图像素再取整，跨屏拖动时截到本屏边界。 */
static int pixel_at(double position, int limit)
{
    return CLAMP((int)(position * scale + 0.5), 0, limit);
}

/* 允许从任意角落开始框选。 */
static gboolean on_press(GtkWidget *widget, GdkEventButton *event, gpointer data)
{
    if (event->button != 1) return FALSE;
    dragging = TRUE;
    start_x = pixel_at(event->x, width);
    start_y = pixel_at(event->y, height);
    selection = (GdkRectangle){ start_x, start_y, 0, 0 };
    return TRUE;
}

/* 反向拖动时仍以左上角为裁图原点。 */
static void update_selection(double pointer_x, double pointer_y)
{
    int x = pixel_at(pointer_x, width);
    int y = pixel_at(pointer_y, height);
    selection = (GdkRectangle){ MIN(x, start_x), MIN(y, start_y), abs(x - start_x), abs(y - start_y) };
}

/* 只刷新选区差集。向外取整到 GTK 逻辑坐标，再给新旧框线各留两像素。 */
static gboolean on_motion(GtkWidget *widget, GdkEventMotion *event, gpointer data)
{
    if (!dragging) return FALSE;
    cairo_region_t *changed = cairo_region_create_rectangle(&selection);
    update_selection(event->x, event->y);
    cairo_region_xor_rectangle(changed, &selection);
    int count = cairo_region_num_rectangles(changed);
    for (int i = 0; i < count; i++) {
        GdkRectangle rect;
        cairo_region_get_rectangle(changed, i, &rect);
        int x = rect.x / scale, y = rect.y / scale;
        int right = (rect.x + rect.width + scale - 1) / scale;
        int bottom = (rect.y + rect.height + scale - 1) / scale;
        gtk_widget_queue_draw_area(widget, x - 2, y - 2, right - x + 4, bottom - y + 4);
    }
    cairo_region_destroy(changed);
    return TRUE;
}

/* 松手后识别只依赖裁剪好的像素，此时断开显示器也不应取消 OCR。 */
static void close_overlay(void)
{
    g_clear_signal_handler(&layout_handler, gdk_screen_get_default());
    if (pending_overlay) {
        g_clear_handle_id(&pending_overlay, g_source_remove);
        return;
    }
    gtk_widget_destroy(overlay);
    overlay = NULL;
    Display *display = GDK_DISPLAY_XDISPLAY(gdk_display_get_default());
    cairo_surface_destroy(backdrop);
    cairo_surface_destroy(snapshot);
    XFreePixmap(display, backdrop_pixels);
    XFreePixmap(display, pixels);
    dragging = FALSE;
}

/* 收起浮窗和拖动期间的坐标只适用于原布局，切屏后等待下一次主动截图。 */
static void layout_changed(GdkScreen *screen, gpointer data)
{
    log_event("screenshot.cancel", "monitor layout changed");
    close_overlay();
    finish(NULL, NULL);
}

/* 桌面可能把全屏窗口放到另一屏。松手时以实际窗口位置和缩放核对底图，防止误读。 */
static gboolean overlay_matches_snapshot(GdkWindow *layer)
{
    Display *display = GDK_WINDOW_XDISPLAY(layer);
    Window child;
    int x, y;
    return XTranslateCoordinates(display, GDK_WINDOW_XID(layer), DefaultRootWindow(display),
                                 0, 0, &x, &y, &child) &&
           x == monitor_area.x * scale && y == monitor_area.y * scale &&
           gdk_window_get_scale_factor(layer) == scale &&
           gdk_window_get_width(layer) == monitor_area.width &&
           gdk_window_get_height(layer) == monitor_area.height;
}

/* 按预览使用的像素边界读取选区，以 PNG 管道交给 OCR，避免落盘。 */
static gboolean on_release(GtkWidget *widget, GdkEventButton *event, gpointer data)
{
    if (!dragging || event->button != 1) return FALSE;
    update_selection(event->x, event->y);
    if (selection.width < 3 || selection.height < 3) {
        close_overlay();
        finish(NULL, NULL);
        return TRUE;
    }
    if (!overlay_matches_snapshot(event->window)) {
        log_event("screenshot.cancel", "overlay geometry mismatch");
        close_overlay();
        finish(NULL, "选框与屏幕画面不一致，已取消本次截图。请重新框选。");
        return TRUE;
    }
    g_autoptr(GdkPixbuf) region = gdk_pixbuf_get_from_surface(snapshot, selection.x, selection.y,
                                                             selection.width, selection.height);
    close_overlay();
    g_autoptr(GError) error = NULL;
    char *png = NULL;
    gsize size;
    if (!region || !gdk_pixbuf_save_to_buffer(region, &png, &size, "png", &error, "compression", "1", NULL)) {
        finish(NULL, "读取截图选区失败。");
        return TRUE;
    }
    g_autoptr(GBytes) image = g_bytes_new_take(png, size);
    run_tool(image);
    return TRUE;
}

/* Esc 或关闭框选窗口只取消本次截图。 */
static gboolean on_cancel(GtkWidget *widget, GdkEvent *event, gpointer data)
{
    if (event->type == GDK_KEY_PRESS && event->key.keyval != GDK_KEY_Escape) return FALSE;
    close_overlay();
    finish(NULL, NULL);
    return TRUE;
}

/* X11 混合缩放由桌面在输出时完成。取底图只用根窗口的 GTK 缩放，不再乘每屏百分比。 */
static gboolean show_overlay(gpointer data)
{
    pending_overlay = 0;
    GdkDisplay *gdk = gdk_display_get_default();
    Display *display = GDK_DISPLAY_XDISPLAY(gdk);
    Screen *screen = DefaultScreenOfDisplay(display);
    Window root = RootWindowOfScreen(screen);
    scale = gdk_window_get_scale_factor(gdk_get_default_root_window());
    width = monitor_area.width * scale;
    height = monitor_area.height * scale;
    pixels = XCreatePixmap(display, root, width, height, DefaultDepthOfScreen(screen));
    XGCValues values = { .subwindow_mode = IncludeInferiors, .graphics_exposures = False };
    GC copy = XCreateGC(display, root, GCSubwindowMode | GCGraphicsExposures, &values);
    XCopyArea(display, root, pixels, copy, monitor_area.x * scale, monitor_area.y * scale,
              width, height, 0, 0);
    XFreeGC(display, copy);
    snapshot = cairo_xlib_surface_create(display, pixels, DefaultVisualOfScreen(screen), width, height);

    overlay = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    /* 避免 GNOME 把全屏框选层当成普通应用窗口做缩放和淡入动画。 */
    gtk_window_set_type_hint(GTK_WINDOW(overlay), GDK_WINDOW_TYPE_HINT_UTILITY);
    gtk_widget_set_app_paintable(overlay, TRUE);
    gtk_window_set_title(GTK_WINDOW(overlay), "拾译 框选截图（Esc 取消）");
    gtk_window_set_decorated(GTK_WINDOW(overlay), FALSE);
    gtk_window_set_skip_taskbar_hint(GTK_WINDOW(overlay), TRUE);
    gtk_window_set_keep_above(GTK_WINDOW(overlay), TRUE);
    gtk_window_move(GTK_WINDOW(overlay), monitor_area.x, monitor_area.y);
    gtk_window_set_default_size(GTK_WINDOW(overlay), monitor_area.width, monitor_area.height);
    gtk_window_fullscreen(GTK_WINDOW(overlay));
    gtk_widget_add_events(overlay, GDK_BUTTON_PRESS_MASK | GDK_BUTTON_RELEASE_MASK | GDK_BUTTON1_MOTION_MASK);
    g_signal_connect(overlay, "draw", G_CALLBACK(draw_selection), NULL);
    g_signal_connect(overlay, "button-press-event", G_CALLBACK(on_press), NULL);
    g_signal_connect(overlay, "motion-notify-event", G_CALLBACK(on_motion), NULL);
    g_signal_connect(overlay, "button-release-event", G_CALLBACK(on_release), NULL);
    g_signal_connect(overlay, "key-press-event", G_CALLBACK(on_cancel), NULL);
    g_signal_connect(overlay, "delete-event", G_CALLBACK(on_cancel), NULL);
    gtk_widget_realize(overlay);
    GdkWindow *target = gtk_widget_get_window(overlay);
    prepare_backdrop(target);
    g_autoptr(GdkCursor) cursor = gdk_cursor_new_from_name(gdk, "crosshair");
    gdk_window_set_cursor(target, cursor);
    gtk_widget_show(overlay);
    /* 热键来自另一条 X11 连接，沿用旧事件时间会让 Esc 留在原窗口。 */
    gtk_window_present_with_time(GTK_WINDOW(overlay), gdk_x11_get_server_time(target));
    return G_SOURCE_REMOVE;
}

/* X11 只在收起浮窗后等待隐藏动画，后台快捷键直接冻结桌面。Wayland 沿用系统截图流程。 */
void capture_text(CaptureSource source, GdkMonitor *monitor, CaptureResult complete)
{
    completed = complete;
    screenshot = source != CAPTURE_SELECTION;
    if (!screenshot) run_tool(NULL);
    else if (is_wayland_session()) g_timeout_add(250, request_screenshot, NULL);
    else if (!monitor) finish(NULL, "未找到可用的显示器，请重新截图。");
    else {
        gdk_monitor_get_geometry(monitor, &monitor_area);
        layout_handler = g_signal_connect(gdk_screen_get_default(), "monitors-changed", G_CALLBACK(layout_changed), NULL);
        if (source == CAPTURE_AFTER_HIDE) pending_overlay = g_timeout_add(250, show_overlay, NULL);
        else show_overlay(NULL);
    }
}
