#pragma once

#include <windows.h>

#include <algorithm>
#include <cmath>

#include "pet_scale.h"

namespace PetSize {
    inline constexpr SIZE Cell{192, 208};
    inline constexpr wchar_t PreferenceKey[] = L"Software\\LittleHippo\\Desktop";
    inline constexpr wchar_t PreferenceName[] = L"PetScaleHundredths";
    inline constexpr wchar_t LegacyPreferenceName[] = L"SizePercent";

    inline PetScale::Value ReadPreference(PCWSTR key = PreferenceKey) {
        const auto read = [key](PCWSTR name) {
            DWORD value = 0;
            DWORD length = sizeof(value);
            const auto result = RegGetValueW(HKEY_CURRENT_USER, key, name, RRF_RT_REG_DWORD, nullptr, &value, &length);
            return result == ERROR_SUCCESS && length == sizeof(value) ? value : 0;
        };
        if (const auto scale = read(PreferenceName); scale >= PetScale::Minimum) return scale;
        const auto percent = read(LegacyPreferenceName);
        if (percent > 0 && percent <= PetScale::Maximum / PetScale::UnitsPerPercent) {
            return percent * PetScale::UnitsPerPercent;
        }
        return PetScale::Default;
    }

    inline LSTATUS SavePreference(PetScale::Value scale, PCWSTR key = PreferenceKey) {
        if (scale < PetScale::Minimum) return ERROR_INVALID_PARAMETER;
        const DWORD value = scale;
        return RegSetKeyValueW(HKEY_CURRENT_USER, key, PreferenceName, REG_DWORD, &value, sizeof(value));
    }

    inline SIZE Fit(UINT dpi, PetScale::Value scale, const RECT& workArea) {
        const auto width = workArea.right - workArea.left;
        const auto height = workArea.bottom - workArea.top;
        const auto factor = dpi / 96.0;
        const auto fitted = PetScale::Dimensions(scale, Cell.cx * factor, Cell.cy * factor, width, height);
        return {std::lround(fitted.width), std::lround(fitted.height)};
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
