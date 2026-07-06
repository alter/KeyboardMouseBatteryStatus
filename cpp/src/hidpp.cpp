// Logitech K380 по Bluetooth (VID 0x046D, PID 0xB342).
// Минимальный HID++ 2.0 поверх длинных репортов (Report ID 0x11, 20 байт)
// на vendor-коллекции UsagePage 0xFF00 / Usage 0x0002. Device index 0xFF
// (устройство подключено напрямую, без Unifying-ресивера).
#include "common.h"
#include "hid_open.h"
#include <vector>

namespace {

constexpr USHORT kVid = 0x046D;
constexpr USHORT kPid = 0xB342;
constexpr USHORT kUsagePage = 0xFF00;
constexpr USHORT kUsageLong = 0x0002;

constexpr BYTE kLongReportId = 0x11;
constexpr BYTE kDeviceIndex = 0xFF;
constexpr BYTE kSoftwareId = 0x0A;
constexpr USHORT kFeatBatteryStatus = 0x1000;
constexpr USHORT kFeatUnifiedBattery = 0x1004;

// Вызов функции фичи HID++ 2.0. Возвращает 16 байт параметров ответа.
std::optional<std::vector<BYTE>> Call(const HidHandle& dev, BYTE featureIndex,
                                      BYTE functionId, const std::vector<BYTE>& params)
{
    const BYTE cmd = static_cast<BYTE>((functionId << 4) | kSoftwareId);
    const DWORD olen = dev.caps.OutputReportByteLength;
    const DWORD ilen = dev.caps.InputReportByteLength;

    std::vector<BYTE> req(olen, 0);
    req[0] = kLongReportId;
    req[1] = kDeviceIndex;
    req[2] = featureIndex;
    req[3] = cmd;
    for (size_t i = 0; i < params.size() && 4 + i < req.size(); i++) req[4 + i] = params[i];

    if (!WriteWithTimeout(dev.h, req.data(), olen, 1000)) {
        ProbeLog(L"HID++: запись не прошла (err %lu)", GetLastError());
        return std::nullopt;
    }

    const ULONGLONG deadline = GetTickCount64() + 2500;
    std::vector<BYTE> buf(ilen > 64 ? ilen : 64);
    while (GetTickCount64() < deadline) {
        DWORD remaining = static_cast<DWORD>(deadline - GetTickCount64());
        DWORD got = 0;
        if (!ReadWithTimeout(dev.h, buf.data(), ilen, remaining, &got)) return std::nullopt;
        if (got < 5 || buf[0] != kLongReportId || buf[1] != kDeviceIndex) continue;

        // Ошибка HID++ 2.0: [0x11, idx, 0xFF, featIdx, cmd, errCode, ...]
        if (buf[2] == 0xFF && buf[3] == featureIndex && buf[4] == cmd) {
            ProbeLog(L"HID++: ошибка устройства 0x%02X (feat %d, func %d)",
                     buf[5], featureIndex, functionId);
            return std::nullopt;
        }

        if (buf[2] == featureIndex && buf[3] == cmd)
            return std::vector<BYTE>(buf.begin() + 4, buf.begin() + 20);

        // чужая нотификация — читаем дальше
    }
    return std::nullopt;
}

bool Ping(const HidHandle& dev)
{
    auto resp = Call(dev, 0x00, 1, { 0x00, 0x00, 0xAA }); // IRoot.Ping
    if (!resp) return false;
    ProbeLog(L"HID++: версия протокола %d.%d", (*resp)[0], (*resp)[1]);
    return (*resp)[0] >= 2;
}

BYTE GetFeatureIndex(const HidHandle& dev, USHORT featureId)
{
    auto resp = Call(dev, 0x00, 0, { static_cast<BYTE>(featureId >> 8),
                                     static_cast<BYTE>(featureId & 0xFF) });
    return resp ? (*resp)[0] : 0;
}

// Индексы фич стабильны для прошивки — кешируем между опросами
BYTE g_battStatusIndex = 0;
BYTE g_unifiedIndex = 0;
bool g_featuresResolved = false;

} // namespace

std::optional<BatteryReading> ReadKeyboardBattery()
{
    auto dev = OpenHidByUsage(kVid, kPid, kUsagePage, kUsageLong, /*overlapped*/ true);
    if (!dev) {
        ProbeLog(L"K380: устройство не найдено (Bluetooth выключен / не сопряжено)");
        return std::nullopt;
    }

    if (!g_featuresResolved) {
        if (!Ping(*dev)) {
            ProbeLog(L"K380: нет ответа на ping (спит?)");
            return std::nullopt;
        }
        g_battStatusIndex = GetFeatureIndex(*dev, kFeatBatteryStatus);
        g_unifiedIndex = GetFeatureIndex(*dev, kFeatUnifiedBattery);
        g_featuresResolved = true;
        ProbeLog(L"K380: индекс 0x1000 = %d, 0x1004 = %d", g_battStatusIndex, g_unifiedIndex);
    }

    if (g_battStatusIndex != 0) {
        // GetBatteryLevelStatus: [заряд %, следующий уровень, статус]
        if (auto resp = Call(*dev, g_battStatusIndex, 0, {})) {
            int percent = (*resp)[0];
            int status = (*resp)[2];
            ProbeLog(L"K380: 0x1000 -> %d%%, status=%d", percent, status);
            if (percent <= 100)
                return BatteryReading{ percent, status >= 1 && status <= 4 };
        }
    }

    if (g_unifiedIndex != 0) {
        // get_status: [state_of_charge %, уровень, статус зарядки]
        if (auto resp = Call(*dev, g_unifiedIndex, 1, {})) {
            int percent = (*resp)[0];
            int status = (*resp)[2];
            ProbeLog(L"K380: 0x1004 -> %d%%, status=%d", percent, status);
            if (percent <= 100)
                return BatteryReading{ percent, status >= 1 && status <= 3 };
        }
    }

    g_featuresResolved = false; // на случай переподключения/смены прошивки
    return std::nullopt;
}
