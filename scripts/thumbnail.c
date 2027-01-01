#include <gdk-pixbuf/gdk-pixbuf.h>

/* 构建时生成标题栏位图，避免界面为图标常驻 SVG 渲染库。 */
int main(int argc, char **argv)
{
    if (argc != 3) {
        g_printerr("用法：%s 输入.svg 输出.png\n", argv[0]);
        return 2;
    }
    g_autoptr(GError) error = NULL;
    g_autoptr(GdkPixbuf) icon = gdk_pixbuf_new_from_file_at_scale(argv[1], 128, 128, TRUE, &error);
    if (icon && gdk_pixbuf_save(icon, argv[2], "png", &error, NULL)) return 0;
    g_printerr("无法生成标题栏图标：%s\n", error->message);
    return 1;
}
