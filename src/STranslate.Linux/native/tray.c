#include "tray.h"
#include <unistd.h>

static const char *labels[] = { NULL, "打开翻译窗口", "设置", "登录自动启动", NULL, "退出程序" };
static const char *commands[] = { NULL, "input", "settings", "autostart", NULL, "quit" };
static GDBusConnection *connection;
static TrayAction dispatch;
static char *icon_path;
static char *service_name;
static gboolean autostart;
static guint revision = 1;

/* GNOME AppIndicator 使用 StatusNotifierItem 发现图标，再从 DBusMenu 获取菜单。 */
static const char interfaces[] =
    "<node>"
    "<interface name='org.kde.StatusNotifierItem'>"
    "<property name='Category' type='s' access='read'/>"
    "<property name='Id' type='s' access='read'/>"
    "<property name='Title' type='s' access='read'/>"
    "<property name='Status' type='s' access='read'/>"
    "<property name='IconName' type='s' access='read'/>"
    "<property name='ItemIsMenu' type='b' access='read'/>"
    "<property name='Menu' type='o' access='read'/>"
    "<method name='Activate'><arg type='i'/><arg type='i'/></method>"
    "<method name='SecondaryActivate'><arg type='i'/><arg type='i'/></method>"
    "<method name='ContextMenu'><arg type='i'/><arg type='i'/></method>"
    "</interface>"
    "<interface name='com.canonical.dbusmenu'>"
    "<property name='Version' type='u' access='read'/>"
    "<property name='TextDirection' type='s' access='read'/>"
    "<property name='Status' type='s' access='read'/>"
    "<method name='GetLayout'><arg type='i'/><arg type='i'/><arg type='as'/>"
    "<arg type='u' direction='out'/><arg type='(ia{sv}av)' direction='out'/></method>"
    "<method name='GetGroupProperties'><arg type='ai'/><arg type='as'/>"
    "<arg type='a(ia{sv})' direction='out'/></method>"
    "<method name='GetProperty'><arg type='i'/><arg type='s'/><arg type='v' direction='out'/></method>"
    "<method name='Event'><arg type='i'/><arg type='s'/><arg type='v'/><arg type='u'/></method>"
    "<method name='EventGroup'><arg type='a(isvu)'/><arg type='ai' direction='out'/></method>"
    "<method name='AboutToShow'><arg type='i'/><arg type='b' direction='out'/></method>"
    "<method name='AboutToShowGroup'><arg type='ai'/><arg type='ai' direction='out'/>"
    "<arg type='ai' direction='out'/></method>"
    "<signal name='LayoutUpdated'><arg type='u'/><arg type='i'/></signal>"
    "</interface>"
    "</node>";

/* 使用包内 SVG 的绝对路径，解压运行时也无需把图标安装到系统主题。 */
static GVariant *property(GDBusConnection *bus, const char *sender, const char *path,
                          const char *interface, const char *name, GError **error, gpointer data)
{
    if (g_str_equal(name, "Category")) return g_variant_new_string("ApplicationStatus");
    if (g_str_equal(name, "Id")) return g_variant_new_string("STranslate.Linux");
    if (g_str_equal(name, "Title")) return g_variant_new_string("STranslate Linux");
    if (g_str_equal(name, "IconName")) return g_variant_new_string(icon_path);
    if (g_str_equal(name, "Menu")) return g_variant_new_object_path("/Menu");
    if (g_str_equal(name, "ItemIsMenu")) return g_variant_new_boolean(FALSE);
    if (g_str_equal(name, "Version")) return g_variant_new_uint32(3);
    if (g_str_equal(name, "TextDirection")) return g_variant_new_string("ltr");
    return g_variant_new_string(g_str_equal(path, "/Menu") ? "normal" : "Active");
}

/* 0 为根菜单，3 的勾选状态来自实际启动项，4 为分隔线。 */
static GVariant *item_properties(int id)
{
    GVariantBuilder props;
    g_variant_builder_init(&props, G_VARIANT_TYPE_VARDICT);
    if (id == 0)
        g_variant_builder_add(&props, "{sv}", "children-display", g_variant_new_string("submenu"));
    else if (id == 4)
        g_variant_builder_add(&props, "{sv}", "type", g_variant_new_string("separator"));
    else
        g_variant_builder_add(&props, "{sv}", "label", g_variant_new_string(labels[id]));
    if (id == 3) {
        g_variant_builder_add(&props, "{sv}", "toggle-type", g_variant_new_string("checkmark"));
        g_variant_builder_add(&props, "{sv}", "toggle-state", g_variant_new_int32(autostart));
    }
    return g_variant_builder_end(&props);
}

/* DBusMenu 的子项是由 variant 包装的布局，实际菜单只有一层。 */
static GVariant *layout(int id, int depth)
{
    GVariantBuilder children;
    g_variant_builder_init(&children, G_VARIANT_TYPE("av"));
    if (id == 0 && depth != 0) {
        for (int child = 1; child < (int)G_N_ELEMENTS(labels); child++)
            g_variant_builder_add(&children, "v", layout(child, 0));
    }
    return g_variant_new("(i@a{sv}av)", id, item_properties(id), &children);
}

/* 过滤来自桌面总线的无效编号，避免直接作为菜单数组下标。 */
static gboolean valid_id(int id)
{
    return id >= 0 && id < (int)G_N_ELEMENTS(labels);
}

/* 部分桌面在读取布局后还会批量查询菜单属性，空列表代表全部。 */
static GVariant *group_properties(GVariant *params)
{
    g_autoptr(GVariant) ids = g_variant_get_child_value(params, 0);
    GVariantBuilder result;
    g_variant_builder_init(&result, G_VARIANT_TYPE("a(ia{sv})"));
    gsize count = g_variant_n_children(ids);
    for (gsize i = 0; i < (count ? count : G_N_ELEMENTS(labels)); i++) {
        int id = (int)i;
        if (count) g_variant_get_child(ids, i, "i", &id);
        if (valid_id(id)) g_variant_builder_add(&result, "(i@a{sv})", id, item_properties(id));
    }
    return g_variant_new("(a(ia{sv}))", &result);
}

/* 打开和关闭菜单也会产生事件，只转发用户实际点击的命令。 */
static void menu_event(GVariant *event)
{
    int id;
    const char *type;
    g_variant_get_child(event, 0, "i", &id);
    g_variant_get_child(event, 1, "&s", &type);
    if (valid_id(id) && commands[id] && g_str_equal(type, "clicked")) dispatch(commands[id]);
}

/* 所有方法均由 GDBus 根据上方 XML 校验参数签名。 */
static void method_call(GDBusConnection *bus, const char *sender, const char *path,
                        const char *interface, const char *method, GVariant *params,
                        GDBusMethodInvocation *call, gpointer data)
{
    GVariant *reply = NULL;
    if (g_str_equal(method, "Activate") || g_str_equal(method, "SecondaryActivate")) {
        dispatch("input");
    } else if (g_str_equal(method, "GetLayout") || g_str_equal(method, "GetProperty")) {
        int id;
        g_variant_get_child(params, 0, "i", &id);
        if (valid_id(id) && g_str_equal(method, "GetLayout")) {
            int depth;
            g_variant_get_child(params, 1, "i", &depth);
            reply = g_variant_new("(u@(ia{sv}av))", revision, layout(id, depth));
        } else if (valid_id(id)) {
            const char *name;
            g_variant_get_child(params, 1, "&s", &name);
            g_autoptr(GVariant) props = item_properties(id);
            g_autoptr(GVariant) value = g_variant_lookup_value(props, name, NULL);
            if (value) reply = g_variant_new("(v)", value);
        }
        if (!reply) {
            g_dbus_method_invocation_return_error(call, G_DBUS_ERROR, G_DBUS_ERROR_INVALID_ARGS, "无效菜单项或属性");
            return;
        }
    } else if (g_str_equal(method, "GetGroupProperties")) {
        reply = group_properties(params);
    } else if (g_str_equal(method, "AboutToShow")) {
        reply = g_variant_new("(b)", FALSE);
    } else if (g_str_equal(method, "AboutToShowGroup")) {
        reply = g_variant_new("(aiai)", NULL, NULL);
    } else if (g_str_equal(method, "Event")) {
        menu_event(params);
    } else if (g_str_equal(method, "EventGroup")) {
        g_autoptr(GVariant) events = g_variant_get_child_value(params, 0);
        for (gsize i = 0; i < g_variant_n_children(events); i++) {
            g_autoptr(GVariant) event = g_variant_get_child_value(events, i);
            menu_event(event);
        }
        reply = g_variant_new("(ai)", NULL);
    }
    g_dbus_method_invocation_return_value(call, reply);
}

/* 设置窗口和托盘共用启动项，变更时通知正在运行的菜单宿主。 */
void tray_set_autostart(gboolean enabled)
{
    if (autostart == enabled) return;
    autostart = enabled;
    if (connection)
        g_dbus_connection_emit_signal(connection, NULL, "/Menu", "com.canonical.dbusmenu",
                                      "LayoutUpdated", g_variant_new("(ui)", ++revision, 0), NULL);
}

/* GNOME 扩展可能晚于登录自启加载，或在运行中重启。 */
static void watcher_appeared(GDBusConnection *bus, const char *name, const char *owner, gpointer data)
{
    g_dbus_connection_call(bus, name, "/StatusNotifierWatcher", name, "RegisterStatusNotifierItem",
                           g_variant_new("(s)", service_name), NULL, G_DBUS_CALL_FLAGS_NONE, -1,
                           NULL, NULL, NULL);
}

/* 等待名称归属生效后再注册，保证扩展能立即读取托盘对象。 */
static void name_acquired(GDBusConnection *bus, const char *name, gpointer data)
{
    g_bus_watch_name_on_connection(bus, "org.kde.StatusNotifierWatcher", G_BUS_NAME_WATCHER_FLAGS_NONE,
                                   watcher_appeared, NULL, NULL, NULL);
}

/* 托盘由常驻进程持有，界面退出和重建期间菜单仍可用。 */
void tray_start(GDBusConnection *bus, const char *executable, gboolean enabled, TrayAction action)
{
    if (!bus) {
        g_warning("无法连接会话总线，托盘不可用");
        return;
    }
    connection = bus;
    dispatch = action;
    autostart = enabled;
    g_autofree char *directory = g_path_get_dirname(executable);
    icon_path = g_build_filename(directory, "Assets", "app.svg", NULL);
    service_name = g_strdup_printf("org.kde.StatusNotifierItem-%d-0", getpid());
    static const GDBusInterfaceVTable vtable = { .method_call = method_call, .get_property = property };
    const char *paths[] = { "/StatusNotifierItem", "/Menu" };
    g_autoptr(GError) error = NULL;
    g_autoptr(GDBusNodeInfo) info = g_dbus_node_info_new_for_xml(interfaces, &error);
    if (!info) g_error("无法解析托盘接口：%s", error->message);
    for (size_t i = 0; i < G_N_ELEMENTS(paths); i++) {
        if (!g_dbus_connection_register_object(bus, paths[i], info->interfaces[i], &vtable, NULL, NULL, &error))
            g_error("无法导出托盘接口：%s", error->message);
    }
    g_bus_own_name_on_connection(bus, service_name, G_BUS_NAME_OWNER_FLAGS_NONE, name_acquired, NULL, NULL, NULL);
}
