using System.IO.Pipes;
using System.Security.Cryptography;
using System.Text;

namespace STranslate.Linux.Services;

public sealed class SingleInstance : IDisposable
{
    private readonly string _name;
    private readonly FileStream _lock;
    private readonly CancellationTokenSource _stop = new();
    private Task? _listener;
    private bool _ownsLock;

    public SingleInstance(string configDirectory)
    {
        Directory.CreateDirectory(configDirectory);
        File.SetUnixFileMode(configDirectory, UnixFileMode.UserRead | UnixFileMode.UserWrite | UnixFileMode.UserExecute);
        // 不同 X11 会话与独立验收配置互不抢占；同一用户配置在同一桌面只有一个实例。
        var identity = configDirectory + "|" + Environment.GetEnvironmentVariable("DISPLAY");
        _name = "stranslate-" + Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(identity)))[..20];
        _lock = new FileStream(Path.Combine(configDirectory, _name + ".lock"), new FileStreamOptions
        {
            Mode = FileMode.OpenOrCreate, Access = FileAccess.ReadWrite, Share = FileShare.ReadWrite,
            UnixCreateMode = UnixFileMode.UserRead | UnixFileMode.UserWrite
        });
    }

    public bool TryAcquire()
    {
        try { _lock.Lock(0, 1); _ownsLock = true; return true; }
        catch (IOException) { return false; }
    }

    public async Task ActivateExistingAsync()
    {
        using var client = new NamedPipeClientStream(".", _name, PipeDirection.Out);
        await client.ConnectAsync(5000);
    }

    public void Listen(Action activate, Action<Exception> reportError)
    {
        _listener = Task.Run(async () =>
        {
            try
            {
                while (!_stop.IsCancellationRequested)
                {
                    using var pipe = new NamedPipeServerStream(_name, PipeDirection.In, 1,
                        PipeTransmissionMode.Byte, PipeOptions.Asynchronous | PipeOptions.CurrentUserOnly);
                    await pipe.WaitForConnectionAsync(_stop.Token);
                    activate();
                }
            }
            catch (OperationCanceledException) when (_stop.IsCancellationRequested) { }
            catch (Exception exception) { reportError(exception); }
        });
    }

    public void Dispose()
    {
        _stop.Cancel();
        _listener?.GetAwaiter().GetResult();
        if (_ownsLock) _lock.Unlock(0, 1);
        _lock.Dispose();
        _stop.Dispose();
    }
}
