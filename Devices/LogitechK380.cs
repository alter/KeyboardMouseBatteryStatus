using HidSharp;

namespace BatteryMonitor.Devices;

/// <summary>
/// Logitech K380 по Bluetooth (VID 0x046D, PID 0xB342).
/// Заряд через HID++ 2.0: фича 0x1000 BATTERY_STATUS,
/// fallback — 0x1004 UNIFIED_BATTERY.
/// </summary>
public sealed class LogitechK380 : IBatteryDevice
{
    const int Vid = 0x046D;
    const int Pid = 0xB342;
    const uint LongCollectionUsage = 0xFF00_0002; // vendor-коллекция длинных репортов HID++

    const ushort FeatBatteryStatus = 0x1000;
    const ushort FeatUnifiedBattery = 0x1004;

    public string Name => "Клавиатура";

    public static Action<string>? Log;

    // Индексы фич стабильны для конкретной прошивки — кешируем между опросами
    byte _battStatusIndex;
    byte _unifiedIndex;
    bool _featuresResolved;

    public BatteryReading? TryRead()
    {
        try
        {
            var device = FindDevice();
            if (device is null)
            {
                Log?.Invoke("K380: устройство не найдено (Bluetooth выключен / не сопряжено)");
                return null;
            }

            if (!device.TryOpen(out HidStream stream))
            {
                Log?.Invoke("K380: не удалось открыть HID-поток");
                return null;
            }

            using var hidpp = new HidPP20(stream);

            if (!_featuresResolved)
            {
                if (!hidpp.Ping())
                {
                    Log?.Invoke("K380: нет ответа на ping (спит?)");
                    return null;
                }
                _battStatusIndex = hidpp.GetFeatureIndex(FeatBatteryStatus);
                _unifiedIndex = hidpp.GetFeatureIndex(FeatUnifiedBattery);
                _featuresResolved = true;
                Log?.Invoke($"K380: индекс 0x1000 = {_battStatusIndex}, 0x1004 = {_unifiedIndex}");
            }

            if (_battStatusIndex != 0)
            {
                // GetBatteryLevelStatus: [level %, next level, status]
                var resp = hidpp.Call(_battStatusIndex, 0, []);
                if (resp is not null)
                {
                    int percent = resp[0];
                    bool charging = resp[2] is >= 1 and <= 4;
                    Log?.Invoke($"K380: 0x1000 → {percent}%, status={resp[2]}");
                    if (percent is >= 0 and <= 100)
                        return new BatteryReading(percent, charging, DateTime.Now);
                }
            }

            if (_unifiedIndex != 0)
            {
                // get_status: [state_of_charge %, level flags, charging status]
                var resp = hidpp.Call(_unifiedIndex, 1, []);
                if (resp is not null)
                {
                    int percent = resp[0];
                    bool charging = resp[2] is >= 1 and <= 3;
                    Log?.Invoke($"K380: 0x1004 → {percent}%, status={resp[2]}");
                    if (percent is >= 0 and <= 100)
                        return new BatteryReading(percent, charging, DateTime.Now);
                }
            }

            return null;
        }
        catch (Exception ex)
        {
            Log?.Invoke($"K380: {ex.GetType().Name}: {ex.Message}");
            _featuresResolved = false; // на случай смены прошивки/переподключения
            return null;
        }
    }

    static HidDevice? FindDevice()
    {
        foreach (var dev in DeviceList.Local.GetHidDevices(Vid, Pid))
        {
            try
            {
                var descriptor = dev.GetReportDescriptor();
                foreach (var item in descriptor.DeviceItems)
                    foreach (uint usage in item.Usages.GetAllValues())
                        if (usage == LongCollectionUsage)
                            return dev;
            }
            catch
            {
            }
        }
        return null;
    }
}
