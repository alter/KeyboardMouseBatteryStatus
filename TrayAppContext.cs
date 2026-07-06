using BatteryMonitor.Devices;

namespace BatteryMonitor;

public sealed class TrayAppContext : ApplicationContext
{
    static readonly TimeSpan PollInterval = TimeSpan.FromSeconds(60);
    static readonly TimeSpan StaleAfter = TimeSpan.FromMinutes(30);

    readonly IBatteryDevice _keyboard = new LogitechK380();
    readonly IBatteryDevice _mouse = new MchoseMouse();

    readonly NotifyIcon _trayIcon;
    readonly ToolStripMenuItem _keyboardItem;
    readonly ToolStripMenuItem _mouseItem;
    readonly System.Windows.Forms.Timer _timer;

    BatteryReading? _lastKeyboard;
    BatteryReading? _lastMouse;
    bool _reading;

    public TrayAppContext()
    {
        _keyboardItem = new ToolStripMenuItem("Клавиатура: --") { Enabled = false };
        _mouseItem = new ToolStripMenuItem("Мышь: --") { Enabled = false };
        var exitItem = new ToolStripMenuItem("Выход", null, (_, _) => ExitApp());

        var menu = new ContextMenuStrip();
        menu.Items.AddRange([_keyboardItem, _mouseItem, new ToolStripSeparator(), exitItem]);
        menu.Opening += (_, _) => _ = RefreshAsync();

        _trayIcon = new NotifyIcon
        {
            Icon = IconRenderer.Render(null, null),
            Text = "Battery Monitor",
            ContextMenuStrip = menu,
            Visible = true,
        };

        _timer = new System.Windows.Forms.Timer { Interval = (int)PollInterval.TotalMilliseconds };
        _timer.Tick += (_, _) => _ = RefreshAsync();
        _timer.Start();

        _ = RefreshAsync();
    }

    async Task RefreshAsync()
    {
        if (_reading) return;
        _reading = true;
        try
        {
            var (kbd, mouse) = await Task.Run(() => (_keyboard.TryRead(), _mouse.TryRead()));
            if (kbd is not null) _lastKeyboard = kbd;
            if (mouse is not null) _lastMouse = mouse;
            UpdateUi();
        }
        finally
        {
            _reading = false;
        }
    }

    void UpdateUi()
    {
        var kbd = Current(_lastKeyboard);
        var mouse = Current(_lastMouse);

        _keyboardItem.Text = "Клавиатура: " + Describe(kbd);
        _mouseItem.Text = "Мышь: " + Describe(mouse);

        var oldIcon = _trayIcon.Icon;
        _trayIcon.Icon = IconRenderer.Render(kbd?.Percent, mouse?.Percent);
        oldIcon?.Dispose();

        _trayIcon.Text = $"Клавиатура {Describe(kbd)} · Мышь {Describe(mouse)}";
    }

    /// <summary>Отдаёт кешированное значение, пока оно не протухло (клавиатура спит и т.п.).</summary>
    static BatteryReading? Current(BatteryReading? last) =>
        last is not null && DateTime.Now - last.At < StaleAfter ? last : null;

    static string Describe(BatteryReading? reading) =>
        reading is null ? "--" : reading.Charging ? $"⚡{reading.Percent}%" : $"{reading.Percent}%";

    void ExitApp()
    {
        _timer.Stop();
        _trayIcon.Visible = false;
        _trayIcon.Dispose();
        Application.Exit();
    }
}
