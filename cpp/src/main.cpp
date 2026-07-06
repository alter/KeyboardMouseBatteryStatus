// battery-monitor (C++ / WinAPI): заряд Logitech K380 и MCHOSE A5 V2 Ultra в трее.
// Меню ПКМ: «Клавиатура: NN%», «Мышь: NN%», «Выход».
#include "common.h"
#include <shellapi.h>
#include <stdio.h>
#include <stdarg.h>
#include <string>
#include <vector>

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "advapi32.lib")

namespace {

constexpr UINT WM_TRAY = WM_APP + 1;
constexpr UINT WM_BATTERY_UPDATE = WM_APP + 2;
constexpr UINT kExitCmd = 100;
constexpr DWORD kPollIntervalMs = 60 * 1000;
constexpr ULONGLONG kStaleAfterMs = 30 * 60 * 1000; // кеш при недоступности устройства

bool g_probe = false;

// Последние показания (пишутся только из UI-потока в WM_BATTERY_UPDATE)
struct LastReading {
    BatteryReading value{};
    ULONGLONG tick = 0;
    bool ever = false;

    std::optional<BatteryReading> current() const {
        if (ever && GetTickCount64() - tick < kStaleAfterMs) return value;
        return std::nullopt;
    }
};
LastReading g_kbd, g_mouse;

// Флаг «уже уведомили о критическом заряде» — чтобы popup не повторялся
// каждый опрос. Сбрасывается, когда заряд поднимается выше AlertReset или
// устройство ставят на зарядку. Только UI-поток.
bool g_kbdAlerted = false, g_mouseAlerted = false;

NOTIFYICONDATAW g_nid{};
HANDLE g_wakeWorker = nullptr;
UINT g_taskbarCreatedMsg = 0;

// упаковка результата опроса в WPARAM/LPARAM: valid<<16 | charging<<8 | percent
UINT_PTR Pack(const std::optional<BatteryReading>& r)
{
    return r ? (1u << 16) | (r->charging ? 1u << 8 : 0) | static_cast<UINT>(r->percent) : 0;
}

std::optional<BatteryReading> Unpack(UINT_PTR v)
{
    if (!(v & (1u << 16))) return std::nullopt;
    return BatteryReading{ static_cast<int>(v & 0xFF), (v & (1u << 8)) != 0 };
}

std::wstring Describe(const std::optional<BatteryReading>& r)
{
    if (!r) return L"--";
    std::wstring s = r->charging ? L"⚡" : L""; // ⚡
    return s + std::to_wstring(r->percent) + L"%";
}

DWORD WINAPI PollThread(LPVOID param)
{
    HWND hwnd = static_cast<HWND>(param);
    for (;;) {
        auto kbd = ReadKeyboardBattery();
        auto mouse = ReadMouseBattery();
        PostMessageW(hwnd, WM_BATTERY_UPDATE, Pack(kbd), Pack(mouse));
        WaitForSingleObject(g_wakeWorker, kPollIntervalMs);
    }
}

// Показывает всплывающее уведомление трея (на Windows 10/11 — toast).
// NIF_INFO выставляется только на время вызова, иначе балун повторялся бы
// при каждом обычном NIM_MODIFY.
void ShowBalloon(const wchar_t* title, const std::wstring& text)
{
    wcsncpy_s(g_nid.szInfoTitle, title, _TRUNCATE);
    wcsncpy_s(g_nid.szInfo, text.c_str(), _TRUNCATE);
    g_nid.dwInfoFlags = NIIF_WARNING;
    g_nid.uFlags |= NIF_INFO;
    Shell_NotifyIconW(NIM_MODIFY, &g_nid);
    g_nid.uFlags &= ~NIF_INFO;
}

// Уведомляет один раз, когда заряд устройства падает ниже критического порога.
// Во время зарядки не беспокоит; повторно сработает только после восстановления
// заряда выше AlertReset.
void CheckAlert(const wchar_t* device, const std::optional<BatteryReading>& r, bool& alerted)
{
    if (!r) return; // нет данных — состояние не трогаем
    if (r->charging || r->percent >= Thresholds::AlertReset) {
        alerted = false;
        return;
    }
    if (r->percent < Thresholds::Critical && !alerted) {
        ShowBalloon(L"Пора зарядить устройство",
                    std::wstring(device) + L" — осталось " + std::to_wstring(r->percent) + L"%");
        alerted = true;
    }
}

void UpdateTray()
{
    auto kbd = g_kbd.current();
    auto mouse = g_mouse.current();

    std::wstring tip = L"Клавиатура " + Describe(kbd) + L" · Мышь " + Describe(mouse);
    wcsncpy_s(g_nid.szTip, tip.c_str(), _TRUNCATE);

    // При сбое рендера (например, дефицит GDI-хэндлов) RenderTrayIcon вернёт null —
    // тогда сохраняем прежнюю иконку, а не гасим её пустым значком.
    HICON fresh = RenderTrayIcon(kbd ? std::optional(kbd->percent) : std::nullopt,
                                 mouse ? std::optional(mouse->percent) : std::nullopt);
    HICON old = nullptr;
    if (fresh) {
        old = g_nid.hIcon;
        g_nid.hIcon = fresh;
    }

    Shell_NotifyIconW(NIM_MODIFY, &g_nid);
    if (old) DestroyIcon(old);

    CheckAlert(L"Клавиатура", kbd, g_kbdAlerted);
    CheckAlert(L"Мышь", mouse, g_mouseAlerted);
}

void ShowMenu(HWND hwnd)
{
    HMENU menu = CreatePopupMenu();
    std::wstring kbdText = L"Клавиатура: " + Describe(g_kbd.current());
    std::wstring mouseText = L"Мышь: " + Describe(g_mouse.current());
    AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, kbdText.c_str());
    AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, mouseText.c_str());
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kExitCmd, L"Выход");

    POINT pt;
    GetCursorPos(&pt);
    SetForegroundWindow(hwnd); // иначе меню не закроется по клику мимо
    TrackPopupMenu(menu, TPM_RIGHTBUTTON, pt.x, pt.y, 0, hwnd, nullptr);
    PostMessageW(hwnd, WM_NULL, 0, 0);
    DestroyMenu(menu);

    SetEvent(g_wakeWorker); // внеочередное обновление
}

LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_TRAY:
        if (lp == WM_RBUTTONUP || lp == WM_CONTEXTMENU)
            ShowMenu(hwnd);
        return 0;

    case WM_BATTERY_UPDATE: {
        if (auto kbd = Unpack(wp)) { g_kbd.value = *kbd; g_kbd.tick = GetTickCount64(); g_kbd.ever = true; }
        if (auto mouse = Unpack(lp)) { g_mouse.value = *mouse; g_mouse.tick = GetTickCount64(); g_mouse.ever = true; }
        UpdateTray();
        return 0;
    }

    case WM_COMMAND:
        if (LOWORD(wp) == kExitCmd) {
            Shell_NotifyIconW(NIM_DELETE, &g_nid);
            if (g_nid.hIcon) DestroyIcon(g_nid.hIcon); // текущая иконка больше не нужна
            PostQuitMessage(0);
        }
        return 0;

    case WM_CLOSE:
        // Внешний сигнал завершения (например, при обновлении через --install):
        // убираем иконку и корректно выходим.
        Shell_NotifyIconW(NIM_DELETE, &g_nid);
        if (g_nid.hIcon) DestroyIcon(g_nid.hIcon);
        DestroyWindow(hwnd);
        return 0;

    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;

    default:
        if (msg == g_taskbarCreatedMsg && g_taskbarCreatedMsg != 0) {
            Shell_NotifyIconW(NIM_ADD, &g_nid); // explorer перезапустился — вернуть иконку
            return 0;
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
}

// Прописывает автозапуск (HKCU\...\Run) на указанный путь к exe.
void SetAutoStart(const std::wstring& exePath)
{
    std::wstring quoted = L"\"" + exePath + L"\"";
    HKEY key;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",
                      0, KEY_SET_VALUE, &key) == ERROR_SUCCESS) {
        RegSetValueExW(key, L"BatteryMonitor", 0, REG_SZ,
                       reinterpret_cast<const BYTE*>(quoted.c_str()),
                       static_cast<DWORD>((quoted.size() + 1) * sizeof(wchar_t)));
        RegCloseKey(key);
    }
}

// Просит уже запущенный экземпляр закрыться и ЖДЁТ его фактического завершения
// по хэндлу процесса. Это важно: окно уничтожается в обработчике WM_CLOSE, но
// mutex освобождается и файл exe разблокируется только при выходе процесса —
// строго позже. Поэтому ждём именно процесс, а не исчезновение окна, иначе
// новый экземпляр может стартовать, наткнуться на ещё живой mutex и молча выйти.
void CloseRunningInstance()
{
    for (int i = 0; i < 10; i++) {
        HWND h = FindWindowW(L"BatteryMonitorTray", nullptr);
        if (!h) return;

        DWORD pid = 0;
        GetWindowThreadProcessId(h, &pid);
        HANDLE proc = pid ? OpenProcess(SYNCHRONIZE, FALSE, pid) : nullptr;

        DWORD_PTR res;
        SendMessageTimeoutW(h, WM_CLOSE, 0, 0, SMTO_ABORTIFHUNG, 2000, &res);

        if (proc) {
            WaitForSingleObject(proc, 3000); // до полного выхода: mutex/файл свободны
            CloseHandle(proc);
        } else {
            Sleep(300);
        }
    }
}

// --install: копирует себя в %LOCALAPPDATA%\BatteryMonitor, прописывает автозапуск
// на локальную копию (вне OneDrive) и запускает её. Годится и как обновление:
// закрывает старый экземпляр перед перезаписью файла.
int RunInstall()
{
    wchar_t localAppData[MAX_PATH];
    if (!GetEnvironmentVariableW(L"LOCALAPPDATA", localAppData, MAX_PATH)) {
        MessageBoxW(nullptr, L"Не удалось определить LOCALAPPDATA.", L"Battery Monitor", MB_ICONERROR);
        return 1;
    }
    std::wstring dir = std::wstring(localAppData) + L"\\BatteryMonitor";
    std::wstring target = dir + L"\\BatteryMonitor.exe";

    wchar_t self[MAX_PATH];
    if (!GetModuleFileNameW(nullptr, self, MAX_PATH)) return 1;

    CloseRunningInstance();
    CreateDirectoryW(dir.c_str(), nullptr);

    if (_wcsicmp(self, target.c_str()) != 0) {
        // exe запущенного процесса заблокирован до его выхода — ретраим копирование
        BOOL copied = FALSE;
        for (int i = 0; i < 20 && !copied; i++) {
            copied = CopyFileW(self, target.c_str(), FALSE);
            if (!copied) Sleep(150);
        }
        if (!copied) {
            wchar_t msg[320];
            swprintf_s(msg, L"Не удалось скопировать в:\n%s\nОшибка %lu", target.c_str(), GetLastError());
            MessageBoxW(nullptr, msg, L"Battery Monitor", MB_ICONERROR);
            return 1;
        }
    }

    SetAutoStart(target);

    STARTUPINFOW si{ sizeof(si) };
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(target.c_str(), nullptr, nullptr, nullptr, FALSE, 0, nullptr, dir.c_str(), &si, &pi)) {
        wchar_t msg[384];
        swprintf_s(msg, L"Скопировано и прописано в автозапуск, но не удалось запустить:\n%s\nОшибка %lu",
                   target.c_str(), GetLastError());
        MessageBoxW(nullptr, msg, L"Battery Monitor", MB_ICONWARNING);
        return 1;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);

    MessageBoxW(nullptr, (L"Установлено и добавлено в автозапуск:\n" + target).c_str(),
                L"Battery Monitor", MB_ICONINFORMATION);
    return 0;
}

void RunProbe()
{
    g_probe = true;
    AttachConsole(ATTACH_PARENT_PROCESS);
    ProbeLog(L"");
    ProbeLog(L"=== Мышь ===");
    auto mouse = ReadMouseBattery();
    ProbeLog(mouse ? L"  результат: %d%%%s" : L"  результат: недоступно",
             mouse ? mouse->percent : 0, mouse && mouse->charging ? L" (заряжается)" : L"");
    ProbeLog(L"");
    ProbeLog(L"=== Клавиатура ===");
    auto kbd = ReadKeyboardBattery();
    ProbeLog(kbd ? L"  результат: %d%%%s" : L"  результат: недоступно",
             kbd ? kbd->percent : 0, kbd && kbd->charging ? L" (заряжается)" : L"");
}

} // namespace

void ProbeLog(const wchar_t* fmt, ...)
{
    if (!g_probe) return;
    wchar_t buf[512];
    va_list ap;
    va_start(ap, fmt);
    vswprintf_s(buf, fmt, ap);
    va_end(ap);
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD n;
    wcscat_s(buf, L"\r\n");
    if (!WriteConsoleW(out, buf, static_cast<DWORD>(wcslen(buf)), &n, nullptr)) {
        // stdout перенаправлен в файл/пайп — пишем UTF-8 через WriteFile
        char utf8[1024];
        int len = WideCharToMultiByte(CP_UTF8, 0, buf, -1, utf8, sizeof(utf8), nullptr, nullptr);
        if (len > 1) WriteFile(out, utf8, len - 1, &n, nullptr);
    }
}

void ProbeHex(const wchar_t* label, const BYTE* data, size_t len)
{
    if (!g_probe) return;
    wchar_t hex[256] = L"";
    for (size_t i = 0; i < len && i < 64; i++)
        swprintf_s(hex + i * 2, 3, L"%02X", data[i]);
    ProbeLog(L"%s: %s", label, hex);
}

// Диагностика рендера: сохраняет HICON как 32-битный BMP (для визуальной проверки).
static void SaveIconBmp(HICON icon, const wchar_t* path)
{
    ICONINFO ii{};
    if (!icon || !GetIconInfo(icon, &ii)) return;
    BITMAP bm{};
    GetObjectW(ii.hbmColor, sizeof(bm), &bm);
    const int w = bm.bmWidth, h = bm.bmHeight;

    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h; // top-down при чтении
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    std::vector<BYTE> px(static_cast<size_t>(w) * h * 4);
    HDC dc = GetDC(nullptr);
    GetDIBits(dc, ii.hbmColor, 0, h, px.data(), &bi, DIB_RGB_COLORS);
    ReleaseDC(nullptr, dc);

    // прозрачный фон (alpha=0, rgb=0) на просмотрщике выглядит чёрным — подложим серый,
    // чтобы белые цифры были видны
    for (size_t i = 0; i < px.size(); i += 4)
        if ((px[i] | px[i + 1] | px[i + 2]) == 0) { px[i] = px[i + 1] = px[i + 2] = 48; }

    BITMAPFILEHEADER fh{};
    fh.bfType = 0x4D42;
    fh.bfOffBits = sizeof(BITMAPFILEHEADER) + sizeof(BITMAPINFOHEADER);
    fh.bfSize = fh.bfOffBits + static_cast<DWORD>(px.size());
    BITMAPINFOHEADER ih = bi.bmiHeader;
    ih.biHeight = h; // в файле — bottom-up

    HANDLE f = CreateFileW(path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (f != INVALID_HANDLE_VALUE) {
        DWORD n;
        WriteFile(f, &fh, sizeof(fh), &n, nullptr);
        WriteFile(f, &ih, sizeof(ih), &n, nullptr);
        for (int y = h - 1; y >= 0; y--) // перевернуть строки в bottom-up
            WriteFile(f, px.data() + static_cast<size_t>(y) * w * 4, w * 4, &n, nullptr);
        CloseHandle(f);
    }
    DeleteObject(ii.hbmColor);
    DeleteObject(ii.hbmMask);
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR cmdLine, int)
{
    if (wcsstr(cmdLine, L"--install")) {
        return RunInstall();
    }

    if (wcsstr(cmdLine, L"--probe")) {
        RunProbe();
        return 0;
    }

    if (wcsstr(cmdLine, L"--dumpicon")) {
        struct { std::optional<int> k, m; const wchar_t* name; } cases[] = {
            { 90, 71, L"icon_normal.bmp" },      // оба белые
            { 45, 25, L"icon_warn.bmp" },        // белый / жёлтый (<30)
            { 8, 3,   L"icon_low_crit.bmp" },    // оранжевый (<10) / красный (<5)
            { 100, std::nullopt, L"icon_full_none.bmp" },
        };
        for (auto& c : cases) {
            HICON ic = RenderTrayIcon(c.k, c.m);
            SaveIconBmp(ic, c.name);
            if (ic) DestroyIcon(ic);
        }
        return 0;
    }

    // Проверка уведомления: показать balloon и выйти (не мешает запущенному
    // экземпляру — свой временный tray-значок, свой uID). Реалистичная
    // последовательность: сначала закрепляем значок, затем отдельным NIM_MODIFY
    // показываем балун (так же, как в рабочем ShowBalloon). Коды возврата
    // Shell_NotifyIcon пишем в файл рядом с exe для проверки.
    if (wcsstr(cmdLine, L"--test-alert")) {
        NOTIFYICONDATAW nid{};
        nid.cbSize = sizeof(nid);
        WNDCLASSW wc{};
        wc.lpfnWndProc = DefWindowProcW;
        wc.hInstance = inst;
        wc.lpszClassName = L"BatteryMonitorTest";
        RegisterClassW(&wc);
        nid.hWnd = CreateWindowW(wc.lpszClassName, L"", 0, 0, 0, 0, 0, nullptr, nullptr, inst, nullptr);
        nid.uID = 99;
        nid.uFlags = NIF_ICON;
        nid.hIcon = RenderTrayIcon(3, 4);
        BOOL added = Shell_NotifyIconW(NIM_ADD, &nid);
        Sleep(500);
        nid.uFlags = NIF_INFO;
        nid.dwInfoFlags = NIIF_WARNING;
        wcscpy_s(nid.szInfoTitle, L"Пора зарядить устройство");
        wcscpy_s(nid.szInfo, L"Мышь — осталось 3%");
        BOOL shown = Shell_NotifyIconW(NIM_MODIFY, &nid);

        char buf[128];
        int len = wsprintfA(buf, "NIM_ADD=%d NIM_MODIFY(NIF_INFO)=%d GLE=%lu\r\n",
                            added, shown, GetLastError());
        HANDLE lf = CreateFileW(L"test-alert-result.txt", GENERIC_WRITE, 0, nullptr,
                                CREATE_ALWAYS, 0, nullptr);
        if (lf != INVALID_HANDLE_VALUE) { DWORD w; WriteFile(lf, buf, len, &w, nullptr); CloseHandle(lf); }

        Sleep(6000);
        Shell_NotifyIconW(NIM_DELETE, &nid);
        if (nid.hIcon) DestroyIcon(nid.hIcon);
        return 0;
    }

    // одно и то же имя, что и у C#-версии — вместе они не запустятся
    HANDLE mutex = CreateMutexW(nullptr, TRUE, L"Global\\BatteryMonitorTray");
    if (!mutex || GetLastError() == ERROR_ALREADY_EXISTS) {
        if (mutex) CloseHandle(mutex);
        return 0;
    }

    // Автозапуск настраивается явно через --install (ставит exe в %LOCALAPPDATA%
    // и прописывает автозапуск оттуда), а не при каждом обычном запуске — иначе
    // запуск сборки из OneDrive-папки затирал бы правильный локальный путь.

    WNDCLASSW wc{};
    wc.lpfnWndProc = WndProc;
    wc.hInstance = inst;
    wc.lpszClassName = L"BatteryMonitorTray";
    RegisterClassW(&wc);

    HWND hwnd = CreateWindowW(wc.lpszClassName, L"BatteryMonitor", 0,
                              0, 0, 0, 0, nullptr, nullptr, inst, nullptr);
    if (!hwnd) return 1;

    g_taskbarCreatedMsg = RegisterWindowMessageW(L"TaskbarCreated");

    g_nid.cbSize = sizeof(g_nid);
    g_nid.hWnd = hwnd;
    g_nid.uID = 1;
    g_nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    g_nid.uCallbackMessage = WM_TRAY;
    g_nid.hIcon = RenderTrayIcon(std::nullopt, std::nullopt);
    wcscpy_s(g_nid.szTip, L"Battery Monitor");
    Shell_NotifyIconW(NIM_ADD, &g_nid);

    g_wakeWorker = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    HANDLE worker = CreateThread(nullptr, 0, PollThread, hwnd, 0, nullptr);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    // рабочий поток умрёт вместе с процессом — он только читает HID
    (void)worker;
    ReleaseMutex(mutex);
    return 0;
}
