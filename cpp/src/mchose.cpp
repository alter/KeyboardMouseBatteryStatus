// MCHOSE A5 V2 Ultra через 2.4GHz донгл (VID 0x41E4, PID 0x1102).
// Feature reports на vendor-коллекции UsagePage 0xFF01, Report ID 0x11,
// payload в XOR-0xFF-кодировке. Подробности протокола — в PLAN.md.
#include "common.h"
#include "hid_open.h"
#include <vector>

namespace {

constexpr USHORT kVid = 0x41E4;
constexpr USHORT kPid = 0x1102;
constexpr USHORT kUsagePage = 0xFF01;
constexpr USHORT kUsage = 0x0001;
constexpr BYTE kReportId = 0x11;
constexpr BYTE kCmdGetStatus = 0x06;

// Разбор feature-буфера. Устройство отдаёт его то в XOR-0xFF-кодировке,
// то открытым текстом — вариант определяем по эху команды в байте 1.
// Поля (после эха): VID LE(0-1), внутренний PID мыши LE(2-3), прошивка(4-7),
// статус подключения(8), заряд %(9), зарядка(10).
std::optional<BatteryReading> ParseStatus(const std::vector<BYTE>& r)
{
    if (r.size() < 13 || r[0] != kReportId) return std::nullopt;

    BYTE mask;
    if (r[1] == (kCmdGetStatus ^ 0xFF)) mask = 0xFF;      // закодированный вариант
    else if (r[1] == kCmdGetStatus)     mask = 0x00;      // открытый вариант
    else return std::nullopt;

    BYTE f[11];
    for (int i = 0; i < 11; i++) f[i] = r[i + 2] ^ mask;

    int vid = f[0] | (f[1] << 8);
    int innerPid = f[2] | (f[3] << 8);
    if (vid != kVid || innerPid == 0) return std::nullopt; // буфер ещё не заполнен / мышь спит

    int percent = f[9];
    if (percent > 100) return std::nullopt;
    return BatteryReading{ percent, f[10] != 0 };
}

} // namespace

std::optional<BatteryReading> ReadMouseBattery()
{
    auto dev = OpenHidByUsage(kVid, kPid, kUsagePage, kUsage, /*overlapped*/ false);
    if (!dev) {
        ProbeLog(L"MCHOSE: устройство не найдено (донгл вынут?)");
        return std::nullopt;
    }

    const DWORD flen = dev->caps.FeatureReportByteLength;
    // FeatureReportByteLength берётся из дескриптора устройства без проверки;
    // протоколу нужны как минимум байты запроса [0..20]. Короче — не наша мышь.
    if (flen < 21) {
        ProbeLog(L"MCHOSE: feature report слишком короткий (%lu байт)", flen);
        return std::nullopt;
    }

    std::vector<BYTE> req(flen, 0);
    req[0] = kReportId;
    req[1] = kCmdGetStatus ^ 0xFF;
    for (int i = 2; i <= 20; i++) req[i] = 0xFF; // 0x00 ^ 0xFF; паддинг дальше не кодируется

    if (!HidD_SetFeature(dev->h, req.data(), flen)) {
        ProbeLog(L"MCHOSE: SetFeature не прошёл (err %lu)", GetLastError());
        return std::nullopt;
    }

    // Ответ появляется в буфере асинхронно (~100 мс); до того там нули
    // или остатки прошлой транзакции — ретраим.
    for (int attempt = 0; attempt < 6; attempt++) {
        Sleep(100);
        std::vector<BYTE> resp(flen, 0);
        resp[0] = kReportId;
        if (!HidD_GetFeature(dev->h, resp.data(), flen)) continue;

        if (auto reading = ParseStatus(resp)) {
            ProbeLog(L"MCHOSE: %d%%%s, попытка %d", reading->percent,
                     reading->charging ? L" (заряжается)" : L"", attempt + 1);
            return reading;
        }
        ProbeHex(L"MCHOSE: невалидный ответ", resp.data(), flen < 24 ? flen : 24);
    }

    ProbeLog(L"MCHOSE: валидный ответ не получен (мышь спит?)");
    return std::nullopt;
}
