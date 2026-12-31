using System.ComponentModel;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;

namespace STranslate.Linux.Services;

internal static class SingleInstance
{
    /// <summary>沿用配置目录和 DISPLAY 划分实例，由 GNOME 会话总线把重复启动转发给原后台。</summary>
    internal static int Run(SettingsStore store, bool autostart, bool background)
    {
        var identity = store.DirectoryPath + "|" + Environment.GetEnvironmentVariable("DISPLAY");
        var name = "io.github.STranslate.i" + Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(identity)))[..20];
        var host = Path.Combine(AppContext.BaseDirectory, "stranslate-host");
        var executable = Environment.ProcessPath ?? throw new IOException("无法确定应用程序路径。");
        string bindings;
        try
        {
            bindings = X11Hotkeys.GetIdleBindings(store.Load());
        }
        catch (Exception exception)
        {
            // 让现有设置错误窗口或热键错误提示接管，避免后台静默失去入口。
            store.Log("startup.error", exception.GetType().Name);
            bindings = "";
            background = false;
        }

        // execv 保留启动 PID 并释放启动器的整个 .NET 运行时。参数仅含启动信息和键码。
        Exec(host, [host, executable, name, autostart ? "1" : "0", bindings, background ? "background" : "input", null]);
        throw new Win32Exception(Marshal.GetLastPInvokeError());
    }

    /// <summary>Linux execv 的参数向量必须以空指针结尾，成功后不返回。</summary>
    [DllImport("libc", EntryPoint = "execv", SetLastError = true)]
    private static extern int Exec(string path, [MarshalAs(UnmanagedType.LPArray, ArraySubType = UnmanagedType.LPStr)] string?[] argv);
}
