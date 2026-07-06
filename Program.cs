using System.Runtime.InteropServices;
using BatteryMonitor.Devices;

namespace BatteryMonitor;

static class Program
{
    [DllImport("kernel32.dll")]
    static extern bool AttachConsole(int pid);

    [STAThread]
    static void Main(string[] args)
    {
        if (args.Contains("--probe"))
        {
            RunProbe();
            return;
        }

        if (args.Contains("--sniff"))
        {
            AttachConsole(-1);
            Console.WriteLine();
            MchoseMouse.Log = s => Console.WriteLine(s);
            MchoseMouse.Sniff();
            return;
        }

        using var mutex = new Mutex(true, @"Global\BatteryMonitorTray", out bool createdNew);
        if (!createdNew) return; // уже запущен

        ApplicationConfiguration.Initialize();
        AutoStart.Register();
        Application.Run(new TrayAppContext());
    }

    /// <summary>Диагностика из консоли: BatteryMonitor.exe --probe</summary>
    static void RunProbe()
    {
        AttachConsole(-1); // подцепиться к консоли, из которой запустили (WinExe своей не имеет)
        Console.WriteLine();

        MchoseMouse.Log = s => Console.WriteLine("  " + s);
        LogitechK380.Log = s => Console.WriteLine("  " + s);
        HidPP20.Log = s => Console.WriteLine("  " + s);

        foreach (IBatteryDevice dev in new IBatteryDevice[] { new MchoseMouse(), new LogitechK380() })
        {
            Console.WriteLine($"=== {dev.Name} ===");
            var reading = dev.TryRead();
            Console.WriteLine(reading is null
                ? "  результат: недоступно"
                : $"  результат: {reading.Percent}%{(reading.Charging ? " (заряжается)" : "")}");
            Console.WriteLine();
        }
    }
}
