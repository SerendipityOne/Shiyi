using Avalonia;
using System.Runtime.InteropServices;
using STranslate.Linux.Services;

namespace STranslate.Linux;

internal static class Program
{
    internal static SingleInstance? Instance { get; private set; }

    [STAThread]
    public static int Main(string[] args)
    {
        try
        {
            XInitThreads();
            using var instance = new SingleInstance(new SettingsStore().DirectoryPath);
            if (!instance.TryAcquire()) { instance.ActivateExistingAsync().GetAwaiter().GetResult(); return 0; }
            Instance = instance;
            return BuildAvaloniaApp().StartWithClassicDesktopLifetime(args);
        }
        catch (Exception exception)
        {
            Console.Error.WriteLine($"STranslate 启动失败：{exception.Message}");
            return 1;
        }
    }

    public static AppBuilder BuildAvaloniaApp() => AppBuilder.Configure<App>().UsePlatformDetect();
    [DllImport("libX11.so.6")] private static extern int XInitThreads();
}
