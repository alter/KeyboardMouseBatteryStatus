using System.Drawing.Text;
using System.Runtime.InteropServices;
using Microsoft.Win32;

namespace BatteryMonitor;

/// <summary>
/// Рисует иконку трея 32×32: сверху заряд клавиатуры, снизу — мыши.
/// Владение: возвращённую Icon после установки в NotifyIcon нужно
/// уничтожить через DestroyPrevious (иначе течёт GDI).
/// </summary>
public static class IconRenderer
{
    [DllImport("user32.dll", SetLastError = true)]
    static extern bool DestroyIcon(IntPtr hIcon);

    public static Icon Render(int? keyboardPercent, int? mousePercent)
    {
        bool lightTaskbar = IsTaskbarLight();
        Color normal = lightTaskbar ? Color.Black : Color.White;

        using var bmp = new Bitmap(32, 32);
        using (var g = Graphics.FromImage(bmp))
        {
            g.Clear(Color.Transparent);
            g.TextRenderingHint = TextRenderingHint.SingleBitPerPixelGridFit;
            DrawRow(g, keyboardPercent, y: -1, normal);
            DrawRow(g, mousePercent, y: 15, normal);
        }

        IntPtr hIcon = bmp.GetHicon();
        try
        {
            // Icon.FromHandle не владеет хэндлом — клонируем и сразу освобождаем
            using var tmp = Icon.FromHandle(hIcon);
            return (Icon)tmp.Clone();
        }
        finally
        {
            DestroyIcon(hIcon);
        }
    }

    static void DrawRow(Graphics g, int? percent, int y, Color normal)
    {
        string text = percent?.ToString() ?? "--";
        Color color = percent is <= 20 ? Color.Red : normal;
        float size = text.Length >= 3 ? 12f : 15f;
        using var font = new Font("Segoe UI", size, FontStyle.Bold, GraphicsUnit.Pixel);
        using var brush = new SolidBrush(color);
        var textSize = g.MeasureString(text, font);
        g.DrawString(text, font, brush, (32 - textSize.Width) / 2, y);
    }

    static bool IsTaskbarLight()
    {
        try
        {
            using var key = Registry.CurrentUser.OpenSubKey(
                @"Software\Microsoft\Windows\CurrentVersion\Themes\Personalize");
            return key?.GetValue("SystemUsesLightTheme") is int v && v != 0;
        }
        catch
        {
            return false;
        }
    }
}
