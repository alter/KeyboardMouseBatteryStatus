using HidSharp;

namespace BatteryMonitor.Devices;

/// <summary>
/// Минимальный клиент Logitech HID++ 2.0 поверх длинных репортов
/// (Report ID 0x11, 20 байт). Работает с устройством, подключённым
/// напрямую (device index 0xFF), — как K380 по Bluetooth.
/// </summary>
public sealed class HidPP20 : IDisposable
{
    const byte LongReportId = 0x11;
    const byte DeviceIndex = 0xFF;
    const byte SoftwareId = 0x0A;
    const int ReportLength = 20;

    readonly HidStream _stream;

    public static Action<string>? Log;

    public HidPP20(HidStream stream)
    {
        _stream = stream;
        _stream.ReadTimeout = 2000;
        _stream.WriteTimeout = 1000;
    }

    public void Dispose() => _stream.Dispose();

    /// <summary>IRoot.Ping — проверяет, что устройство отвечает и говорит на HID++ ≥ 2.0.</summary>
    public bool Ping()
    {
        var resp = Call(featureIndex: 0x00, functionId: 1, parameters: [0x00, 0x00, 0xAA]);
        if (resp is null) return false;
        int major = resp[0];
        Log?.Invoke($"HID++: версия протокола {major}.{resp[1]}");
        return major >= 2;
    }

    /// <summary>IRoot.GetFeature — индекс фичи в таблице устройства, 0 если не поддерживается.</summary>
    public byte GetFeatureIndex(ushort featureId)
    {
        var resp = Call(0x00, 0, [(byte)(featureId >> 8), (byte)(featureId & 0xFF)]);
        return resp?[0] ?? 0;
    }

    /// <summary>
    /// Вызов функции фичи. Возвращает 16 байт параметров ответа или null
    /// (таймаут / ошибка устройства).
    /// </summary>
    public byte[]? Call(byte featureIndex, byte functionId, byte[] parameters)
    {
        byte cmd = (byte)((functionId << 4) | SoftwareId);

        var request = new byte[ReportLength];
        request[0] = LongReportId;
        request[1] = DeviceIndex;
        request[2] = featureIndex;
        request[3] = cmd;
        parameters.CopyTo(request, 4);

        _stream.Write(request);

        var deadline = DateTime.UtcNow.AddMilliseconds(2500);
        var buf = new byte[64];
        while (DateTime.UtcNow < deadline)
        {
            int n;
            try { n = _stream.Read(buf); }
            catch (TimeoutException) { return null; }
            if (n < 5 || buf[0] != LongReportId || buf[1] != DeviceIndex)
                continue;

            // Ошибка HID++ 2.0: [0x11, idx, 0xFF, featIdx, cmd, errCode, ...]
            if (buf[2] == 0xFF && buf[3] == featureIndex && buf[4] == cmd)
            {
                Log?.Invoke($"HID++: ошибка устройства, код 0x{buf[5]:X2} (feat {featureIndex}, func {functionId})");
                return null;
            }

            if (buf[2] == featureIndex && buf[3] == cmd)
                return buf[4..ReportLength];

            // чужая нотификация — пропускаем и читаем дальше
        }
        return null;
    }
}
