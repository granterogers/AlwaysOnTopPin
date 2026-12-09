#include "Config.h"
#include <shellapi.h>
#include <fstream>
#include <algorithm>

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
    std::wstring path = GetExcludeFilePath();

    std::wifstream file(path);
    if (!file.is_open()) {
        std::wofstream out(path);
        if (out.is_open()) {
            out << L"# WinPin exclusion list\r\n"
                   L"# One process executable name per line (e.g. notepad.exe). Case-insensitive.\r\n"
                   L"# Lines starting with # are comments.\r\n";
        }
        return;
    }

    std::wstring line;
    while (std::getline(file, line)) {
        std::wstring trimmed = Trim(line);
        if (trimmed.empty() || trimmed[0] == L'#' || trimmed[0] == L';') continue;
        m_excluded.insert(ToLower(trimmed));
    }
}

void Config::Reload() {
    Load();
}

bool Config::IsExcluded(const std::wstring& exeName) const {
    return m_excluded.count(ToLower(exeName)) > 0;
}

void Config::OpenInEditor() const {
    std::wstring path = GetExcludeFilePath();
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
