using System.Text.Json;
using STranslate.Linux.Models;

namespace STranslate.Linux.Services;

public sealed class SettingsStore(string? directory = null)
{
    private static readonly JsonSerializerOptions JsonOptions = new() { WriteIndented = true };
    public string DirectoryPath { get; } = directory ?? Path.Combine(
        Environment.GetEnvironmentVariable("XDG_CONFIG_HOME") ??
        Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.UserProfile), ".config"), "stranslate-linux");

    public AppSettings Load()
    {
        var file = Path.Combine(DirectoryPath, "settings.json");
        if (!File.Exists(file)) return new AppSettings();
        var settings = JsonSerializer.Deserialize<AppSettings>(File.ReadAllText(file))
                       ?? throw new InvalidDataException("配置文件为空，未覆盖原文件。");
        settings.Validate();
        return settings;
    }

    public void Save(AppSettings settings)
    {
        settings.Validate();
        EnsureDirectory();
        var temporary = Path.Combine(DirectoryPath, $".settings-{Guid.NewGuid():N}.tmp");
        try
        {
            // 在写入密钥之前就限制权限；成功写完后替换，保留保存失败时的原配置。
            using (var stream = new FileStream(temporary, new FileStreamOptions
                   {
                       Mode = FileMode.CreateNew, Access = FileAccess.Write,
                       UnixCreateMode = UnixFileMode.UserRead | UnixFileMode.UserWrite
                   }))
                JsonSerializer.Serialize(stream, settings, JsonOptions);
            File.Move(temporary, Path.Combine(DirectoryPath, "settings.json"), true);
        }
        finally
        {
            if (File.Exists(temporary)) File.Delete(temporary);
        }
    }

    public void Log(string operation, string detail)
    {
        // 日志调用者只传阶段、状态码、耗时和异常类型，不传原文、译文或服务响应正文。
        try
        {
            EnsureDirectory();
            var file = Path.Combine(DirectoryPath, "application.log");
            if (File.Exists(file) && new FileInfo(file).Length > 1_048_576)
                File.Move(file, file + ".previous", true);
            using var stream = new FileStream(file, new FileStreamOptions
            {
                Mode = FileMode.Append, Access = FileAccess.Write,
                UnixCreateMode = UnixFileMode.UserRead | UnixFileMode.UserWrite
            });
            using var writer = new StreamWriter(stream);
            writer.WriteLine($"{DateTimeOffset.Now:O} {operation} {detail}");
        }
        catch (IOException) { Console.Error.WriteLine("无法写入应用日志。"); }
        catch (UnauthorizedAccessException) { Console.Error.WriteLine("应用日志目录不可写。"); }
    }

    private void EnsureDirectory()
    {
        Directory.CreateDirectory(DirectoryPath);
        File.SetUnixFileMode(DirectoryPath, UnixFileMode.UserRead | UnixFileMode.UserWrite | UnixFileMode.UserExecute);
    }
}
