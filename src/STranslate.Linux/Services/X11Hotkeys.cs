using System.Runtime.InteropServices;
using Avalonia;
using Avalonia.Controls;
using STranslate.Linux.Models;

namespace STranslate.Linux.Services;

public enum HotkeyAction { Input, Selection, Screenshot }

public sealed class X11Hotkeys : IDisposable
{
    private readonly object _sync = new();
    private readonly nint _display;
    private readonly nuint _root;
    private readonly Action<HotkeyAction> _trigger;
    private readonly CancellationTokenSource _stop = new();
    private readonly Thread _thread;
    private readonly XErrorHandler _handler;
    private readonly nint _previousHandler;
    private readonly uint _numLock;
    private readonly HashSet<uint> _pressed = [];
    private List<Binding> _bindings = [];
    private int _registrationError;
    private sealed record Binding(HotkeyAction Action, int KeyCode, uint Modifiers, string Description);

    internal string IdleBindings => FormatBindings(_numLock, _bindings);

    /// <summary>启动器只解析用户配置，进入待机后由原生后台抢占对应键码。</summary>
    internal static string GetIdleBindings(AppSettings settings)
    {
        var display = OpenDisplay();
        try
        {
            return FormatBindings(FindNumLock(display), ParseBindings(display, settings));
        }
        finally { Native.XCloseDisplay(display); }
    }

    /// <summary>传给后台的键码来自启动配置或刚刚成功注册的绑定。</summary>
    private static string FormatBindings(uint numLock, List<Binding> bindings) =>
        $"{numLock} " + string.Join(' ', bindings.Select(key => $"{key.KeyCode} {key.Modifiers}"));

    /// <summary>热键需要真实的 X11 键盘映射，启动器与界面使用相同的会话约束。</summary>
    private static nint OpenDisplay()
    {
        if (Environment.GetEnvironmentVariable("XDG_SESSION_TYPE") != "x11")
            throw new NotSupportedException("全局快捷键和取词目前仅支持 X11 会话。");
        var display = Native.XOpenDisplay(0);
        if (display == 0) throw new IOException("无法连接 X11 桌面。");
        return display;
    }

    /// <summary>界面运行期间由原有热键线程接管注册，支持设置页即时校验和回滚。</summary>
    public X11Hotkeys(Action<HotkeyAction> trigger)
    {
        _trigger = trigger;
        _display = OpenDisplay();
        _root = Native.XDefaultRootWindow(_display);
        _numLock = FindNumLock(_display);
        _handler = HandleXError;
        _previousHandler = Native.XSetErrorHandler(Marshal.GetFunctionPointerForDelegate(_handler));
        Native.XkbSetDetectableAutoRepeat(_display, 1, out _);
        _thread = new Thread(ReadEvents) { IsBackground = true, Name = "STranslate hotkeys" };
        _thread.Start();
    }

    /// <summary>键码顺序与原生后台的输入、取词、截图三个动作一致。</summary>
    private static List<Binding> ParseBindings(nint display, AppSettings settings)
    {
        var bindings = new List<Binding>
        {
            Parse(display, HotkeyAction.Input, settings.InputHotkey),
            Parse(display, HotkeyAction.Selection, settings.SelectionHotkey),
            Parse(display, HotkeyAction.Screenshot, settings.OcrHotkey)
        };
        if (bindings.Select(x => (x.KeyCode, x.Modifiers)).Distinct().Count() != bindings.Count)
            throw new ArgumentException("三个全局快捷键不能相同。");
        return bindings;
    }

    /// <summary>更换热键时保留上一组绑定，任一新组合被占用即整组回滚。</summary>
    public void SetBindings(AppSettings settings)
    {
        lock (_sync)
        {
            var requested = ParseBindings(_display, settings);
            var previous = _bindings;
            Ungrab();
            foreach (var binding in requested)
            {
                _registrationError = 0;
                Grab(binding);
                Native.XSync(_display, 0);
                if (_registrationError != 0)
                {
                    Ungrab();
                    foreach (var old in previous) Grab(old);
                    Native.XSync(_display, 0);
                    throw new InvalidOperationException($"快捷键 {binding.Description} 已被占用或无法注册，请更换组合。");
                }
            }
            _bindings = requested;
            _pressed.Clear();
        }
    }

    public PixelPoint GetPointerPosition()
    {
        lock (_sync)
        {
            Native.XQueryPointer(_display, _root, out _, out _, out var x, out var y, out _, out _, out _);
            return new PixelPoint(x, y);
        }
    }

    public void FocusWindow(Window window)
    {
        // 全局操作没有 Avalonia 窗口内的输入时间戳，向窗口管理器明确请求用户触发的激活。
        lock (_sync)
        {
            var message = new XEvent
            {
                Type = 33, Display = _display, Window = (nuint)window.TryGetPlatformHandle()!.Handle,
                MessageType = Native.XInternAtom(_display, "_NET_ACTIVE_WINDOW", 0), Format = 32, Data0 = 2
            };
            Native.XSendEvent(_display, _root, 0, (1L << 19) | (1L << 20), ref message);
            Native.XSync(_display, 0);
        }
    }

    /// <summary>用同一套别名和修饰键规则解析待机与前台快捷键。</summary>
    private static Binding Parse(nint display, HotkeyAction action, string gesture)
    {
        var parts = gesture.Split('+', StringSplitOptions.TrimEntries | StringSplitOptions.RemoveEmptyEntries);
        if (parts.Length < 2) throw new ArgumentException($"快捷键 {gesture} 需要 Ctrl、Alt 或 Super 修饰键。");
        uint modifiers = 0;
        foreach (var part in parts[..^1])
            modifiers |= part.ToLowerInvariant() switch
            {
                "ctrl" or "control" => 4u, "alt" => 8u, "shift" => 1u, "super" => 64u,
                _ => throw new ArgumentException($"无法识别快捷键修饰键：{part}")
            };
        if ((modifiers & (4u | 8u | 64u)) == 0) throw new ArgumentException("全局快捷键不能只使用 Shift。");
        var key = parts[^1];
        var name = key.ToLowerInvariant() switch
        {
            "space" => "space", "enter" => "Return", "esc" or "escape" => "Escape", "tab" => "Tab",
            _ => key.Length == 1 ? key.ToLowerInvariant() : key
        };
        var symbol = Native.XStringToKeysym(name);
        var code = Native.XKeysymToKeycode(display, symbol);
        if (symbol == 0 || code == 0) throw new ArgumentException($"无法识别快捷键按键：{key}");
        return new Binding(action, code, modifiers, gesture);
    }

    private void Grab(Binding binding)
    {
        foreach (var extra in new uint[] { 0, 2, _numLock, _numLock | 2 }.Distinct())
            Native.XGrabKey(_display, binding.KeyCode, binding.Modifiers | extra, _root, 0, 1, 1);
    }

    private void Ungrab()
    {
        Native.XUngrabKey(_display, 0, 1u << 15, _root);
        Native.XSync(_display, 0);
    }

    private void ReadEvents()
    {
        while (!_stop.IsCancellationRequested)
        {
            HotkeyAction? action = null;
            lock (_sync)
            {
                if (Native.XPending(_display) > 0)
                {
                    Native.XNextEvent(_display, out var evt);
                    if (evt.Type == 3) _pressed.Remove(evt.KeyCode);
                    if (evt.Type == 2 && _pressed.Add(evt.KeyCode))
                        action = _bindings.FirstOrDefault(x => x.KeyCode == evt.KeyCode &&
                            x.Modifiers == (evt.State & ~(2u | _numLock)))?.Action;
                }
            }
            if (action is { } selected) _trigger(selected);
            _stop.Token.WaitHandle.WaitOne(15);
        }
    }

    /// <summary>Num Lock 的修饰位由当前 X11 键盘映射决定。</summary>
    private static uint FindNumLock(nint display)
    {
        var mapping = Native.XGetModifierMapping(display);
        try
        {
            var map = Marshal.PtrToStructure<ModifierMap>(mapping);
            var keys = new byte[8 * map.MaxKeys];
            Marshal.Copy(map.Keys, keys, 0, keys.Length);
            var numLock = Native.XKeysymToKeycode(display, Native.XStringToKeysym("Num_Lock"));
            var index = Array.IndexOf(keys, numLock);
            return index >= 0 ? 1u << (index / map.MaxKeys) : 0;
        }
        finally { Native.XFreeModifiermap(mapping); }
    }

    private int HandleXError(nint display, nint error)
    {
        // Xlib 错误处理器是进程级的，只消费本连接的注册错误，其余交回 Avalonia 原处理器。
        if (display == _display) { _registrationError = Marshal.PtrToStructure<XError>(error).Code; return 0; }
        return _previousHandler == 0 ? 0 : Marshal.GetDelegateForFunctionPointer<XErrorHandler>(_previousHandler)(display, error);
    }

    public void Dispose()
    {
        _stop.Cancel();
        _thread.Join();
        lock (_sync)
        {
            Ungrab();
            Native.XSetErrorHandler(_previousHandler);
            Native.XCloseDisplay(_display);
        }
        _stop.Dispose();
    }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int XErrorHandler(nint display, nint error);
    [StructLayout(LayoutKind.Sequential)] private struct ModifierMap { public int MaxKeys; public nint Keys; }
    [StructLayout(LayoutKind.Sequential)] private struct XError
    { public int Type; public nint Display; public nuint Resource; public nuint Serial; public byte Code, Request, Minor; }
    // Xlib 的联合体偏移按目标 Linux x64 ABI 定义；更换架构必须重新核对。
    [StructLayout(LayoutKind.Explicit, Size = 192)] private struct XEvent
    {
        [FieldOffset(0)] public int Type;
        [FieldOffset(24)] public nint Display;
        [FieldOffset(32)] public nuint Window;
        [FieldOffset(40)] public nuint MessageType;
        [FieldOffset(48)] public int Format;
        [FieldOffset(56)] public nint Data0;
        [FieldOffset(80)] public uint State;
        [FieldOffset(84)] public uint KeyCode;
    }
    private static class Native
    {
        private const string Library = "libX11.so.6";
        [DllImport(Library)] internal static extern nint XOpenDisplay(nint name);
        [DllImport(Library)] internal static extern int XCloseDisplay(nint display);
        [DllImport(Library)] internal static extern nuint XDefaultRootWindow(nint display);
        [DllImport(Library)] internal static extern nuint XStringToKeysym(string name);
        [DllImport(Library)] internal static extern byte XKeysymToKeycode(nint display, nuint keysym);
        [DllImport(Library)] internal static extern int XGrabKey(nint display, int code, uint modifiers, nuint window, int ownerEvents, int pointerMode, int keyboardMode);
        [DllImport(Library)] internal static extern int XUngrabKey(nint display, int code, uint modifiers, nuint window);
        [DllImport(Library)] internal static extern int XSync(nint display, int discard);
        [DllImport(Library)] internal static extern nuint XInternAtom(nint display, string name, int onlyIfExists);
        [DllImport(Library)] internal static extern int XSendEvent(nint display, nuint window, int propagate, long eventMask, ref XEvent message);
        [DllImport(Library)] internal static extern int XPending(nint display);
        [DllImport(Library)] internal static extern int XNextEvent(nint display, out XEvent evt);
        [DllImport(Library)] internal static extern nint XSetErrorHandler(nint handler);
        [DllImport(Library)] internal static extern nint XGetModifierMapping(nint display);
        [DllImport(Library)] internal static extern int XFreeModifiermap(nint map);
        [DllImport(Library)] internal static extern int XkbSetDetectableAutoRepeat(nint display, int enabled, out int supported);
        [DllImport(Library)] internal static extern int XQueryPointer(nint display, nuint window, out nuint root, out nuint child, out int rootX, out int rootY, out int winX, out int winY, out uint mask);
    }
}
