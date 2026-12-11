using System.Runtime.InteropServices;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Interop;
using System.Windows.Media;
using System.Windows.Threading;

namespace LittleHippoDesktop;

internal sealed class PetWindow : Window
{
    private enum Motion { Idle, Greeting, BellyRub, Showcase, Drag }

    private readonly PetArtwork _art;
    private readonly Image _pet = new() { Stretch = Stretch.Fill, Cursor = Cursors.Hand };
    private readonly DispatcherTimer _timer = new(DispatcherPriority.Render);
    private readonly BellyRubGesture _rub = new();
    private Pose[] _poses;
    private Motion _motion;
    private int _poseIndex;
    private bool _pressed;
    private bool _dragging;
    private NativePoint _pressCursor;
    private NativeRect _pressWindow;
    private Vector _dragThreshold;
    private int _lastDragX;

    public PetWindow(PetArtwork art)
    {
        _art = art;
        _poses = art.Idle;
        Title = "Little Hippo";
        Width = PetArtwork.CellWidth;
        Height = PetArtwork.CellHeight;
        WindowStyle = WindowStyle.None;
        ResizeMode = ResizeMode.NoResize;
        AllowsTransparency = true;
        Background = Brushes.Transparent;
        ShowInTaskbar = false;
        Topmost = true;
        UseLayoutRounding = true;
        WindowStartupLocation = WindowStartupLocation.Manual;
        var workArea = SystemParameters.WorkArea;
        Left = workArea.Right - Width - 32;
        Top = workArea.Bottom - Height - 18;
        Content = _pet;

        var menu = new ContextMenu();
        menu.Items.Add(MenuAction("Play All Moves", () => Play(_art.AllMoves, Motion.Showcase)));
        menu.Items.Add(MenuAction("Rub Belly", () => Play(_art.RubBelly, Motion.BellyRub)));
        menu.Items.Add(new Separator());
        menu.Items.Add(MenuAction("Exit", Close));
        ContextMenu = menu;

        _timer.Tick += AdvancePose;
        Loaded += (_, _) => Play(_art.Idle, Motion.Idle);
        Closed += (_, _) => _timer.Stop();
        PreviewMouseLeftButtonDown += StartPress;
        PreviewMouseLeftButtonUp += EndPress;
        PreviewMouseMove += MovePointer;
        MouseLeave += (_, _) => _rub.Reset();
        LostMouseCapture += (_, _) => CancelPress();
        PreviewKeyDown += OnKeyDown;
    }

    private static MenuItem MenuAction(string title, Action action)
    {
        var item = new MenuItem { Header = title };
        item.Click += (_, _) => action();
        return item;
    }

    private void Play(Pose[] poses, Motion motion)
    {
        _poses = poses;
        _motion = motion;
        _poseIndex = 0;
        _rub.Reset();
        RenderPose();
    }

    private void RenderPose()
    {
        var pose = _poses[_poseIndex];
        _pet.Source = pose.Image;
        _timer.Stop();
        _timer.Interval = pose.Duration;
        _timer.Start();
    }

    private void AdvancePose(object? sender, EventArgs e)
    {
        _poseIndex++;
        if (_poseIndex < _poses.Length)
        {
            RenderPose();
        }
        else if (_motion is Motion.Idle or Motion.Drag)
        {
            _poseIndex = 0;
            RenderPose();
        }
        else
        {
            Play(_art.Idle, Motion.Idle);
        }
    }

    private void StartPress(object sender, MouseButtonEventArgs e)
    {
        if (!GetCursorPos(out _pressCursor) || !GetWindowRect(new WindowInteropHelper(this).Handle, out _pressWindow))
        {
            return;
        }

        var dpi = VisualTreeHelper.GetDpi(this);
        _dragThreshold = new Vector(SystemParameters.MinimumHorizontalDragDistance * dpi.DpiScaleX,
            SystemParameters.MinimumVerticalDragDistance * dpi.DpiScaleY);
        _lastDragX = _pressCursor.X;
        _rub.Reset();
        _pressed = CaptureMouse();
        e.Handled = _pressed;
    }

    private void MovePointer(object sender, MouseEventArgs e)
    {
        if (_pressed)
        {
            MoveOnDesktop();
        }
        else if (_motion == Motion.Idle && _rub.Move(e.GetPosition(this), Environment.TickCount64))
        {
            Play(_art.RubBelly, Motion.BellyRub);
        }
    }

    private void MoveOnDesktop()
    {
        if (!GetCursorPos(out var cursor))
        {
            return;
        }

        var x = cursor.X - _pressCursor.X;
        var y = cursor.Y - _pressCursor.Y;
        if (!_dragging && Math.Abs(x) < _dragThreshold.X && Math.Abs(y) < _dragThreshold.Y)
        {
            return;
        }

        if (!_dragging)
        {
            _dragging = true;
            var firstPose = x < 0 ? _art.RunLeft : x > 0 ? _art.RunRight : _art.Idle;
            Play(firstPose, Motion.Drag);
        }

        var horizontalStep = cursor.X - _lastDragX;
        if (Math.Abs(horizontalStep) >= 2)
        {
            var track = horizontalStep < 0 ? _art.RunLeft : _art.RunRight;
            if (_poses != track)
            {
                _poses = track;
                _poseIndex %= track.Length;
                RenderPose();
            }
            _lastDragX = cursor.X;
        }

        const uint noSize = 0x0001;
        const uint noZOrder = 0x0004;
        const uint noActivate = 0x0010;
        SetWindowPos(new WindowInteropHelper(this).Handle, IntPtr.Zero, _pressWindow.Left + x,
            _pressWindow.Top + y, 0, 0, noSize | noZOrder | noActivate);
    }

    private void EndPress(object sender, MouseButtonEventArgs e)
    {
        if (!_pressed)
        {
            return;
        }

        var wasDragging = _dragging;
        _pressed = false;
        _dragging = false;
        ReleaseMouseCapture();
        e.Handled = true;

        if (wasDragging)
        {
            Play(_art.Idle, Motion.Idle);
        }
        else if (_motion != Motion.Greeting)
        {
            Play(_art.GreetAndRoll, Motion.Greeting);
        }
    }

    private void CancelPress()
    {
        _pressed = false;
        if (_dragging)
        {
            _dragging = false;
            Play(_art.Idle, Motion.Idle);
        }
    }

    private void OnKeyDown(object sender, KeyEventArgs e)
    {
        if (e.Key == Key.Escape)
        {
            Close();
            e.Handled = true;
        }
        else if (e.Key is Key.Enter or Key.Space && _motion != Motion.Greeting)
        {
            Play(_art.GreetAndRoll, Motion.Greeting);
            e.Handled = true;
        }
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct NativePoint { public int X, Y; }

    [StructLayout(LayoutKind.Sequential)]
    private struct NativeRect { public int Left, Top, Right, Bottom; }

    [DllImport("user32.dll")]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool GetCursorPos(out NativePoint position);

    [DllImport("user32.dll")]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool GetWindowRect(IntPtr window, out NativeRect bounds);

    [DllImport("user32.dll")]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool SetWindowPos(IntPtr window, IntPtr insertAfter, int x, int y,
        int width, int height, uint flags);
}
