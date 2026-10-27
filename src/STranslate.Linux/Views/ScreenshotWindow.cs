using Avalonia;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Media;
using Avalonia.Media.Imaging;
using Avalonia.Controls.Shapes;

namespace STranslate.Linux.Views;

public sealed class ScreenshotWindow : Window
{
    private readonly Canvas _canvas;
    private readonly Rectangle _selection;
    private readonly Bitmap _bitmap;
    private readonly TaskCompletionSource<PixelRect?> _result = new(TaskCreationOptions.RunContinuationsAsynchronously);
    private Point? _start;
    public Task<PixelRect?> Result => _result.Task;

    public ScreenshotWindow(Bitmap bitmap)
    {
        _bitmap = bitmap;
        Title = "STranslate 框选截图（Esc 取消）";
        SystemDecorations = SystemDecorations.None;
        WindowState = WindowState.FullScreen;
        CanResize = false;
        ShowInTaskbar = false;
        Topmost = true;
        Background = Brushes.Black;
        Cursor = new Cursor(StandardCursorType.Cross);
        _canvas = new Canvas();
        _selection = new Rectangle { Stroke = new SolidColorBrush(Color.Parse("#14B8A6")), StrokeThickness = 2, Fill = new SolidColorBrush(Color.Parse("#2214B8A6")), IsVisible = false };
        _canvas.Children.Add(_selection);
        var hint = new Border
        {
            Background = new SolidColorBrush(Color.Parse("#E6111827")), CornerRadius = new CornerRadius(8), Padding = new Thickness(18,12),
            Child = new TextBlock { Text = "拖动框选文字 · 松开识别 · Esc 取消", Foreground = Brushes.White, FontSize = 16 }
        };
        Canvas.SetLeft(hint, 24); Canvas.SetTop(hint, 24); _canvas.Children.Add(hint);
        Content = new Grid { Children = { new Image { Source = bitmap, Stretch = Stretch.Fill }, _canvas } };
        PointerPressed += OnPressed;
        PointerMoved += OnMoved;
        PointerReleased += OnReleased;
        KeyDown += (_, e) => { if (e.Key == Key.Escape) { _result.TrySetResult(null); Close(); } };
        Closed += (_, _) => _result.TrySetResult(null);
    }

    private void OnPressed(object? sender, PointerPressedEventArgs e)
    {
        if (!e.GetCurrentPoint(this).Properties.IsLeftButtonPressed) return;
        _start = e.GetPosition(this);
        e.Pointer.Capture(this);
        _selection.IsVisible = true;
        UpdateSelection(_start.Value);
    }

    private void OnMoved(object? sender, PointerEventArgs e)
    {
        if (_start is not null) UpdateSelection(e.GetPosition(this));
    }

    private void UpdateSelection(Point end)
    {
        var start = _start!.Value;
        var rect = new Rect(start, end).Normalize();
        Canvas.SetLeft(_selection, rect.X); Canvas.SetTop(_selection, rect.Y);
        _selection.Width = rect.Width; _selection.Height = rect.Height;
    }

    private void OnReleased(object? sender, PointerReleasedEventArgs e)
    {
        if (_start is null) return;
        e.Pointer.Capture(null);
        var rect = new Rect(_start.Value, e.GetPosition(this)).Normalize();
        var x = Math.Clamp((int)Math.Floor(rect.X * _bitmap.PixelSize.Width / Bounds.Width), 0, _bitmap.PixelSize.Width);
        var y = Math.Clamp((int)Math.Floor(rect.Y * _bitmap.PixelSize.Height / Bounds.Height), 0, _bitmap.PixelSize.Height);
        var right = Math.Clamp((int)Math.Ceiling(rect.Right * _bitmap.PixelSize.Width / Bounds.Width), x, _bitmap.PixelSize.Width);
        var bottom = Math.Clamp((int)Math.Ceiling(rect.Bottom * _bitmap.PixelSize.Height / Bounds.Height), y, _bitmap.PixelSize.Height);
        _result.TrySetResult(right - x >= 3 && bottom - y >= 3 ? new PixelRect(x, y, right-x, bottom-y) : null);
        Close();
    }
}
