#pragma once
#include <windows.h>
#include <atomic>
#include <functional>
#include <memory>
#include <string>

// Posted to the owner window when a check finishes; lParam is an UpdateResult* that
// Updater::OnResult takes ownership of.
#define WM_WINPIN_UPDATER (WM_APP + 2)

// Keeps WinPin up to date from GitHub Releases.
//
// A worker thread asks the GitHub API for the latest release shortly after start and then
// every 15 minutes (or when the user picks "Check for Updates"). If it is newer than this
// build, WinPin.exe is downloaded next to the running exe, its SHA-256 is checked against the
// digest GitHub publishes for the asset, and then, on the UI thread, the running exe is
// renamed aside, the new one moved into its place and started, and this instance exits. The
// new instance waits for this one to exit (single-instance mutex) and deletes the old file.
// No reboot is ever needed. Background checks are silent; failures are retried at the next
// check (and logged only to the opt-in WINPIN_TRACE file).
class Updater {
public:
    explicit Updater(HWND owner);
    ~Updater();

    // Starts the schedule (timers on the owner window).
    void Start();
    // Call from the owner's WM_TIMER; returns true if the timer was the updater's.
    bool OnTimer(UINT_PTR timerId);
    // Starts a check now unless one is already running. Interactive checks report their result
    // through Notify; background ones are silent.
    void CheckNow(bool interactive);
    // Call from the owner's WM_WINPIN_UPDATER. Returns true when an update was installed and
    // the new version started: the caller must then exit promptly.
    bool OnResult(LPARAM lParam);

    // Balloon/notification sink for interactive results (title, message).
    std::function<void(const std::wstring&, const std::wstring&)> Notify;

    // Startup helpers (before the UI exists).
    // True if this process was started by an update (--after-update on the command line).
    static bool StartedByUpdate();
    // Deletes WinPin.exe.old / WinPin.exe.new left by an update; retried by the cleanup timer.
    static bool DeleteLeftovers();

    static const wchar_t* CurrentVersion();

private:
    HWND m_owner;
    // Shared with the worker thread, which may outlive this object at exit.
    std::shared_ptr<std::atomic<bool>> m_busy = std::make_shared<std::atomic<bool>>(false);
    int m_cleanupTries = 0;
};
