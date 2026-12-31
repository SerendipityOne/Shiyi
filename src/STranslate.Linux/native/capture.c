#include "capture.h"
#include <gdk/gdkx.h>
#include <cairo-xlib.h>
#include <stdlib.h>
#include <string.h>

static CaptureResult completed;
static GSubprocess *tool;
static guint timeout;
static gboolean screenshot;
static GtkWidget *overlay;
static cairo_surface_t *snapshot;
static Pixmap pixels;
static int scale;
static int width, height;
static int start_x, start_y;
static gboolean dragging;
static GdkRectangle selection;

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

/* 截图只传裁剪后的像素，取词只读 PRIMARY，均不改动系统剪贴板。 */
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

/* 底图驻留在 X11 Pixmap 中。GTK 的裁剪区限定了本帧需要复制的部分。 */
static gboolean draw_selection(GtkWidget *widget, cairo_t *cr, gpointer data)
{
    cairo_save(cr);
    cairo_scale(cr, 1.0 / scale, 1.0 / scale);
    cairo_set_source_surface(cr, snapshot, 0, 0);
    cairo_paint(cr);
    cairo_restore(cr);
    if (dragging) {
        cairo_set_source_rgb(cr, 0.08, 0.72, 0.65);
        cairo_set_line_width(cr, 2);
        cairo_rectangle(cr, selection.x, selection.y, selection.width, selection.height);
        cairo_stroke(cr);
    }
    g_autoptr(PangoLayout) hint = gtk_widget_create_pango_layout(widget, "拖动框选文字 · 松开识别 · Esc 取消");
    int w, h;
    pango_layout_get_pixel_size(hint, &w, &h);
    cairo_rectangle(cr, 24, 24, w + 32, h + 20);
    cairo_set_source_rgba(cr, 0.07, 0.10, 0.15, 0.92);
    cairo_fill(cr);
    cairo_move_to(cr, 40, 34);
    cairo_set_source_rgb(cr, 1, 1, 1);
    pango_cairo_show_layout(cr, hint);
    return TRUE;
}

/* 只刷新旧框和新框的边缘，大选区也不必每帧重画内部像素。 */
static void invalidate_border(void)
{
    int x = selection.x - 2, y = selection.y - 2;
    gtk_widget_queue_draw_area(overlay, x, y, selection.width + 4, 4);
    gtk_widget_queue_draw_area(overlay, x, y + selection.height, selection.width + 4, 4);
    gtk_widget_queue_draw_area(overlay, x, y, 4, selection.height + 4);
    gtk_widget_queue_draw_area(overlay, x + selection.width, y, 4, selection.height + 4);
}

/* 允许从任意角落开始框选。 */
static gboolean on_press(GtkWidget *widget, GdkEventButton *event, gpointer data)
{
    if (event->button != 1) return FALSE;
    dragging = TRUE;
    start_x = event->x;
    start_y = event->y;
    selection = (GdkRectangle){ start_x, start_y, 0, 0 };
    return TRUE;
}

/* 指针离开屏幕时也将选区限制在底图范围内。 */
static void update_selection(int x, int y)
{
    x = CLAMP(x, 0, width / scale);
    y = CLAMP(y, 0, height / scale);
    selection = (GdkRectangle){ MIN(x, start_x), MIN(y, start_y), abs(x - start_x), abs(y - start_y) };
}

/* GTK 会把连续移动产生的重绘请求合并到同一帧。 */
static gboolean on_motion(GtkWidget *widget, GdkEventMotion *event, gpointer data)
{
    if (!dragging) return FALSE;
    invalidate_border();
    update_selection(event->x, event->y);
    invalidate_border();
    return TRUE;
}

/* 在启动 Tesseract 前就释放全屏图和选区窗口。 */
static void close_overlay(void)
{
    gtk_widget_destroy(overlay);
    overlay = NULL;
    cairo_surface_destroy(snapshot);
    XFreePixmap(GDK_DISPLAY_XDISPLAY(gdk_display_get_default()), pixels);
    dragging = FALSE;
}

/* 按实际缩放比例读取选区，以 PNG 管道交给 OCR，避免落盘。 */
static gboolean on_release(GtkWidget *widget, GdkEventButton *event, gpointer data)
{
    if (!dragging || event->button != 1) return FALSE;
    update_selection(event->x, event->y);
    int w = selection.width * scale, h = selection.height * scale;
    if (w < 3 || h < 3) {
        close_overlay();
        finish(NULL, NULL);
        return TRUE;
    }
    g_autoptr(GdkPixbuf) region = gdk_pixbuf_get_from_surface(snapshot, selection.x * scale,
                                                             selection.y * scale, w, h);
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

/* 先在 X11 服务端冻结桌面，再显示遮罩。只有选中的区域需要回读到界面进程。 */
static gboolean show_overlay(gpointer data)
{
    GdkDisplay *gdk = gdk_display_get_default();
    if (gdk_display_get_n_monitors(gdk) != 1) {
        finish(NULL, "当前版本仅支持单显示器截图。");
        return G_SOURCE_REMOVE;
    }
    Display *display = GDK_DISPLAY_XDISPLAY(gdk);
    Screen *screen = DefaultScreenOfDisplay(display);
    Window root = RootWindowOfScreen(screen);
    width = WidthOfScreen(screen);
    height = HeightOfScreen(screen);
    scale = gdk_window_get_scale_factor(gdk_get_default_root_window());
    pixels = XCreatePixmap(display, root, width, height, DefaultDepthOfScreen(screen));
    XGCValues values = { .subwindow_mode = IncludeInferiors, .graphics_exposures = False };
    GC copy = XCreateGC(display, root, GCSubwindowMode | GCGraphicsExposures, &values);
    XCopyArea(display, root, pixels, copy, 0, 0, width, height, 0, 0);
    XFreeGC(display, copy);
    snapshot = cairo_xlib_surface_create(display, pixels, DefaultVisualOfScreen(screen), width, height);

    overlay = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(overlay), "STranslate 框选截图（Esc 取消）");
    gtk_window_set_decorated(GTK_WINDOW(overlay), FALSE);
    gtk_window_set_skip_taskbar_hint(GTK_WINDOW(overlay), TRUE);
    gtk_window_set_keep_above(GTK_WINDOW(overlay), TRUE);
    gtk_window_move(GTK_WINDOW(overlay), 0, 0);
    gtk_window_set_default_size(GTK_WINDOW(overlay), width / scale, height / scale);
    gtk_window_fullscreen(GTK_WINDOW(overlay));
    gtk_widget_add_events(overlay, GDK_BUTTON_PRESS_MASK | GDK_BUTTON_RELEASE_MASK | GDK_BUTTON1_MOTION_MASK);
    g_signal_connect(overlay, "draw", G_CALLBACK(draw_selection), NULL);
    g_signal_connect(overlay, "button-press-event", G_CALLBACK(on_press), NULL);
    g_signal_connect(overlay, "motion-notify-event", G_CALLBACK(on_motion), NULL);
    g_signal_connect(overlay, "button-release-event", G_CALLBACK(on_release), NULL);
    g_signal_connect(overlay, "key-press-event", G_CALLBACK(on_cancel), NULL);
    g_signal_connect(overlay, "delete-event", G_CALLBACK(on_cancel), NULL);
    gtk_widget_show(overlay);
    g_autoptr(GdkCursor) cursor = gdk_cursor_new_from_name(gdk, "crosshair");
    gdk_window_set_cursor(gtk_widget_get_window(overlay), cursor);
    gtk_window_present(GTK_WINDOW(overlay));
    return G_SOURCE_REMOVE;
}

/* GNOME 隐藏窗口时有合成动画，保留原有的 250 毫秒等待。 */
void capture_text(gboolean from_screen, CaptureResult complete)
{
    completed = complete;
    screenshot = from_screen;
    if (screenshot) g_timeout_add(250, show_overlay, NULL);
    else run_tool(NULL);
}
