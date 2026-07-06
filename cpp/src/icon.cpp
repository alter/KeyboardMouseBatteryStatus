// Рендер иконки трея 32x32 средствами GDI: две строки с процентами.
// Текст рисуется без антиалиасинга на прозрачном ARGB-фоне; альфа
// проставляется постобработкой (GDI-текст альфу не пишет).
#include "common.h"
#include <string>

namespace {

constexpr int kSize = 32;

bool IsTaskbarLight()
{
    DWORD value = 0, size = sizeof(value);
    if (RegGetValueW(HKEY_CURRENT_USER,
                     L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                     L"SystemUsesLightTheme", RRF_RT_REG_DWORD, nullptr,
                     &value, &size) == ERROR_SUCCESS)
        return value != 0;
    return false;
}

void DrawRow(HDC dc, std::optional<int> percent, int top, bool lightTaskbar)
{
    std::wstring text = percent ? std::to_wstring(*percent) : L"--";
    // RGB(1,1,1) вместо чёрного: чистый 0x000000 неотличим от прозрачного фона
    const COLORREF normal = lightTaskbar ? RGB(1, 1, 1) : RGB(255, 255, 255);
    COLORREF color = normal;
    if (percent) {
        if (*percent < Thresholds::Critical)   color = RGB(255, 45, 45);  // красный
        else if (*percent < Thresholds::Low)   color = RGB(255, 140, 0);  // оранжевый
        else if (*percent < Thresholds::Warn)  color = RGB(255, 210, 0);  // жёлтый
    }
    int height = text.length() >= 3 ? 12 : 15;

    HFONT font = CreateFontW(-height, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
                             DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                             NONANTIALIASED_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    HGDIOBJ old = SelectObject(dc, font);
    SetTextColor(dc, color);
    SetBkMode(dc, TRANSPARENT);

    RECT r{ 0, top, kSize, top + 16 };
    DrawTextW(dc, text.c_str(), -1, &r, DT_CENTER | DT_SINGLELINE | DT_TOP | DT_NOCLIP);

    SelectObject(dc, old);
    DeleteObject(font);
}

} // namespace

HICON RenderTrayIcon(std::optional<int> kbd, std::optional<int> mouse)
{
    BITMAPV5HEADER bi{};
    bi.bV5Size = sizeof(bi);
    bi.bV5Width = kSize;
    bi.bV5Height = -kSize; // top-down
    bi.bV5Planes = 1;
    bi.bV5BitCount = 32;
    bi.bV5Compression = BI_RGB;

    void* bits = nullptr;
    HDC screen = GetDC(nullptr);
    HBITMAP color = CreateDIBSection(screen, reinterpret_cast<BITMAPINFO*>(&bi),
                                     DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(nullptr, screen);
    if (!color || !bits) { if (color) DeleteObject(color); return nullptr; }

    memset(bits, 0, kSize * kSize * 4);

    HDC dc = CreateCompatibleDC(nullptr);
    HGDIOBJ oldBmp = SelectObject(dc, color);
    bool light = IsTaskbarLight();
    DrawRow(dc, kbd, -1, light);
    DrawRow(dc, mouse, 15, light);
    SelectObject(dc, oldBmp);
    DeleteDC(dc);

    // GDI не пишет альфу — делаем непрозрачным всё, где есть цвет
    auto* px = static_cast<DWORD*>(bits);
    for (int i = 0; i < kSize * kSize; i++)
        if (px[i] & 0x00FFFFFF) px[i] |= 0xFF000000;

    // AND-маска для 32bpp-иконки с альфой должна быть нулевой; CreateBitmap
    // с nullptr оставляет биты неинициализированными — задаём явный нулевой буфер.
    BYTE maskBits[(kSize / 8) * kSize] = {};
    HBITMAP mask = CreateBitmap(kSize, kSize, 1, 1, maskBits);
    ICONINFO ii{ TRUE, 0, 0, mask, color };
    HICON icon = CreateIconIndirect(&ii);

    DeleteObject(mask);
    DeleteObject(color);
    return icon;
}
