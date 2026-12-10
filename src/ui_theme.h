#pragma once
#include <windows.h>
#include <dwmapi.h>

namespace ss::ui {

inline constexpr COLORREF kDarkChrome = RGB(0x25, 0x25, 0x28);
inline constexpr COLORREF kLightChrome = RGB(0xF4, 0xF5, 0xF8);
inline constexpr COLORREF kDarkWorkspace = RGB(0x21, 0x21, 0x24);

inline void ApplyWindowChrome(HWND hwnd, bool dark)
{
    if (!hwnd) return;
    BOOL immersive = dark;
    // 20/19 are the dark-mode attributes on newer/older Windows 10 builds.
    if (FAILED(DwmSetWindowAttribute(hwnd, 20, &immersive, sizeof(immersive))))
        DwmSetWindowAttribute(hwnd, 19, &immersive, sizeof(immersive));
    const COLORREF border = dark ? RGB(0x39, 0x39, 0x43) : RGB(0xCF, 0xD4, 0xDC);
    const COLORREF caption = dark ? kDarkChrome : kLightChrome;
    const COLORREF text = dark ? RGB(0xEC, 0xEC, 0xF0) : RGB(0x1B, 0x1D, 0x22);
    DwmSetWindowAttribute(hwnd, 34, &border, sizeof(border));
    DwmSetWindowAttribute(hwnd, 35, &caption, sizeof(caption));
    DwmSetWindowAttribute(hwnd, 36, &text, sizeof(text));
}

} // namespace ss::ui
