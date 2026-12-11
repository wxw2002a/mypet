#pragma once

#include <windows.h>

#include <algorithm>
#include <array>
#include <cstdint>

namespace PetSize {
    inline constexpr SIZE Cell{192, 208};
    inline constexpr DWORD Default = 100;
    inline constexpr std::array<DWORD, 5> Presets{75, Default, 125, 150, 200};
    inline constexpr wchar_t PreferenceKey[] = L"Software\\LittleHippo\\Desktop";
    inline constexpr wchar_t PreferenceName[] = L"SizePercent";

    inline DWORD ReadPreference(PCWSTR key = PreferenceKey) {
        DWORD percent = 0;
        DWORD length = sizeof(percent);
        const auto result = RegGetValueW(HKEY_CURRENT_USER, key, PreferenceName,
            RRF_RT_REG_DWORD, nullptr, &percent, &length);
        if (result == ERROR_SUCCESS && length == sizeof(percent) &&
            std::find(Presets.begin(), Presets.end(), percent) != Presets.end()) return percent;
        return Default;
    }

    inline LSTATUS SavePreference(DWORD percent, PCWSTR key = PreferenceKey) {
        if (std::find(Presets.begin(), Presets.end(), percent) == Presets.end()) return ERROR_INVALID_PARAMETER;
        return RegSetKeyValueW(HKEY_CURRENT_USER, key, PreferenceName, REG_DWORD, &percent, sizeof(percent));
    }

    inline SIZE Fit(UINT dpi, DWORD percent, const RECT& workArea) {
        const auto width = workArea.right - workArea.left;
        const auto height = workArea.bottom - workArea.top;
        const SIZE requested{MulDiv(Cell.cx, dpi * percent, 9600), MulDiv(Cell.cy, dpi * percent, 9600)};
        if (requested.cx <= 0 || requested.cy <= 0 || width <= 0 || height <= 0) return {};
        if (requested.cx <= width && requested.cy <= height) return requested;

        if (static_cast<std::int64_t>(width) * requested.cy <= static_cast<std::int64_t>(height) * requested.cx) {
            return {width, std::clamp<LONG>(MulDiv(width, requested.cy, requested.cx), 1, height)};
        }
        return {std::clamp<LONG>(MulDiv(height, requested.cx, requested.cy), 1, width), height};
    }

    inline POINT ClampOrigin(POINT origin, SIZE size, const RECT& workArea) {
        return {std::clamp(origin.x, workArea.left, workArea.right - size.cx),
            std::clamp(origin.y, workArea.top, workArea.bottom - size.cy)};
    }

    inline POINT BottomCentered(const RECT& bounds, SIZE size, const RECT& workArea) {
        const auto center = bounds.left + (bounds.right - bounds.left) / 2;
        return ClampOrigin({center - size.cx / 2, bounds.bottom - size.cy}, size, workArea);
    }
}
