#include "Config.h"
#include <shellapi.h>
#include <fstream>
#include <algorithm>
#include <cwchar>
#include <vector>

namespace {

std::wstring ToLower(std::wstring s) {
    std::transform(s.begin(), s.end(), s.begin(), [](wchar_t c) { return static_cast<wchar_t>(towlower(c)); });
    return s;
}

std::wstring Trim(const std::wstring& s) {
    size_t start = s.find_first_not_of(L" \t\r\n");
    if (start == std::wstring::npos) return L"";
    size_t end = s.find_last_not_of(L" \t\r\n");
    return s.substr(start, end - start + 1);
}

constexpr wchar_t kRunKeyPath[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t kRunValueName[] = L"WinPin";
constexpr wchar_t kSettingsKeyPath[] = L"Software\\WinPin";
constexpr wchar_t kHotkeyValueName[] = L"Hotkey";
constexpr wchar_t kAlwaysOnTopValueName[] = L"AlwaysOnTopApps";
constexpr wchar_t kExcludeTemplate[] =
    L"# WinPin exclusion list\r\n"
    L"# One process executable name per line (e.g. notepad.exe). Case-insensitive.\r\n"
    L"# Lines starting with # are comments.\r\n";

// Reads the entries of an exclusion list into out. False if the file can't be opened.
bool ReadEntries(const std::wstring& path, std::unordered_set<std::wstring>& out) {
    std::wifstream file(path);
    if (!file.is_open()) return false;
    std::wstring line;
    while (std::getline(file, line)) {
        std::wstring trimmed = Trim(line);
        if (trimmed.empty() || trimmed[0] == L'#' || trimmed[0] == L';') continue;
        out.insert(ToLower(trimmed));
    }
    return true;
}

} // namespace

std::wstring Config::GetExePath() const {
    wchar_t path[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    return path;
}

std::wstring Config::GetExeDir() const {
    std::wstring path = GetExePath();
    size_t pos = path.find_last_of(L"\\/");
    return pos == std::wstring::npos ? L"." : path.substr(0, pos);
}

std::wstring Config::GetExcludeFilePath() const {
    return GetExeDir() + L"\\winpin.exclude.txt";
}

void Config::Load() {
    m_excluded.clear();
    // No file is fine: nothing is excluded. It is created only when the user opens it.
    ReadEntries(GetExcludeFilePath(), m_excluded);
    LoadSettings();
}

void Config::Reload() {
    Load();
}

bool Config::IsExcluded(const std::wstring& exeName) const {
    return m_excluded.count(ToLower(exeName)) > 0;
}

void Config::RemoveLegacyFiles() const {
    DeleteFileW((GetExeDir() + L"\\winpin-update.log").c_str());
    std::unordered_set<std::wstring> entries;
    if (ReadEntries(GetExcludeFilePath(), entries) && entries.empty()) DeleteFileW(GetExcludeFilePath().c_str());
}

void Config::OpenInEditor() const {
    std::wstring path = GetExcludeFilePath();
    if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) {
        std::wofstream out(path);
        if (out.is_open()) out << kExcludeTemplate;
    }
    ShellExecuteW(nullptr, L"open", L"notepad.exe", path.c_str(), nullptr, SW_SHOWNORMAL);
}

bool Config::IsStartupEnabled() const {
    HKEY hKey;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKeyPath, 0, KEY_READ, &hKey) != ERROR_SUCCESS) return false;
    bool exists = RegQueryValueExW(hKey, kRunValueName, nullptr, nullptr, nullptr, nullptr) == ERROR_SUCCESS;
    RegCloseKey(hKey);
    return exists;
}

void Config::SetStartupEnabled(bool enabled) {
    HKEY hKey;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKeyPath, 0, KEY_SET_VALUE, &hKey) != ERROR_SUCCESS) return;

    if (enabled) {
        std::wstring quoted = L"\"" + GetExePath() + L"\"";
        RegSetValueExW(hKey, kRunValueName, 0, REG_SZ,
                       reinterpret_cast<const BYTE*>(quoted.c_str()),
                       static_cast<DWORD>((quoted.size() + 1) * sizeof(wchar_t)));
    } else {
        RegDeleteValueW(hKey, kRunValueName);
    }

    RegCloseKey(hKey);
}

void Config::LoadSettings() {
    m_hotkeyEnabled = true;
    m_alwaysOnTop.clear();
    HKEY hKey;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kSettingsKeyPath, 0, KEY_READ, &hKey) != ERROR_SUCCESS) return;
    DWORD value = 1, size = sizeof(value), type = 0;
    if (RegQueryValueExW(hKey, kHotkeyValueName, nullptr, &type, reinterpret_cast<BYTE*>(&value), &size) ==
            ERROR_SUCCESS &&
        type == REG_DWORD) {
        m_hotkeyEnabled = value != 0;
    }
    DWORD bytes = 0;
    if (RegQueryValueExW(hKey, kAlwaysOnTopValueName, nullptr, &type, nullptr, &bytes) == ERROR_SUCCESS &&
        type == REG_MULTI_SZ && bytes > 0) {
        std::vector<wchar_t> buf(bytes / sizeof(wchar_t) + 2, L'\0');
        if (RegQueryValueExW(hKey, kAlwaysOnTopValueName, nullptr, &type, reinterpret_cast<BYTE*>(buf.data()), &bytes) ==
            ERROR_SUCCESS) {
            for (const wchar_t* p = buf.data(); *p; p += wcslen(p) + 1) {
                std::wstring name = Trim(p);
                if (!name.empty()) m_alwaysOnTop.insert(ToLower(name));
            }
        }
    }
    RegCloseKey(hKey);
}

void Config::SetHotkeyEnabled(bool enabled) {
    m_hotkeyEnabled = enabled;
    HKEY hKey;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kSettingsKeyPath, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &hKey, nullptr) !=
        ERROR_SUCCESS) {
        return;
    }
    DWORD value = enabled ? 1 : 0;
    RegSetValueExW(hKey, kHotkeyValueName, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&value), sizeof(value));
    RegCloseKey(hKey);
}

bool Config::IsAlwaysOnTopApp(const std::wstring& exeName) const {
    return !exeName.empty() && m_alwaysOnTop.count(ToLower(exeName)) > 0;
}

void Config::SetAlwaysOnTopApp(const std::wstring& exeName, bool on) {
    if (exeName.empty()) return;
    if (on) m_alwaysOnTop.insert(ToLower(exeName));
    else m_alwaysOnTop.erase(ToLower(exeName));
    SaveAlwaysOnTopApps();
}

std::vector<std::wstring> Config::AlwaysOnTopApps() const {
    std::vector<std::wstring> apps(m_alwaysOnTop.begin(), m_alwaysOnTop.end());
    std::sort(apps.begin(), apps.end());
    return apps;
}

void Config::SaveAlwaysOnTopApps() const {
    HKEY hKey;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kSettingsKeyPath, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &hKey, nullptr) !=
        ERROR_SUCCESS) {
        return;
    }
    if (m_alwaysOnTop.empty()) {
        RegDeleteValueW(hKey, kAlwaysOnTopValueName);
    } else {
        std::wstring multi;
        for (const std::wstring& app : AlwaysOnTopApps()) {
            multi += app;
            multi.push_back(L'\0');
        }
        multi.push_back(L'\0');
        RegSetValueExW(hKey, kAlwaysOnTopValueName, 0, REG_MULTI_SZ, reinterpret_cast<const BYTE*>(multi.data()),
                       static_cast<DWORD>(multi.size() * sizeof(wchar_t)));
    }
    RegCloseKey(hKey);
}
