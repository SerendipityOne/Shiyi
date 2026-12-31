#include "tray.h"
#include <X11/Xlib.h>
#include <glib-unix.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>

typedef struct {
    unsigned int code;
    unsigned int modifiers;
} Binding;

static const char *actions[] = { "input", "selection", "screenshot" };
static Binding bindings[G_N_ELEMENTS(actions)];
static unsigned int num_lock;
static Display *display;
static int grab_error;

static GApplication *application;
static const char *executable;
static gboolean background;
static gboolean quitting;
static GSubprocess *ui;
static char *session;

static void dispatch(const char *command);

/* 键名和修饰键由同一套 C# 配置逻辑解析，待机进程只接收数字键码。 */
static void read_bindings(const char *values)
{
    if (sscanf(values, "%u %u %u %u %u %u %u", &num_lock,
               &bindings[0].code, &bindings[0].modifiers,
               &bindings[1].code, &bindings[1].modifiers,
               &bindings[2].code, &bindings[2].modifiers) != 7) {
        memset(bindings, 0, sizeof(bindings));
        g_warning("无法读取待机快捷键");
    }
}

/* XGrabKey 的错误异步到达，统一在 XSync 后处理。 */
static int on_grab_error(Display *connection, XErrorEvent *error)
{
    grab_error = error->error_code;
    return 0;
}

/* 启动界面前交还全部快捷键，避免与界面中的热键校验发生冲突。 */
static void release_keys(void)
{
    if (!display) return;
    XUngrabKey(display, AnyKey, AnyModifier, DefaultRootWindow(display));
    XSync(display, False);
}

/* Caps Lock 和 Num Lock 均不影响快捷键；任一组合冲突时整组撤销。 */
static void grab_keys(void)
{
    if (!display || !bindings[0].code) return;
    unsigned int extras[] = { 0, LockMask, num_lock, LockMask | num_lock };
    XErrorHandler previous = XSetErrorHandler(on_grab_error);
    grab_error = 0;
    for (size_t i = 0; i < G_N_ELEMENTS(bindings); i++) {
        for (size_t j = 0; j < G_N_ELEMENTS(extras); j++) {
            XGrabKey(display, bindings[i].code, bindings[i].modifiers | extras[j],
                     DefaultRootWindow(display), False, GrabModeAsync, GrabModeAsync);
        }
    }
    XSync(display, False);
    XSetErrorHandler(previous);
    if (grab_error) {
        g_warning("待机快捷键注册失败，X11 错误码 %d", grab_error);
        release_keys();
    }
}

/* 在主循环等待 X11 文件描述符，待机时不轮询键盘。 */
static gboolean on_key(int fd, GIOCondition condition, gpointer data)
{
    if (condition & (G_IO_ERR | G_IO_HUP)) {
        g_application_quit(application);
        return G_SOURCE_REMOVE;
    }
    while (XPending(display)) {
        XEvent event;
        XNextEvent(display, &event);
        if (event.type != KeyPress || ui) continue;
        unsigned int modifiers = event.xkey.state & ~(LockMask | num_lock);
        for (size_t i = 0; i < G_N_ELEMENTS(bindings); i++) {
            if (event.xkey.keycode == bindings[i].code && modifiers == bindings[i].modifiers) {
                dispatch(actions[i]);
                break;
            }
        }
    }
    return G_SOURCE_CONTINUE;
}

/* 首行是当前会话的 JSON，后续每行是一条不含翻译内容的命令。 */
static gboolean send_line(const char *line)
{
    GOutputStream *input = g_subprocess_get_stdin_pipe(ui);
    g_autoptr(GError) error = NULL;
    if (g_output_stream_write_all(input, line, strlen(line), NULL, NULL, &error) &&
        g_output_stream_write_all(input, "\n", 1, NULL, NULL, &error)) return TRUE;
    g_warning("发送界面命令失败：%s", error->message);
    return FALSE;
}

/* 等到界面进程完全退出，X11 才会释放其被动键盘抓取。 */
static void ui_finished(void)
{
    g_autoptr(GError) error = NULL;
    if (!g_subprocess_wait_check(ui, NULL, &error))
        g_warning("界面进程退出异常：%s", error->message);
    g_clear_object(&ui);
    if (quitting) g_application_quit(application);
    else grab_keys();
}

/* 每次仅保留最新一次会话。管道关闭前先读完快照，避免大段文字被截断。 */
static void on_ui_line(GObject *source, GAsyncResult *result, gpointer data)
{
    GDataInputStream *output = G_DATA_INPUT_STREAM(source);
    g_autoptr(GError) error = NULL;
    g_autofree char *line = g_data_input_stream_read_line_finish(output, result, NULL, &error);
    if (!line) {
        if (error) g_warning("读取界面消息失败：%s", error->message);
        ui_finished();
        return;
    }

    if (g_str_has_prefix(line, "session ")) {
        g_free(session);
        session = g_strdup(line + strlen("session "));
    } else if (g_str_has_prefix(line, "keys ")) {
        read_bindings(line + strlen("keys "));
    } else if (g_str_has_prefix(line, "autostart ")) {
        tray_set_autostart(g_str_equal(line, "autostart 1"));
    }
    g_data_input_stream_read_line_async(output, G_PRIORITY_DEFAULT, NULL, on_ui_line, NULL);
}

/* 子进程复用原来的自包含入口，两个匿名管道随其生命周期关闭。 */
static gboolean start_ui(void)
{
    release_keys();
    g_autoptr(GError) error = NULL;
    ui = g_subprocess_new(G_SUBPROCESS_FLAGS_STDIN_PIPE | G_SUBPROCESS_FLAGS_STDOUT_PIPE,
                          &error, executable, "--ui", NULL);
    if (!ui) {
        g_warning("启动翻译界面失败：%s", error->message);
        grab_keys();
        return FALSE;
    }
    g_autoptr(GDataInputStream) output = g_data_input_stream_new(g_subprocess_get_stdout_pipe(ui));
    g_data_input_stream_read_line_async(output, G_PRIORITY_DEFAULT, NULL, on_ui_line, NULL);
    if (!send_line(session ? session : "")) return FALSE;
    g_clear_pointer(&session, g_free);
    return TRUE;
}

/* 待机时也沿用 DesktopIntegration 对已有启动项的保护和路径转义规则。 */
static gboolean toggle_autostart(void)
{
    g_autoptr(GError) error = NULL;
    g_autoptr(GSubprocess) helper = g_subprocess_new(G_SUBPROCESS_FLAGS_STDOUT_PIPE, &error,
                                                     executable, "--toggle-autostart", NULL);
    g_autofree char *state = NULL;
    if (!helper || !g_subprocess_communicate_utf8(helper, NULL, NULL, &state, NULL, &error) ||
        !g_subprocess_get_successful(helper)) {
        g_warning("切换自启失败：%s", error ? error->message : "配置写入失败");
        return FALSE;
    }
    tray_set_autostart(state[0] == '1');
    return TRUE;
}

/* 托盘退出需同时结束界面；普通唤起只会创建或复用一个界面。 */
static void dispatch(const char *command)
{
    if (quitting) return;
    if (g_str_equal(command, "quit")) {
        quitting = TRUE;
        if (!ui) g_application_quit(application);
        else send_line("quit");
        return;
    }
    if (!ui && g_str_equal(command, "autostart") && toggle_autostart()) return;
    if (!ui && !start_ui()) return;
    send_line(command);
}

/* 仅首个实例注册托盘和 X11 监听，重复启动由会话总线转发激活事件。 */
static void startup(GApplication *app, gpointer data)
{
    g_application_hold(app);
    tray_start(g_application_get_dbus_connection(app), executable, GPOINTER_TO_INT(data), dispatch);
    display = XOpenDisplay(NULL);
    if (display)
        g_unix_fd_add(ConnectionNumber(display), G_IO_IN | G_IO_ERR | G_IO_HUP, on_key, NULL);
    if (background) grab_keys();
}

/* 登录自启只跳过第一次激活，以后从应用菜单启动均唤起输入窗口。 */
static void activate(GApplication *app, gpointer data)
{
    if (background) background = FALSE;
    else dispatch("input");
}

/* 仅供同目录的托管启动器调用，参数顺序见 SingleInstance.Run。 */
int main(int argc, char **argv)
{
    if (argc != 6) return 1;
    executable = argv[1];
    background = g_str_equal(argv[5], "background");
    if (*argv[4]) read_bindings(argv[4]);
    signal(SIGPIPE, SIG_IGN);
    application = g_application_new(argv[2], G_APPLICATION_DEFAULT_FLAGS);
    g_signal_connect(application, "startup", G_CALLBACK(startup), GINT_TO_POINTER(argv[3][0] == '1'));
    g_signal_connect(application, "activate", G_CALLBACK(activate), NULL);
    int status = g_application_run(application, 1, argv);
    if (display) XCloseDisplay(display);
    g_free(session);
    g_object_unref(application);
    return status;
}
