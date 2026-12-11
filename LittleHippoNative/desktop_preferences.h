#pragma once

#include "pet_size.h"

namespace DesktopPreferences {
    inline constexpr wchar_t KeepOnTop[] = L"KeepOnTop";
    inline constexpr wchar_t MouseGestures[] = L"MouseGestures";
    inline constexpr wchar_t PauseIdle[] = L"PauseIdleMotion";
    inline constexpr wchar_t Position[] = L"Position";

    inline bool ReadFlag(PCWSTR name, bool fallback) {
        DWORD value{};
        DWORD size = sizeof(value);
        if (RegGetValueW(HKEY_CURRENT_USER, PetSize::PreferenceKey, name, RRF_RT_REG_DWORD, nullptr,
                &value, &size) != ERROR_SUCCESS || size != sizeof(value) || value > 1) return fallback;
        return value != 0;
    }

    inline bool SaveFlag(PCWSTR name, bool enabled) {
        const DWORD value = enabled ? 1 : 0;
        return RegSetKeyValueW(HKEY_CURRENT_USER, PetSize::PreferenceKey, name, REG_DWORD,
            &value, sizeof(value)) == ERROR_SUCCESS;
    }

    inline bool ReadPosition(POINT& point) {
        DWORD size = sizeof(point);
        return RegGetValueW(HKEY_CURRENT_USER, PetSize::PreferenceKey, Position, RRF_RT_REG_BINARY, nullptr,
            &point, &size) == ERROR_SUCCESS && size == sizeof(point);
    }

    inline bool SavePosition(POINT point) {
        return RegSetKeyValueW(HKEY_CURRENT_USER, PetSize::PreferenceKey, Position, REG_BINARY,
            &point, sizeof(point)) == ERROR_SUCCESS;
    }
}
