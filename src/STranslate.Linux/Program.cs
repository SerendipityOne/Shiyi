using Avalonia;
using System.Runtime.InteropServices;
using STranslate.Linux.Services;

namespace STranslate.Linux;

internal static class Program
{
    /// <summary>启动器只负责读取现有配置，常驻阶段由原生进程接管，按需启动 Avalonia。</summary>
    [STAThread]
    public static int Main(string[] args)
    {
        try
        {
            XInitThreads();
            if (args is ["--ui"] && Console.IsInputRedirected && Console.IsOutputRedirected)
                return BuildAvaloniaApp().StartWithClassicDesktopLifetime(args);

            var integration = new DesktopIntegration();
            if (args is ["--toggle-autostart"])
            {
                integration.SetEnabled(!integration.IsEnabled);
                Console.WriteLine(integration.IsEnabled ? "1" : "0");
                return 0;
            }

            return SingleInstance.Run(new SettingsStore(), integration.IsEnabled, args.Contains("--background"));
        }
        catch (Exception exception)
        {
            Console.Error.WriteLine($"STranslate 启动失败：{exception.Message}");
            return 1;
        }
    }

    public static AppBuilder BuildAvaloniaApp() => AppBuilder.Configure<App>().UsePlatformDetect();

    /// <summary>在首次使用 Xlib 前允许界面和热键线程分别访问各自的连接。</summary>
    [DllImport("libX11.so.6")] private static extern int XInitThreads();
}
