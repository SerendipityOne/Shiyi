#include "hotkeys.h"
#include <X11/Xlib.h>
#include <X11/XKBlib.h>
#include <X11/keysym.h>
#include <glib-unix.h>
#include <string.h>

typedef struct {
    unsigned int code;
    unsigned int modifiers;
} Binding;

const char *const hotkey_actions[] = { "input", "selection", "screenshot", "ocr-copy" };
G_STATIC_ASSERT(G_N_ELEMENTS(hotkey_actions) == G_N_ELEMENTS(hotkey_names));
static Binding bindings[G_N_ELEMENTS(hotkey_actions)];
static gboolean pressed[256];
static unsigned int num_lock;
static Display *display;
static HotkeyAction dispatch;
static int grab_error;

/* 与已有 settings.json 兼容，保留 Control、Enter 和 Esc 等别名。 */
static gboolean parse_binding(const char *gesture, Binding *binding)
{
    g_auto(GStrv) parts = g_strsplit(gesture, "+", -1);
    char *key = NULL;
    for (char **token = parts; *token; token++) {
        char *part = g_strstrip(*token);
        if (!*part) continue;
        /* 最后一个非空段是按键，此前的段都是修饰键。 */
        if (!key) {
            key = part;
            continue;
        }
        const char *modifier = key;
        key = part;
        if (!g_ascii_strcasecmp(modifier, "ctrl") || !g_ascii_strcasecmp(modifier, "control"))
            binding->modifiers |= ControlMask;
        else if (!g_ascii_strcasecmp(modifier, "alt")) binding->modifiers |= Mod1Mask;
        else if (!g_ascii_strcasecmp(modifier, "shift")) binding->modifiers |= ShiftMask;
        else if (!g_ascii_strcasecmp(modifier, "super")) binding->modifiers |= Mod4Mask;
        else return FALSE;
    }
    if (!(binding->modifiers & (ControlMask | Mod1Mask | Mod4Mask))) return FALSE;
    if (strlen(key) == 1) *key = g_ascii_tolower(*key);
    KeySym symbol;
    if (!g_ascii_strcasecmp(key, "space")) symbol = XK_space;
    else if (!g_ascii_strcasecmp(key, "enter")) symbol = XK_Return;
    else if (!g_ascii_strcasecmp(key, "tab")) symbol = XK_Tab;
    else if (!g_ascii_strcasecmp(key, "esc") || !g_ascii_strcasecmp(key, "escape")) symbol = XK_Escape;
    else symbol = XStringToKeysym(key);
    if (symbol == NoSymbol) return FALSE;
    binding->code = XKeysymToKeycode(display, symbol);
    return binding->code != 0;
}

/* 注册错误在 XSync 时才能确定，临时拦截后恢复 GTK 的处理器。 */
static int on_grab_error(Display *connection, XErrorEvent *error)
{
    grab_error = error->error_code;
    return 0;
}

/* 仅交还本 X11 连接注册的热键，避免后台和界面同时持有。 */
void hotkeys_release(void)
{
    if (!display) return;
    XUngrabKey(display, AnyKey, AnyModifier, DefaultRootWindow(display));
    XSync(display, False);
    memset(pressed, 0, sizeof(pressed));
}

/* 注册所有大小写锁定与数字锁定组合，任一冲突即撤销整组。 */
static gboolean grab(const Binding *keys)
{
    unsigned int extras[] = { 0, LockMask, num_lock, LockMask | num_lock };
    XErrorHandler previous = XSetErrorHandler(on_grab_error);
    grab_error = 0;
    for (size_t i = 0; i < G_N_ELEMENTS(hotkey_actions); i++) {
        for (size_t j = 0; j < G_N_ELEMENTS(extras); j++) {
            XGrabKey(display, keys[i].code, keys[i].modifiers | extras[j],
                     DefaultRootWindow(display), False, GrabModeAsync, GrabModeAsync);
        }
    }
    XSync(display, False);
    XSetErrorHandler(previous);
    if (grab_error) hotkeys_release();
    return !grab_error;
}

/* 先完整校验，切换失败后恢复已生效的上一组热键。 */
gboolean hotkeys_apply(json_object *settings, GError **error)
{
    /* Wayland 的绑定由桌面管理，编辑其他设置时原样保留 X11 快捷键。 */
    if (is_wayland_session()) return TRUE;
    Binding requested[G_N_ELEMENTS(hotkey_actions)] = {0};
    for (size_t i = 0; i < G_N_ELEMENTS(hotkey_actions); i++) {
        const char *gesture = json_text(settings, hotkey_names[i]);
        if (!parse_binding(gesture, &requested[i])) {
            g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                        "无法识别快捷键 %s，请使用 Ctrl、Alt 或 Super 修饰键。", gesture);
            return FALSE;
        }
        for (size_t j = 0; j < i; j++) {
            if (requested[i].code == requested[j].code && requested[i].modifiers == requested[j].modifiers) {
                g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT, "全局快捷键不能重复。");
                return FALSE;
            }
        }
    }
    hotkeys_release();
    if (!grab(requested)) {
        if (bindings[0].code && !grab(bindings)) g_warning("无法恢复旧快捷键");
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_BUSY, "快捷键已被占用或无法注册，请更换组合。");
        return FALSE;
    }
    memcpy(bindings, requested, sizeof(bindings));
    return TRUE;
}

/* 只在首次按下时响应，X11 自动重复不应反复发起翻译。 */
static gboolean on_key(int fd, GIOCondition condition, gpointer data)
{
    if (condition & (G_IO_ERR | G_IO_HUP)) return G_SOURCE_REMOVE;
    while (XPending(display)) {
        XEvent event;
        XNextEvent(display, &event);
        if (event.type == KeyRelease) pressed[event.xkey.keycode] = FALSE;
        if (event.type != KeyPress || pressed[event.xkey.keycode]) continue;
        pressed[event.xkey.keycode] = TRUE;
        unsigned int state = event.xkey.state & ~(LockMask | num_lock);
        for (size_t i = 0; i < G_N_ELEMENTS(hotkey_actions); i++) {
            if (bindings[i].code == event.xkey.keycode && bindings[i].modifiers == state) {
                /* 界面冷启动期间鼠标可能已移到另一屏，随命令传递按键时的根窗口坐标。 */
                g_autofree char *command = g_strdup_printf("%s %d %d", hotkey_actions[i],
                                                          event.xkey.x_root, event.xkey.y_root);
                dispatch(command);
                break;
            }
        }
    }
    return G_SOURCE_CONTINUE;
}

/* 使用独立连接监听全局热键，以便后台和 GTK 主循环使用同一套实现。 */
gboolean hotkeys_open(HotkeyAction action, GError **error)
{
    if (is_wayland_session()) return TRUE;
    display = XOpenDisplay(NULL);
    if (!display) {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED, "无法连接 X11 桌面。");
        return FALSE;
    }
    dispatch = action;
    num_lock = XkbKeysymToModifiers(display, XK_Num_Lock);
    XkbSetDetectableAutoRepeat(display, True, NULL);
    g_unix_fd_add(ConnectionNumber(display), G_IO_IN | G_IO_ERR | G_IO_HUP, on_key, NULL);
    return TRUE;
}
