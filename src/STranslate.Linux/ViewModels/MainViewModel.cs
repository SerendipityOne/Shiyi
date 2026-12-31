using System.Diagnostics;
using System.Text;
using CommunityToolkit.Mvvm.ComponentModel;
using CommunityToolkit.Mvvm.Input;
using STranslate.Linux.Models;
using STranslate.Linux.Services;

namespace STranslate.Linux.ViewModels;

public partial class MainViewModel : ObservableObject
{
    private readonly TranslationClient _client;
    private readonly SettingsStore _store;
    private CancellationTokenSource? _request;
    private AppSettings _settings;
    [ObservableProperty] private string _input = "";
    [ObservableProperty] private string _output = "";
    [ObservableProperty] private string _status = "输入文字，或使用快捷键取词和截图。";
    [ObservableProperty] private bool _isBusy;
    [ObservableProperty] private int _directionIndex;
    [ObservableProperty] private bool _isPinned;
    public string SubmitLabel => IsBusy ? "停止" : "翻译";
    public IRelayCommand SubmitCommand { get; }
    public AppSettings Settings => _settings;

    public MainViewModel(TranslationClient client, SettingsStore store, AppSettings settings)
    {
        _client = client;
        _store = store;
        _settings = settings;
        _directionIndex = (int)settings.Direction;
        _isPinned = settings.IsPinned;
        if (string.IsNullOrWhiteSpace(settings.ApiKey)) _status = "请先打开设置，填写 API Key。";
        SubmitCommand = new RelayCommand(() => { if (IsBusy) Stop(); else _ = TranslateAsync(); });
    }

    /// <summary>合并已缓冲的译文片段，等待网络数据前刷新，减少整段字符串分配和文本重排。</summary>
    public async Task TranslateAsync(string? capturedText = null)
    {
        if (capturedText is not null) Input = capturedText;
        var previous = _request;
        previous?.Cancel();
        using var request = new CancellationTokenSource();
        _request = request;
        IsBusy = true;
        Output = "";
        Status = "正在翻译…";
        var elapsed = Stopwatch.StartNew();
        var output = new StringBuilder();
        _store.Log("translation.start", _settings.Direction.ToString());
        try
        {
            await using var chunks = _client.TranslateAsync(Input, _settings, request.Token).GetAsyncEnumerator();
            var hasNext = chunks.MoveNextAsync();
            while (await hasNext)
            {
                // 用户可能在流式返回时再次按热键；取消后的旧结果不得进入新会话。
                if (!ReferenceEquals(_request, request)) return;
                output.Append(chunks.Current);
                // 同步读到的片段可继续合并，异步等待前先显示全部已收到的文字。
                hasNext = chunks.MoveNextAsync();
                if (!hasNext.IsCompleted && output.Length != Output.Length) Output = output.ToString();
            }
            if (ReferenceEquals(_request, request)) Status = $"翻译完成 · {elapsed.Elapsed.TotalSeconds:F1} 秒";
        }
        catch (OperationCanceledException)
        {
            if (ReferenceEquals(_request, request))
                Status = request.IsCancellationRequested ? "已停止，已显示部分可复制。" : "请求超时，译文可能不完整。";
        }
        catch (Exception exception)
        {
            if (ReferenceEquals(_request, request)) ReportError(exception);
        }
        finally
        {
            _store.Log("translation.end", $"elapsed_ms={elapsed.ElapsedMilliseconds}");
            if (ReferenceEquals(_request, request))
            {
                // 正常结束、停止和断流都要保留最后一次刷新后收到的文字。
                if (output.Length != Output.Length) Output = output.ToString();
                _request = null;
                IsBusy = false;
            }
        }
    }

    public void Stop() => _request?.Cancel();
    public void UpdateSettings(AppSettings settings) => _settings = settings;

    [RelayCommand]
    private void RemoveLineBreaks() => Input = Input.ReplaceLineEndings("");

    public void ReportError(Exception exception)
    {
        Status = exception is System.Text.Json.JsonException
            ? "服务返回了无法解析的数据；当前译文可能不完整。"
            : exception.Message;
        _store.Log("operation.error", exception is HttpRequestException http
            ? $"HttpRequestException status={http.StatusCode}" : exception.GetType().Name);
    }

    partial void OnIsBusyChanged(bool value) => OnPropertyChanged(nameof(SubmitLabel));
    partial void OnDirectionIndexChanged(int value)
    {
        if (value < 0) return;
        _settings = _settings with { Direction = (TranslationDirection)value };
        SavePreferences();
    }
    partial void OnIsPinnedChanged(bool value)
    {
        _settings = _settings with { IsPinned = value };
        SavePreferences();
    }
    private void SavePreferences()
    {
        try { _store.Save(_settings); }
        catch (Exception exception) { ReportError(exception); }
    }
}
