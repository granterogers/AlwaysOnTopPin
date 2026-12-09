#pragma once
#include <windows.h>
#include <string>
#include <unordered_set>

// Loads winpin.exclude.txt (next to the .exe) and exposes it as a case-insensitive
// set of excluded process executable names. Also owns the HKCU "run at startup" toggle.
class Config {
public:
    void Load();
    void Reload();

    bool IsExcluded(const std::wstring& exeName) const;
    void OpenInEditor() const;

    bool IsStartupEnabled() const;
    void SetStartupEnabled(bool enabled);

private:
    std::wstring GetExeDir() const;
    std::wstring GetExcludeFilePath() const;
    std::wstring GetExePath() const;

    std::unordered_set<std::wstring> m_excluded;
};
