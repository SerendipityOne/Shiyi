namespace STranslate.Linux.Services;

public sealed class DesktopIntegration
{
    private const string Marker = "# Managed by STranslate Linux";
    private readonly string _file = Path.Combine(Environment.GetEnvironmentVariable("XDG_CONFIG_HOME") ??
        Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.UserProfile), ".config"), "autostart", "stranslate-linux.desktop");

    public bool IsEnabled => File.Exists(_file) && File.ReadAllText(_file).Contains("X-GNOME-Autostart-enabled=true");

    public void SetEnabled(bool enabled)
    {
        if (enabled == IsEnabled) return;
        if (!File.Exists(Path.Combine(AppContext.BaseDirectory, "libhostfxr.so")))
            throw new InvalidOperationException("请先安装自包含运行包，再修改登录自启。");
        if (File.Exists(_file) && !File.ReadAllText(_file).StartsWith(Marker, StringComparison.Ordinal))
            throw new IOException("同名启动项不是本应用创建的，未覆盖它。");
        var executable = Environment.ProcessPath ?? throw new IOException("无法确定应用程序路径。");
        Directory.CreateDirectory(Path.GetDirectoryName(_file)!);
        // desktop entry 先解码字符串，再解析 Exec 引号；% 是字段占位符。
        var escaped = executable.Replace("\\", "\\\\").Replace("\"", "\\\"").Replace("`", "\\`").Replace("$", "\\$")
            .Replace("\\", "\\\\").Replace("%", "%%");
        File.WriteAllText(_file, $"{Marker}\n[Desktop Entry]\nType=Application\nName=STranslate Linux\nExec=\"{escaped}\" --background\nTerminal=false\nX-GNOME-Autostart-enabled={enabled.ToString().ToLowerInvariant()}\n");
    }
}
