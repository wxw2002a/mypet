#pragma once

#include <windows.h>

#include <array>
#include <string>
#include <string_view>

class StartupPreference {
public:
    inline static constexpr wchar_t ValueName[] = L"LittleHippoV2";

    StartupPreference() = default;
    explicit StartupPreference(std::wstring_view subkey) : subkey_(subkey) {}

    bool Enabled() const {
        bool enabled = false;
        return ReadEnabled(enabled) == ERROR_SUCCESS && enabled;
    }

    LSTATUS ReadEnabled(bool& enabled) const {
        enabled = false;
        Command stored{};
        DWORD storedSize = 0;
        const auto read = ReadCommand(stored, storedSize);
        if (Missing(read)) return ERROR_SUCCESS;
        if (read != ERROR_SUCCESS) return read;

        Command expected{};
        DWORD expectedSize = 0;
        const auto command = CurrentCommand(expected, expectedSize);
        if (command != ERROR_SUCCESS) return command;

        enabled = storedSize == expectedSize &&
            CompareStringOrdinal(stored.data(), -1, expected.data(), -1, TRUE) == CSTR_EQUAL;
        return ERROR_SUCCESS;
    }

    void AdoptExistingRegistration() const {
        Command stored{};
        DWORD storedSize = 0;
        if (ReadCommand(stored, storedSize) != ERROR_SUCCESS ||
            storedSize < sizeof(wchar_t) || storedSize % sizeof(wchar_t) != 0) return;

        // Earlier portable builds wrote a quoted executable path with no arguments.
        const std::wstring_view registered(stored.data(), storedSize / sizeof(wchar_t) - 1);
        constexpr std::wstring_view suffix = L"\\LittleHippoV2.exe\"";
        if (registered.size() <= suffix.size() || registered.front() != L'"' ||
            registered.find(L'\0') != std::wstring_view::npos ||
            registered.find(L'"', 1) != registered.size() - 1 ||
            CompareStringOrdinal(registered.data() + registered.size() - suffix.size(), -1,
                suffix.data(), -1, TRUE) != CSTR_EQUAL) return;

        Command expected{};
        DWORD expectedSize = 0;
        if (CurrentCommand(expected, expectedSize) == ERROR_SUCCESS &&
            CompareStringOrdinal(stored.data(), -1, expected.data(), -1, TRUE) != CSTR_EQUAL) {
            SetEnabled(true);
        }
    }

    LSTATUS SetEnabled(bool enabled) const {
        if (!enabled) {
            const auto removed = RegDeleteKeyValueW(HKEY_CURRENT_USER, subkey_.c_str(), ValueName);
            return Missing(removed) ? ERROR_SUCCESS : removed;
        }

        Command command{};
        DWORD size = 0;
        const auto prepared = CurrentCommand(command, size);
        if (prepared != ERROR_SUCCESS) return prepared;

        HKEY key = nullptr;
        const auto opened = RegCreateKeyExW(HKEY_CURRENT_USER, subkey_.c_str(), 0, nullptr,
            REG_OPTION_NON_VOLATILE, KEY_SET_VALUE, nullptr, &key, nullptr);
        if (opened != ERROR_SUCCESS) return opened;

        const auto written = RegSetValueExW(key, ValueName, 0, REG_SZ,
            reinterpret_cast<const BYTE*>(command.data()), size);
        const auto closed = RegCloseKey(key);
        return written == ERROR_SUCCESS ? closed : written;
    }

    LSTATUS Toggle(bool& enabled) const {
        const auto read = ReadEnabled(enabled);
        if (read != ERROR_SUCCESS) return read;
        const auto written = SetEnabled(!enabled);
        if (written == ERROR_SUCCESS) enabled = !enabled;
        return written;
    }

private:
    // The Run key permits 260 command characters, including quotes and excluding the null.
    static constexpr DWORD MaxCommandLength = 260;
    using Command = std::array<wchar_t, MaxCommandLength + 1>;

    static bool Missing(LSTATUS status) {
        return status == ERROR_FILE_NOT_FOUND || status == ERROR_PATH_NOT_FOUND;
    }

    LSTATUS ReadCommand(Command& command, DWORD& size) const {
        size = sizeof(command);
        return RegGetValueW(HKEY_CURRENT_USER, subkey_.c_str(), ValueName,
            RRF_RT_REG_SZ | RRF_NOEXPAND, nullptr, command.data(), &size);
    }

    static LSTATUS CurrentCommand(Command& command, DWORD& size) {
        const auto length = GetModuleFileNameW(nullptr, command.data() + 1, MaxCommandLength);
        if (length == 0) return GetLastError();
        if (length > MaxCommandLength - 2) return ERROR_FILENAME_EXCED_RANGE;

        command[0] = L'"';
        command[length + 1] = L'"';
        command[length + 2] = L'\0';
        size = static_cast<DWORD>((length + 3) * sizeof(wchar_t));
        return ERROR_SUCCESS;
    }

    std::wstring subkey_ = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
};
