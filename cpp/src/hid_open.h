#pragma once
#include <windows.h>
extern "C" {
#include <hidsdi.h>
}
#include <optional>

// Открытый HID-интерфейс с его capabilities.
struct HidHandle {
    HANDLE h = INVALID_HANDLE_VALUE;
    HIDP_CAPS caps{};

    HidHandle() = default;
    HidHandle(const HidHandle&) = delete;
    HidHandle& operator=(const HidHandle&) = delete;
    HidHandle(HidHandle&& o) noexcept : h(o.h), caps(o.caps) { o.h = INVALID_HANDLE_VALUE; }
    ~HidHandle() { if (h != INVALID_HANDLE_VALUE) CloseHandle(h); }

    bool valid() const { return h != INVALID_HANDLE_VALUE; }
};

// Ищет HID-коллекцию по VID/PID + UsagePage/Usage и открывает её.
std::optional<HidHandle> OpenHidByUsage(USHORT vid, USHORT pid,
                                        USHORT usagePage, USHORT usage,
                                        bool overlapped);

// I/O с таймаутом для хэндлов, открытых с FILE_FLAG_OVERLAPPED.
bool ReadWithTimeout(HANDLE h, BYTE* buf, DWORD len, DWORD timeoutMs, DWORD* bytesRead);
bool WriteWithTimeout(HANDLE h, const BYTE* buf, DWORD len, DWORD timeoutMs);
