#pragma once
#include <windows.h>
#include <optional>

// Пороги заряда (проценты). Ниже соответствующего порога цифра меняет цвет:
// < WARN — жёлтый, < LOW — оранжевый, < CRITICAL — красный, иначе обычный.
// При падении ниже CRITICAL (и если устройство не заряжается) показывается
// уведомление «Пора зарядить устройство»; ALERT_RESET даёт гистерезис, чтобы
// уведомление не повторялось при колебаниях заряда у критической отметки.
namespace Thresholds {
    constexpr int Warn = 30;
    constexpr int Low = 10;
    constexpr int Critical = 5;
    constexpr int AlertReset = 10;
}

struct BatteryReading {
    int percent;
    bool charging;
};

// Диагностический вывод (активен только в режиме --probe)
void ProbeLog(const wchar_t* fmt, ...);
void ProbeHex(const wchar_t* label, const BYTE* data, size_t len);

std::optional<BatteryReading> ReadMouseBattery();
std::optional<BatteryReading> ReadKeyboardBattery();

// Иконка трея 32x32: сверху клавиатура, снизу мышь; nullopt -> "--"
HICON RenderTrayIcon(std::optional<int> kbd, std::optional<int> mouse);
