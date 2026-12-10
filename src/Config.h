#pragma once
#include <windows.h>
#include <string>
#include <unordered_set>

// Loads winpin.exclude.txt (next to the .exe) and exposes it as a case-insensitive
// set of excluded process executable names. Also owns the HKCU "run at startup" toggle and
// the keyboard-shortcut switch kept in HKCU\Software\WinPin.
// WinPin keeps no other files: the exclusion list exists only once the user opens it from
// the tray menu, so a plain install is WinPin.exe alone.
class Config {
public:
    void Load();
    void Reload();
    // Deletes files older versions left next to the exe: winpin-update.log, and an exclusion
    // list that has no entries (older versions created one on every start).
    void RemoveLegacyFiles() const;

    bool IsExcluded(const std::wstring& exeName) const;
    void OpenInEditor() const;

    bool IsStartupEnabled() const;
    void SetStartupEnabled(bool enabled);

    // Ctrl+Win+T pins/unpins the active window (on unless turned off in the tray menu).
    bool IsHotkeyEnabled() const { return m_hotkeyEnabled; }
    void SetHotkeyEnabled(bool enabled);

private:
    std::wstring GetExeDir() const;
    std::wstring GetExcludeFilePath() const;
    std::wstring GetExePath() const;

    void LoadSettings();

    std::unordered_set<std::wstring> m_excluded;
    bool m_hotkeyEnabled = true;
};
