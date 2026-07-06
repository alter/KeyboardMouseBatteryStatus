using HidSharp;

namespace BatteryMonitor.Devices;

/// <summary>
/// MCHOSE A5 V2 Ultra через 2.4GHz донгл (VID 0x41E4, PID 0x1102).
/// Протокол: feature reports на vendor-коллекции UsagePage 0xFF01,
/// Report ID 0x11, payload кодируется XOR 0xFF (реверс из 0xTosz/mousewatch).
/// </summary>
public sealed class MchoseMouse : IBatteryDevice
{
    const int Vid = 0x41E4;
    const int Pid = 0x1102;
    const uint TargetUsage = 0xFF01_0001; // (usage page << 16) | usage
    const byte ReportId = 0x11;
    const byte CmdGetStatus = 0x06;

    public string Name => "Мышь";

    public static Action<string>? Log;

    public BatteryReading? TryRead()
    {
        try
        {
            var device = FindDevice();
            if (device is null)
            {
                Log?.Invoke("MCHOSE: устройство не найдено (донгл вынут?)");
                return null;
            }

            if (!device.TryOpen(out HidStream stream))
            {
                Log?.Invoke("MCHOSE: не удалось открыть HID-поток");
                return null;
            }

            using (stream)
            {
                int len = device.GetMaxFeatureReportLength();

                var request = new byte[len];
                request[0] = ReportId;
                // 20-байтный payload кодируется XOR 0xFF; паддинг до len не кодируется
                request[1] = CmdGetStatus ^ 0xFF;
                for (int i = 2; i <= 20; i++) request[i] = 0xFF; // 0x00 ^ 0xFF

                stream.SetFeature(request);

                // Ответ появляется в feature-буфере асинхронно (~100 мс); до того
                // буфер может держать нули или мусор от прошлой транзакции — ретраим.
                for (int attempt = 0; attempt < 6; attempt++)
                {
                    Thread.Sleep(100);
                    var response = new byte[len];
                    response[0] = ReportId;
                    stream.GetFeature(response);

                    var reading = ParseStatus(response);
                    if (reading is not null)
                    {
                        Log?.Invoke($"MCHOSE: {reading.Percent}%{(reading.Charging ? " (заряжается)" : "")}, попытка {attempt + 1}");
                        return reading;
                    }
                    Log?.Invoke($"MCHOSE: попытка {attempt + 1}: {Convert.ToHexString(response[..24])}...");
                }

                Log?.Invoke("MCHOSE: валидный ответ не получен за 6 попыток");
                return null;
            }
        }
        catch (Exception ex)
        {
            Log?.Invoke($"MCHOSE: {ex.GetType().Name}: {ex.Message}");
            return null;
        }
    }

    /// <summary>
    /// Разбирает feature-буфер со статусом. Устройство отдаёт его то в
    /// XOR-0xFF-кодировке, то открытым текстом (наблюдалось на A5 V2 Ultra) —
    /// вариант определяем по эху команды в байте 1.
    /// Раскладка полей (после эха): VID LE(0-1), внутренний PID мыши LE(2-3),
    /// прошивка(4-7), статус подключения(8), заряд %(9), зарядка(10).
    /// </summary>
    static BatteryReading? ParseStatus(byte[] response)
    {
        if (response.Length < 13 || response[0] != ReportId) return null;

        byte mask;
        if (response[1] == (CmdGetStatus ^ 0xFF)) mask = 0xFF;   // закодированный вариант
        else if (response[1] == CmdGetStatus) mask = 0x00;       // открытый вариант
        else return null;

        var f = new byte[11];
        for (int i = 0; i < f.Length; i++) f[i] = (byte)(response[i + 2] ^ mask);

        int vid = f[0] | (f[1] << 8);
        int innerPid = f[2] | (f[3] << 8);
        if (vid != Vid || innerPid == 0) return null; // буфер ещё не заполнен / чужие данные

        int percent = f[9];
        if (percent > 100) return null;
        return new BatteryReading(percent, f[10] != 0, DateTime.Now);
    }

    /// <summary>
    /// Глубокая диагностика: слушает input-репорты, шлёт CMD_GET_STATUS,
    /// дампит всё, что приходит (и input, и повторные GetFeature).
    /// </summary>
    public static void Sniff()
    {
        var device = FindDevice();
        if (device is null) { Log?.Invoke("MCHOSE: устройство не найдено"); return; }
        if (!device.TryOpen(out HidStream stream)) { Log?.Invoke("MCHOSE: не открылось"); return; }

        using (stream)
        {
            stream.ReadTimeout = 500;
            int flen = device.GetMaxFeatureReportLength();
            int ilen = device.GetMaxInputReportLength();
            Log?.Invoke($"MCHOSE sniff: feature={flen}, input={ilen}");

            using var cts = new CancellationTokenSource();
            var reader = Task.Run(() =>
            {
                var buf = new byte[Math.Max(ilen, 64)];
                while (!cts.IsCancellationRequested)
                {
                    try
                    {
                        int n = stream.Read(buf);
                        var got = buf[..n];
                        var dec = got.Select(b => (byte)(b ^ 0xFF)).ToArray();
                        Log?.Invoke($"  INPUT raw = {Convert.ToHexString(got)}");
                        Log?.Invoke($"  INPUT dec = {Convert.ToHexString(dec)}");
                    }
                    catch (TimeoutException) { }
                    catch (Exception ex) { Log?.Invoke($"  reader: {ex.Message}"); return; }
                }
            });

            var request = new byte[flen];
            request[0] = ReportId;
            request[1] = CmdGetStatus ^ 0xFF;
            for (int i = 2; i <= 20; i++) request[i] = 0xFF;
            stream.SetFeature(request);
            Log?.Invoke("MCHOSE sniff: команда 0x06 отправлена, слушаю 5 с...");

            foreach (int delay in new[] { 100, 300, 600, 1500 })
            {
                Thread.Sleep(delay);
                var response = new byte[flen];
                response[0] = ReportId;
                try
                {
                    stream.GetFeature(response);
                    var dec = response.Skip(2).Select(b => (byte)(b ^ 0xFF)).ToArray();
                    Log?.Invoke($"  FEAT(+{delay}ms) raw = {Convert.ToHexString(response)}");
                    Log?.Invoke($"  FEAT(+{delay}ms) dec = {Convert.ToHexString(dec)}");
                }
                catch (Exception ex) { Log?.Invoke($"  GetFeature: {ex.Message}"); }
            }

            Thread.Sleep(2500);
            cts.Cancel();
            try { reader.Wait(1000); } catch { }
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
                        if (usage == TargetUsage)
                            return dev;
            }
            catch
            {
                // коллекция без дескриптора — пропускаем
            }
        }
        return null;
    }
}
