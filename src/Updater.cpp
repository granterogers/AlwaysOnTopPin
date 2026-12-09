#include "Updater.h"
#include "Json.h"
#include "version.h"
#include <winhttp.h>
#include <bcrypt.h>
#include <shellapi.h>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

namespace {

constexpr wchar_t kLatestReleaseUrl[] =
    L"https://api.github.com/repos/granterogers/AlwaysOnTopPin/releases/latest";
constexpr char kAssetName[] = "WinPin.exe";
constexpr char kChecksumAssetName[] = "WinPin.exe.sha256";

constexpr UINT kFirstCheckDelayMs = 60 * 1000;      // let login settle first
constexpr UINT kCheckIntervalMs = 15 * 60 * 1000;   // then every 15 minutes
constexpr UINT kCleanupRetryMs = 2000;
constexpr int kCleanupMaxTries = 15;

constexpr UINT_PTR kTimerFirstCheck = 0x5701;
constexpr UINT_PTR kTimerInterval = 0x5702;
constexpr UINT_PTR kTimerCleanup = 0x5703;

constexpr size_t kMaxJsonBytes = 4 * 1024 * 1024;
constexpr size_t kMaxExeBytes = 64 * 1024 * 1024;
constexpr size_t kMaxChecksumBytes = 4096;

struct UpdateResult {
    enum class Kind { UpToDate, Ready, Failed } kind = Kind::Failed;
    bool interactive = false;
    std::wstring version; // latest release version, e.g. 2.1.0
    std::wstring staged;  // verified new exe, ready to swap in
    std::wstring error;
};

// ---------- paths, log ----------

std::wstring ExePath() {
    std::wstring path(32768, L'\0');
    DWORD n = GetModuleFileNameW(nullptr, &path[0], static_cast<DWORD>(path.size()));
    path.resize(n);
    return path;
}

std::wstring ExeDir() {
    std::wstring p = ExePath();
    size_t pos = p.find_last_of(L"\\/");
    return pos == std::wstring::npos ? L"." : p.substr(0, pos);
}

std::wstring OldPath() { return ExePath() + L".old"; }
std::wstring StagedPath() { return ExePath() + L".new"; }

std::string ToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), &s[0], n, nullptr, nullptr);
    return s;
}

std::wstring ToWide(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), &w[0], n);
    return w;
}

// Appends a line to winpin-update.log next to the exe (kept small).
void Log(const std::wstring& line) {
    std::wstring path = ExeDir() + L"\\winpin-update.log";
    WIN32_FILE_ATTRIBUTE_DATA fa{};
    if (GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fa) && fa.nFileSizeLow > 256 * 1024) {
        DeleteFileW(path.c_str());
    }
    HANDLE f = CreateFileW(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                           OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return;
    SYSTEMTIME st{};
    GetLocalTime(&st);
    wchar_t stamp[64];
    swprintf_s(stamp, L"%04u-%02u-%02u %02u:%02u:%02u [%lu] v%s ", st.wYear, st.wMonth, st.wDay, st.wHour,
               st.wMinute, st.wSecond, GetCurrentProcessId(), WINPIN_VERSION_WSTR);
    std::string text = ToUtf8(stamp + line + L"\r\n");
    DWORD written = 0;
    WriteFile(f, text.data(), static_cast<DWORD>(text.size()), &written, nullptr);
    CloseHandle(f);
}

// ---------- configuration (test builds can redirect it) ----------

#ifdef WINPIN_UPDATE_TEST
std::wstring Env(const wchar_t* name) {
    wchar_t buf[2048];
    DWORD n = GetEnvironmentVariableW(name, buf, 2048);
    return n > 0 && n < 2048 ? std::wstring(buf, n) : std::wstring();
}
UINT EnvMs(const wchar_t* name, UINT def) {
    std::wstring v = Env(name);
    return v.empty() ? def : static_cast<UINT>(_wtoi(v.c_str()));
}
std::wstring LatestUrl() {
    std::wstring v = Env(L"WINPIN_UPDATE_URL");
    return v.empty() ? kLatestReleaseUrl : v;
}
UINT FirstDelayMs() { return EnvMs(L"WINPIN_UPDATE_FIRST_MS", kFirstCheckDelayMs); }
UINT IntervalMs() { return EnvMs(L"WINPIN_UPDATE_INTERVAL_MS", kCheckIntervalMs); }
#else
std::wstring LatestUrl() { return kLatestReleaseUrl; }
UINT FirstDelayMs() { return kFirstCheckDelayMs; }
UINT IntervalMs() { return kCheckIntervalMs; }
#endif

// ---------- versions ----------

struct Version {
    int part[3] = {0, 0, 0};
};

// "v2.1.0", "2.1", "V3" -> numbers; anything after '-' or '+' (pre-release/build) is ignored.
bool ParseVersion(const std::string& text, Version& out) {
    size_t i = 0;
    if (i < text.size() && (text[i] == 'v' || text[i] == 'V')) ++i;
    int idx = 0;
    bool any = false;
    while (i < text.size() && idx < 3) {
        if (text[i] < '0' || text[i] > '9') return false;
        int value = 0;
        while (i < text.size() && text[i] >= '0' && text[i] <= '9') {
            value = value * 10 + (text[i] - '0');
            if (value > 1000000) return false;
            ++i;
        }
        out.part[idx++] = value;
        any = true;
        if (i < text.size() && text[i] == '.') { ++i; continue; }
        break;
    }
    return any && (i == text.size() || text[i] == '-' || text[i] == '+');
}

int Compare(const Version& a, const Version& b) {
    for (int i = 0; i < 3; ++i) {
        if (a.part[i] != b.part[i]) return a.part[i] < b.part[i] ? -1 : 1;
    }
    return 0;
}

std::wstring ToString(const Version& v) {
    wchar_t buf[48];
    swprintf_s(buf, L"%d.%d.%d", v.part[0], v.part[1], v.part[2]);
    return buf;
}

// ---------- SHA-256 ----------

class Sha256 {
public:
    Sha256() {
        if (BCryptOpenAlgorithmProvider(&m_alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) == 0) {
            BCryptCreateHash(m_alg, &m_hash, nullptr, 0, nullptr, 0, 0);
        }
    }
    ~Sha256() {
        if (m_hash) BCryptDestroyHash(m_hash);
        if (m_alg) BCryptCloseAlgorithmProvider(m_alg, 0);
    }
    bool Ok() const { return m_hash != nullptr; }
    void Update(const void* data, DWORD size) {
        BCryptHashData(m_hash, static_cast<PUCHAR>(const_cast<void*>(data)), size, 0);
    }
    std::string HexDigest() {
        unsigned char digest[32] = {};
        if (BCryptFinishHash(m_hash, digest, sizeof(digest), 0) != 0) return {};
        static const char* hex = "0123456789abcdef";
        std::string out;
        for (unsigned char b : digest) {
            out += hex[b >> 4];
            out += hex[b & 15];
        }
        return out;
    }

private:
    BCRYPT_ALG_HANDLE m_alg = nullptr;
    BCRYPT_HASH_HANDLE m_hash = nullptr;
};

bool IsHex64(const std::string& s) {
    if (s.size() != 64) return false;
    for (char c : s) {
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
    }
    return true;
}

std::string Lower(std::string s) {
    for (char& c : s) {
        if (c >= 'A' && c <= 'F') c = static_cast<char>(c - 'A' + 'a');
    }
    return s;
}

// ---------- HTTP ----------

struct WinHttpHandle {
    HINTERNET h = nullptr;
    ~WinHttpHandle() {
        if (h) WinHttpCloseHandle(h);
    }
};

// GET url; every chunk of the body goes to sink (return false to abort). Follows redirects
// (GitHub serves release assets from another host). HTTPS only, except in test builds.
bool HttpGet(const std::wstring& url, const wchar_t* extraHeaders, size_t maxBytes,
             const std::function<bool(const char*, DWORD)>& sink, std::wstring& error) {
    URL_COMPONENTS uc{};
    uc.dwStructSize = sizeof(uc);
    wchar_t host[256] = {};
    std::vector<wchar_t> path(4096), extra(4096);
    uc.lpszHostName = host;
    uc.dwHostNameLength = 256;
    uc.lpszUrlPath = path.data();
    uc.dwUrlPathLength = static_cast<DWORD>(path.size());
    uc.lpszExtraInfo = extra.data();
    uc.dwExtraInfoLength = static_cast<DWORD>(extra.size());
    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &uc)) {
        error = L"bad URL";
        return false;
    }
    bool https = uc.nScheme == INTERNET_SCHEME_HTTPS;
#ifndef WINPIN_UPDATE_TEST
    if (!https) {
        error = L"refusing a non-HTTPS URL";
        return false;
    }
#endif

    WinHttpHandle session;
    std::wstring agent = std::wstring(L"WinPin-Updater/") + WINPIN_VERSION_WSTR;
    session.h = WinHttpOpen(agent.c_str(), WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                            WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session.h) {
        // WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY needs Windows 8.1+.
        session.h = WinHttpOpen(agent.c_str(), WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME,
                                WINHTTP_NO_PROXY_BYPASS, 0);
    }
    if (!session.h) {
        error = L"WinHttpOpen failed";
        return false;
    }
    WinHttpSetTimeouts(session.h, 15000, 15000, 15000, 30000);
    DWORD protocols = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
#ifdef WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3
    DWORD withTls13 = protocols | WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3;
    if (!WinHttpSetOption(session.h, WINHTTP_OPTION_SECURE_PROTOCOLS, &withTls13, sizeof(withTls13)))
#endif
        WinHttpSetOption(session.h, WINHTTP_OPTION_SECURE_PROTOCOLS, &protocols, sizeof(protocols));

    WinHttpHandle connect;
    connect.h = WinHttpConnect(session.h, host, uc.nPort, 0);
    if (!connect.h) {
        error = L"cannot connect";
        return false;
    }
    std::wstring object = std::wstring(uc.lpszUrlPath, uc.dwUrlPathLength) +
                          std::wstring(uc.lpszExtraInfo, uc.dwExtraInfoLength);
    WinHttpHandle request;
    request.h = WinHttpOpenRequest(connect.h, L"GET", object.c_str(), nullptr, WINHTTP_NO_REFERER,
                                   WINHTTP_DEFAULT_ACCEPT_TYPES, https ? WINHTTP_FLAG_SECURE : 0);
    if (!request.h) {
        error = L"cannot open request";
        return false;
    }
    if (!WinHttpSendRequest(request.h, extraHeaders ? extraHeaders : WINHTTP_NO_ADDITIONAL_HEADERS,
                            extraHeaders ? static_cast<DWORD>(-1L) : 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !WinHttpReceiveResponse(request.h, nullptr)) {
        wchar_t buf[64];
        swprintf_s(buf, L"network error %lu", GetLastError());
        error = buf;
        return false;
    }

    DWORD status = 0, len = sizeof(status);
    WinHttpQueryHeaders(request.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                        WINHTTP_HEADER_NAME_BY_INDEX, &status, &len, WINHTTP_NO_HEADER_INDEX);
    if (status != 200) {
        wchar_t buf[64];
        swprintf_s(buf, L"HTTP %lu", status);
        error = buf;
        return false;
    }

    size_t total = 0;
    std::vector<char> buf(64 * 1024);
    for (;;) {
        DWORD read = 0;
        if (!WinHttpReadData(request.h, buf.data(), static_cast<DWORD>(buf.size()), &read)) {
            error = L"download interrupted";
            return false;
        }
        if (read == 0) break;
        total += read;
        if (total > maxBytes) {
            error = L"response too large";
            return false;
        }
        if (!sink(buf.data(), read)) {
            error = L"cannot write download";
            return false;
        }
    }
    return true;
}

bool HttpGetString(const std::wstring& url, const wchar_t* headers, size_t maxBytes, std::string& out,
                   std::wstring& error) {
    out.clear();
    return HttpGet(url, headers, maxBytes, [&](const char* p, DWORD n) {
        out.append(p, n);
        return true;
    }, error);
}

// ---------- the check ----------

void Check(UpdateResult& r) {
    const wchar_t* apiHeaders = L"Accept: application/vnd.github+json\r\nX-GitHub-Api-Version: 2022-11-28\r\n";
    std::string body;
    std::wstring err;
    if (!HttpGetString(LatestUrl(), apiHeaders, kMaxJsonBytes, body, err)) {
        r.error = L"could not reach GitHub (" + err + L")";
        return;
    }
    json::Value release;
    if (!json::Parse(body, release) || release.type != json::Value::Type::Object) {
        r.error = L"unexpected reply from GitHub";
        return;
    }
    const std::string* tag = release.GetString("tag_name");
    Version latest, current;
    ParseVersion(WINPIN_VERSION_STR, current);
    if (!tag || !ParseVersion(*tag, latest)) {
        r.error = L"latest release has no version tag";
        return;
    }
    r.version = ToString(latest);
    if (Compare(latest, current) <= 0) {
        r.kind = UpdateResult::Kind::UpToDate;
        return;
    }

    // The exe asset and its SHA-256: GitHub's own digest for the asset, or else the published
    // WinPin.exe.sha256 file. Never install anything that can't be verified.
    const json::Value* assets = release.Get("assets");
    std::string exeUrl, expected, checksumUrl;
    if (assets && assets->type == json::Value::Type::Array) {
        for (const json::Value& a : assets->items) {
            const std::string* name = a.GetString("name");
            const std::string* url = a.GetString("browser_download_url");
            if (!name || !url) continue;
            if (*name == kAssetName) {
                exeUrl = *url;
                const std::string* digest = a.GetString("digest");
                if (digest && digest->rfind("sha256:", 0) == 0) expected = Lower(digest->substr(7));
            } else if (*name == kChecksumAssetName) {
                checksumUrl = *url;
            }
        }
    }
    if (exeUrl.empty()) {
        r.error = L"release v" + r.version + L" has no WinPin.exe";
        return;
    }
    if (!IsHex64(expected) && !checksumUrl.empty()) {
        std::string sums;
        if (HttpGetString(ToWide(checksumUrl), nullptr, kMaxChecksumBytes, sums, err) && sums.size() >= 64) {
            expected = Lower(sums.substr(0, 64));
        }
    }
    if (!IsHex64(expected)) {
        r.error = L"release v" + r.version + L" has no SHA-256 for WinPin.exe";
        return;
    }

    // Download next to the running exe (same volume, so the swap is a rename), hashing as we go.
    std::wstring staged = StagedPath();
    HANDLE f = CreateFileW(staged.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) {
        r.error = L"cannot write to the WinPin folder (" + ExeDir() + L")";
        return;
    }
    Sha256 sha;
    std::string head;
    bool ok = sha.Ok() && HttpGet(ToWide(exeUrl), nullptr, kMaxExeBytes, [&](const char* p, DWORD n) {
        if (head.size() < 2) head.append(p, n < 2 ? n : 2);
        sha.Update(p, n);
        DWORD written = 0;
        return WriteFile(f, p, n, &written, nullptr) && written == n;
    }, err);
    CloseHandle(f);
    if (!ok) {
        DeleteFileW(staged.c_str());
        r.error = L"download failed (" + err + L")";
        return;
    }
    std::string actual = sha.HexDigest();
    if (actual != expected || head.size() < 2 || head[0] != 'M' || head[1] != 'Z') {
        DeleteFileW(staged.c_str());
        r.error = L"downloaded file failed verification (SHA-256 " + ToWide(actual) + L", expected " +
                  ToWide(expected) + L")";
        return;
    }
    r.staged = staged;
    r.kind = UpdateResult::Kind::Ready;
}

struct WorkerArgs {
    HWND owner;
    bool interactive;
    std::shared_ptr<std::atomic<bool>> busy;
};

DWORD WINAPI Worker(LPVOID param) {
    std::unique_ptr<WorkerArgs> args(static_cast<WorkerArgs*>(param));
    auto* r = new UpdateResult;
    r->interactive = args->interactive;
    Check(*r);
    switch (r->kind) {
        case UpdateResult::Kind::UpToDate: Log(L"check: up to date (latest v" + r->version + L")"); break;
        case UpdateResult::Kind::Ready: Log(L"check: v" + r->version + L" downloaded and verified"); break;
        case UpdateResult::Kind::Failed: Log(L"check failed: " + r->error); break;
    }
    args->busy->store(false);
    if (!PostMessageW(args->owner, WM_WINPIN_UPDATER, 0, reinterpret_cast<LPARAM>(r))) delete r;
    return 0;
}

// Swaps the verified exe into place and starts it. Rolls back on failure.
bool Install(const std::wstring& staged, bool notify, std::wstring& error) {
    std::wstring exe = ExePath(), old = OldPath();
    DeleteFileW(old.c_str());
    // A running exe can be renamed (not overwritten or deleted) on NTFS.
    if (!MoveFileExW(exe.c_str(), old.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        error = L"cannot move the running exe aside";
        return false;
    }
    if (!MoveFileExW(staged.c_str(), exe.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        MoveFileExW(old.c_str(), exe.c_str(), MOVEFILE_REPLACE_EXISTING);
        error = L"cannot move the new exe into place";
        return false;
    }
    std::wstring cmd = L"\"" + exe + L"\" --after-update" + (notify ? L" --notify" : L"");
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    std::wstring dir = ExeDir();
    if (!CreateProcessW(exe.c_str(), &cmd[0], nullptr, nullptr, FALSE, 0, nullptr, dir.c_str(), &si, &pi)) {
        wchar_t buf[64];
        swprintf_s(buf, L"cannot start the new version (error %lu)", GetLastError());
        error = buf;
        // Put the old exe back.
        DeleteFileW(exe.c_str());
        MoveFileExW(old.c_str(), exe.c_str(), MOVEFILE_REPLACE_EXISTING);
        return false;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

bool HasArg(const wchar_t* flag) {
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    bool found = false;
    for (int i = 1; argv && i < argc; ++i) {
        if (_wcsicmp(argv[i], flag) == 0) found = true;
    }
    if (argv) LocalFree(argv);
    return found;
}

} // namespace

Updater::Updater(HWND owner) : m_owner(owner) {}

Updater::~Updater() {
    KillTimer(m_owner, kTimerFirstCheck);
    KillTimer(m_owner, kTimerInterval);
    KillTimer(m_owner, kTimerCleanup);
}

const wchar_t* Updater::CurrentVersion() { return WINPIN_VERSION_WSTR; }

bool Updater::StartedByUpdate() { return HasArg(L"--after-update"); }

bool Updater::DeleteLeftovers() {
    bool clean = true;
    for (const std::wstring& p : {OldPath(), StagedPath()}) {
        if (GetFileAttributesW(p.c_str()) == INVALID_FILE_ATTRIBUTES) continue;
        if (!DeleteFileW(p.c_str()) && GetLastError() != ERROR_FILE_NOT_FOUND) clean = false;
    }
    return clean;
}

void Updater::Start() {
    if (StartedByUpdate()) {
        Log(L"started after update");
        if (HasArg(L"--notify") && Notify) {
            Notify(L"WinPin updated", std::wstring(L"WinPin was updated to v") + WINPIN_VERSION_WSTR + L".");
        }
    }
    if (!DeleteLeftovers()) SetTimer(m_owner, kTimerCleanup, kCleanupRetryMs, nullptr);
    SetTimer(m_owner, kTimerFirstCheck, FirstDelayMs(), nullptr);
}

bool Updater::OnTimer(UINT_PTR timerId) {
    switch (timerId) {
        case kTimerFirstCheck:
            KillTimer(m_owner, kTimerFirstCheck);
            SetTimer(m_owner, kTimerInterval, IntervalMs(), nullptr);
            CheckNow(false);
            return true;
        case kTimerInterval:
            CheckNow(false);
            return true;
        case kTimerCleanup:
            if (DeleteLeftovers() || ++m_cleanupTries >= kCleanupMaxTries) KillTimer(m_owner, kTimerCleanup);
            return true;
        default:
            return false;
    }
}

void Updater::CheckNow(bool interactive) {
    bool expected = false;
    if (!m_busy->compare_exchange_strong(expected, true)) {
        if (interactive && Notify) Notify(L"WinPin", L"Already checking for updates.");
        return;
    }
    auto* args = new WorkerArgs{m_owner, interactive, m_busy};
    HANDLE thread = CreateThread(nullptr, 0, &Worker, args, 0, nullptr);
    if (!thread) {
        delete args;
        m_busy->store(false);
        return;
    }
    CloseHandle(thread);
    if (interactive && Notify) Notify(L"WinPin", L"Checking for updates...");
}

bool Updater::OnResult(LPARAM lParam) {
    std::unique_ptr<UpdateResult> r(reinterpret_cast<UpdateResult*>(lParam));
    if (!r) return false;
    switch (r->kind) {
        case UpdateResult::Kind::UpToDate:
            if (r->interactive && Notify) {
                Notify(L"WinPin", std::wstring(L"You have the latest version (v") + WINPIN_VERSION_WSTR + L").");
            }
            return false;
        case UpdateResult::Kind::Failed:
            if (r->interactive && Notify) Notify(L"WinPin", L"Couldn't check for updates: " + r->error + L".");
            return false;
        case UpdateResult::Kind::Ready: {
            std::wstring error;
            if (Install(r->staged, r->interactive, error)) {
                Log(L"installed v" + r->version + L", restarting");
                return true;
            }
            Log(L"install failed: " + error);
            DeleteFileW(r->staged.c_str());
            if (r->interactive && Notify) Notify(L"WinPin", L"Couldn't install the update: " + error + L".");
            return false;
        }
    }
    return false;
}
