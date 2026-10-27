using System.Diagnostics;

namespace STranslate.Linux.Services;

public static class ProcessRunner
{
    /// <summary>仅通过参数列表调用现有本机工具；取消时终止本次子进程。</summary>
    public static async Task<string> RunAsync(string command, IEnumerable<string> arguments, CancellationToken token)
    {
        var start = new ProcessStartInfo(command)
        {
            UseShellExecute = false, RedirectStandardOutput = true, RedirectStandardError = true,
            CreateNoWindow = true
        };
        foreach (var argument in arguments) start.ArgumentList.Add(argument);
        using var process = Process.Start(start) ?? throw new IOException($"无法启动 {command}。");
        var output = process.StandardOutput.ReadToEndAsync();
        var error = process.StandardError.ReadToEndAsync();
        try { await process.WaitForExitAsync(token); }
        catch (OperationCanceledException)
        {
            try { if (!process.HasExited) process.Kill(true); }
            catch (InvalidOperationException) { /* 取消与子进程正常结束可能同时发生。 */ }
            await process.WaitForExitAsync();
            throw;
        }
        var result = await output;
        var diagnostic = await error;
        if (process.ExitCode != 0)
            throw new IOException($"{command} 执行失败（{process.ExitCode}）。{diagnostic.Trim()[..Math.Min(diagnostic.Trim().Length, 180)]}");
        return result;
    }
}
