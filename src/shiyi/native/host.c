#include "hotkeys.h"
#include "tray.h"
#include <signal.h>
#include <locale.h>
#include <string.h>
#include <sys/stat.h>

static GApplication *application;
static gboolean quitting;
static GSubprocess *ui;
static char *session;

/* 界面退出时重新读取已保存的快捷键，后台只保留键码和会话。 */
static void grab_keys(void)
{
    if (is_wayland_session()) return;
    g_autoptr(GError) error = NULL;
    g_autoptr(json_object) settings = settings_load(&error);
    if (!settings || !hotkeys_apply(settings, &error))
        g_warning("待机快捷键不可用：%s", error->message);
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

/* 只在内存中保留当前会话及临时凭据。管道关闭前先读完快照，避免大段文字被截断。 */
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
    } else if (g_str_has_prefix(line, "autostart ")) {
        tray_set_autostart(g_str_equal(line, "autostart 1"));
    }
    g_data_input_stream_read_line_async(output, G_PRIORITY_DEFAULT, NULL, on_ui_line, NULL);
}

/* 按需加载 GTK，两个匿名管道随界面进程关闭。 */
static gboolean start_ui(void)
{
    hotkeys_release();
    g_autofree char *executable = program_path("shiyi-ui");
    g_autoptr(GError) error = NULL;
    ui = g_subprocess_new(G_SUBPROCESS_FLAGS_STDIN_PIPE | G_SUBPROCESS_FLAGS_STDOUT_PIPE,
                          &error, executable, NULL);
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
    if (!ui && g_str_equal(command, "autostart")) {
        g_autoptr(GError) error = NULL;
        if (autostart_set(!autostart_enabled(), &error)) {
            tray_set_autostart(autostart_enabled());
            return;
        }
        g_warning("%s", error->message);
        command = "settings";
    }
    if (!ui && !start_ui()) return;
    send_line(command);
}

/* 只有主实例连接桌面和托盘，其他实例通过会话总线唤起它。 */
static void startup(GApplication *app, gpointer data)
{
    g_autoptr(GError) error = NULL;
    if (!hotkeys_open(dispatch, &error)) g_error("%s", error->message);
    g_application_hold(app);
    g_autofree char *executable = program_path("shiyi");
    tray_start(g_application_get_dbus_connection(app), executable, autostart_enabled(), dispatch);
    grab_keys();
}

/* 桌面快捷键每次启动一个短命令，由主实例分发给已有窗口或新建的界面进程。 */
static int command_line(GApplication *app, GApplicationCommandLine *line, gpointer data)
{
    int count;
    g_auto(GStrv) args = g_application_command_line_get_arguments(line, &count);
    if (count == 1) {
        dispatch("input");
        return 0;
    }
    if (count == 2 && g_str_has_prefix(args[1], "--")) {
        const char *action = args[1] + 2;
        if (g_str_equal(action, "background")) return 0;
        for (size_t i = 0; i < G_N_ELEMENTS(hotkey_actions); i++) {
            if (g_str_equal(action, hotkey_actions[i])) {
                dispatch(action);
                return 0;
            }
        }
    }
    g_application_command_line_printerr(line, "用法：shiyi [--input | --screenshot | --ocr-copy | --selection | --background]\n");
    if (!g_application_command_line_get_is_remote(line)) g_application_quit(app);
    return 1;
}

/* X11 沿用原有单实例名称，原生 Wayland 按其显示套接字区分会话。 */
int main(int argc, char **argv)
{
    setlocale(LC_ALL, "");
    umask(0077);
    if (!is_wayland_session() && g_strcmp0(g_getenv("XDG_SESSION_TYPE"), "x11") != 0) {
        g_printerr("拾译需要 X11 或 Wayland 图形会话。\n");
        return 1;
    }
    g_autofree char *dir = g_build_filename(g_get_user_config_dir(), "shiyi", NULL);
    const char *display = g_getenv(is_wayland_session() ? "WAYLAND_DISPLAY" : "DISPLAY");
    g_autofree char *identity = g_strconcat(dir, "|", display, NULL);
    g_autofree char *digest = g_compute_checksum_for_string(G_CHECKSUM_SHA256, identity, -1);
    g_autofree char *suffix = g_ascii_strup(digest, 20);
    g_autofree char *name = g_strconcat("io.github.SerendipityOne.Shiyi.i", suffix, NULL);
    signal(SIGPIPE, SIG_IGN);
    application = g_application_new(name, G_APPLICATION_HANDLES_COMMAND_LINE);
    g_signal_connect(application, "startup", G_CALLBACK(startup), NULL);
    g_signal_connect(application, "command-line", G_CALLBACK(command_line), NULL);
    int status = g_application_run(application, argc, argv);
    g_free(session);
    g_object_unref(application);
    return status;
}
