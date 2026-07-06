namespace BatteryMonitor.Devices;

public sealed record BatteryReading(int Percent, bool Charging, DateTime At);

public interface IBatteryDevice
{
    string Name { get; }

    /// <summary>
    /// Читает заряд. Возвращает null, если устройство недоступно (нет в системе,
    /// спит, таймаут). Не бросает исключений. Вызывается из фонового потока.
    /// </summary>
    BatteryReading? TryRead();
}
