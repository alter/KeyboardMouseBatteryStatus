using Microsoft.Win32;

namespace BatteryMonitor;

public static class AutoStart
{
    const string RunKey = @"Software\Microsoft\Windows\CurrentVersion\Run";
    const string ValueName = "BatteryMonitor";

    /// <summary>Идемпотентно прописывает текущий exe в автозапуск пользователя.</summary>
    public static void Register()
    {
        try
        {
            string exe = Application.ExecutablePath;
            using var key = Registry.CurrentUser.OpenSubKey(RunKey, writable: true);
            if (key is not null && (key.GetValue(ValueName) as string) != $"\"{exe}\"")
                key.SetValue(ValueName, $"\"{exe}\"");
        }
        catch
        {
            // не критично — просто не будет автозапуска
        }
    }
}
