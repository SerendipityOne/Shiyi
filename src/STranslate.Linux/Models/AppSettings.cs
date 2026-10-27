namespace STranslate.Linux.Models;

public enum TranslationDirection { Auto, Chinese, English }

public sealed record AppSettings
{
    public string Endpoint { get; init; } = "https://api.deepseek.com/chat/completions";
    public string Model { get; init; } = "deepseek-v4-flash";
    public string ApiKey { get; init; } = "";
    public TranslationDirection Direction { get; init; }
    public bool IsPinned { get; init; }
    public string InputHotkey { get; init; } = "Ctrl+Alt+Space";
    public string SelectionHotkey { get; init; } = "Ctrl+Alt+G";
    public string OcrHotkey { get; init; } = "Ctrl+Alt+O";

    /// <summary>配置是用户输入边界；只允许 HTTPS，回环 HTTP 用于本地兼容服务和验收。</summary>
    public void Validate()
    {
        if (!Uri.TryCreate(Endpoint, UriKind.Absolute, out var uri) ||
            !(uri.Scheme == "https" || uri.Scheme == "http" && uri.IsLoopback) ||
            !string.IsNullOrEmpty(uri.UserInfo) || !string.IsNullOrEmpty(uri.Fragment))
            throw new ArgumentException("接口地址必须是完整 HTTPS 地址（本机回环地址可用 HTTP）。");
        if (string.IsNullOrWhiteSpace(Model)) throw new ArgumentException("请填写模型名称。");
        if (!Enum.IsDefined(Direction)) throw new ArgumentException("翻译方向无效。");
    }
}
