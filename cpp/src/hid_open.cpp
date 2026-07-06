#include "hid_open.h"
#include "common.h"
#include <setupapi.h>
#include <wchar.h>
#include <stdlib.h>

#pragma comment(lib, "hid.lib")
#pragma comment(lib, "setupapi.lib")

std::optional<HidHandle> OpenHidByUsage(USHORT vid, USHORT pid,
                                        USHORT usagePage, USHORT usage,
                                        bool overlapped)
{
    GUID hidGuid;
    HidD_GetHidGuid(&hidGuid);

    HDEVINFO devs = SetupDiGetClassDevsW(&hidGuid, nullptr, nullptr,
                                         DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (devs == INVALID_HANDLE_VALUE) return std::nullopt;

    std::optional<HidHandle> result;
    SP_DEVICE_INTERFACE_DATA ifd{};
    ifd.cbSize = sizeof(ifd);

    for (DWORD i = 0; !result && SetupDiEnumDeviceInterfaces(devs, nullptr, &hidGuid, i, &ifd); i++) {
        DWORD need = 0;
        SetupDiGetDeviceInterfaceDetailW(devs, &ifd, nullptr, 0, &need, nullptr);
        if (!need) continue;

        auto* detail = static_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*>(malloc(need));
        if (!detail) break;
        detail->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);

        if (SetupDiGetDeviceInterfaceDetailW(devs, &ifd, detail, need, nullptr, nullptr)) {
            // метаданные читаются с нулевым доступом — работает и для коллекций,
            // которые Windows не даёт открывать на чтение/запись
            HANDLE probe = CreateFileW(detail->DevicePath, 0,
                                       FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                                       OPEN_EXISTING, 0, nullptr);
            if (probe != INVALID_HANDLE_VALUE) {
                HIDD_ATTRIBUTES attr{};
                attr.Size = sizeof(attr);
                bool match = false;
                HIDP_CAPS caps{};
                if (HidD_GetAttributes(probe, &attr) &&
                    attr.VendorID == vid && attr.ProductID == pid)
                {
                    PHIDP_PREPARSED_DATA pp = nullptr;
                    if (HidD_GetPreparsedData(probe, &pp)) {
                        match = HidP_GetCaps(pp, &caps) == HIDP_STATUS_SUCCESS &&
                                caps.UsagePage == usagePage && caps.Usage == usage;
                        HidD_FreePreparsedData(pp);
                    }
                }
                CloseHandle(probe);

                if (match) {
                    HANDLE h = CreateFileW(detail->DevicePath, GENERIC_READ | GENERIC_WRITE,
                                           FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                                           overlapped ? FILE_FLAG_OVERLAPPED : 0, nullptr);
                    if (h != INVALID_HANDLE_VALUE) {
                        HidHandle hh;
                        hh.h = h;
                        hh.caps = caps;
                        result.emplace(static_cast<HidHandle&&>(hh));
                    }
                }
            }
        }
        free(detail);
    }

    SetupDiDestroyDeviceInfoList(devs);
    return result;
}

bool ReadWithTimeout(HANDLE h, BYTE* buf, DWORD len, DWORD timeoutMs, DWORD* bytesRead)
{
    OVERLAPPED ov{};
    ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!ov.hEvent) return false;

    bool ok = false;
    if (ReadFile(h, buf, len, nullptr, &ov) || GetLastError() == ERROR_IO_PENDING) {
        if (WaitForSingleObject(ov.hEvent, timeoutMs) == WAIT_OBJECT_0) {
            ok = GetOverlappedResult(h, &ov, bytesRead, FALSE) != 0;
        } else {
            CancelIoEx(h, &ov);
            DWORD ignored;
            GetOverlappedResult(h, &ov, &ignored, TRUE); // дождаться завершения отмены
        }
    }
    CloseHandle(ov.hEvent);
    return ok;
}

bool WriteWithTimeout(HANDLE h, const BYTE* buf, DWORD len, DWORD timeoutMs)
{
    OVERLAPPED ov{};
    ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!ov.hEvent) return false;

    bool ok = false;
    DWORD written = 0;
    if (WriteFile(h, buf, len, nullptr, &ov) || GetLastError() == ERROR_IO_PENDING) {
        if (WaitForSingleObject(ov.hEvent, timeoutMs) == WAIT_OBJECT_0) {
            ok = GetOverlappedResult(h, &ov, &written, FALSE) != 0;
        } else {
            CancelIoEx(h, &ov);
            GetOverlappedResult(h, &ov, &written, TRUE);
        }
    }
    CloseHandle(ov.hEvent);
    return ok;
}
