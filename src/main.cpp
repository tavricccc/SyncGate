#include "core.h"
#include "freesync.h"
#include "ui.h"
#include "../res/resource.h"
#include <commctrl.h>
#include <shellapi.h>
#include <shlobj.h>
#include <algorithm>
#include <cstdarg>
#include <cstdio>

constexpr UINT WM_TRAY = WM_APP + 1, WM_DRIVER = WM_APP + 2;
constexpr UINT_PTR TIMER_OFF = 1, TIMER_REOPEN = 2;
constexpr UINT OFF_DELAY = 500; // absorbs Alt-Tab and notification flicker
constexpr wchar_t RunKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t ApprovedKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run";
constexpr wchar_t RunName[] = L"FreeSyncWhitelist";
enum { CMD_OPEN = 1, CMD_ADD, CMD_AUTO, CMD_EXIT };

static FILE* g_log; // only with --log
static void Log(const wchar_t* f, ...) {
    if (!g_log) return;
    SYSTEMTIME t; GetLocalTime(&t); fwprintf(g_log, L"%02d:%02d:%02d.%03d ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
    va_list a; va_start(a, f); vfwprintf(g_log, f, a); va_end(a); fputwc(L'\n', g_log); fflush(g_log);
}

class App : public UiHost {
public:
    bool Init(HINSTANCE, const std::wstring& file);
    UiState State() override;
    void SetAutomatic(bool) override;
    void SetAutostart(bool) override;
    void AddApp(const std::wstring&) override;
    void RemoveApp(size_t) override;
    LRESULT Handle(HWND, UINT, WPARAM, LPARAM);
    void Evaluate(bool allowOff);
    void FollowMoves(HWND);
    void Shutdown();
    bool RestoreOnly(const std::wstring& file);
    HWND wnd = nullptr;
    HWINEVENTHOOK move = nullptr; DWORD movePid = 0; HMONITOR lastMon = nullptr;
private:
    std::wstring file_, lastApp_, error_;
    Config cfg_; FreeSync fs_; bool ready_ = false, closed_ = false, offPending_ = false; int tries_ = 0;
    HWINEVENTHOOK fg_ = nullptr, restore_ = nullptr;
    UINT taskbarMsg_ = 0, showMsg_ = 0; HICON on_ = nullptr, off_ = nullptr;
    void Reopen(); void RestoreAll(); void Tray(DWORD op); void Menu(); bool Store(); void Changed() { Tray(NIM_MODIFY); UiRefresh(); }
    void Retry();
};
static App g_app;

static std::wstring ExePath() { wchar_t b[2048]; GetModuleFileNameW(nullptr, b, 2048); return b; }
static bool AutostartOn() {
    if (RegGetValueW(HKEY_CURRENT_USER, RunKey, RunName, RRF_RT_REG_SZ, nullptr, nullptr, nullptr)) return false;
    BYTE b[64]{}; DWORD n = sizeof b; // Task Manager records a user-disabled entry with an odd first byte
    return RegGetValueW(HKEY_CURRENT_USER, ApprovedKey, RunName, RRF_RT_REG_BINARY, nullptr, b, &n) || !(b[0] & 1);
}
static std::wstring AutostartCmd() { return L"\"" + ExePath() + L"\" --tray"; }

static void CALLBACK OnEvent(HWINEVENTHOOK, DWORD ev, HWND h, LONG obj, LONG child, DWORD, DWORD) {
    if (ev == EVENT_OBJECT_LOCATIONCHANGE) {
        if (obj != OBJID_WINDOW || child != 0 || h != GetForegroundWindow()) return;
        HMONITOR m = MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST);
        if (m == g_app.lastMon) return;
    }
    g_app.Evaluate(false);
}

bool App::Store() {
    bool ok = Save(file_, cfg_);
    error_ = ok ? L"" : L"無法儲存設定";
    if (!ok) Log(L"save failed %lu", GetLastError());
    return ok;
}

bool App::Init(HINSTANCE inst, const std::wstring& file) {
    file_ = file;
    if (!Load(file_, cfg_)) { MessageBoxW(nullptr, L"無法讀取設定檔，為避免覆蓋內容，程式不會啟動。", L"FreeSync 白名單", MB_ICONERROR); return false; }
    WNDCLASSW wc{}; wc.hInstance = inst; wc.lpszClassName = L"FreeSyncWhitelistHost";
    wc.lpfnWndProc = [](HWND h, UINT m, WPARAM w, LPARAM l) { return g_app.Handle(h, m, w, l); };
    RegisterClassW(&wc);
    taskbarMsg_ = RegisterWindowMessageW(L"TaskbarCreated"); showMsg_ = RegisterWindowMessageW(L"FreeSyncWhitelistShow");
    // Hidden top-level, not message-only: broadcasts are required.
    wnd = CreateWindowExW(WS_EX_TOOLWINDOW, wc.lpszClassName, L"", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, inst, nullptr);
    if (!wnd) return false;
    LoadIconMetric(inst, MAKEINTRESOURCEW(IDI_ON), LIM_SMALL, &on_); LoadIconMetric(inst, MAKEINTRESOURCEW(IDI_OFF), LIM_SMALL, &off_);
    Tray(NIM_ADD);
    auto flags = WINEVENT_OUTOFCONTEXT;
    fg_ = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, OnEvent, 0, 0, flags);
    restore_ = SetWinEventHook(EVENT_SYSTEM_MINIMIZEEND, EVENT_SYSTEM_MINIMIZEEND, nullptr, OnEvent, 0, 0, flags);
    if (!fg_) { MessageBoxW(nullptr, L"無法監聽視窗切換。", L"FreeSync 白名單", MB_ICONERROR); Tray(NIM_DELETE); return false; }
    Reopen();
    return true;
}

// Bounded: after the last attempt, only a display change or resume tries again.
void App::Retry() { if (tries_ < 6) SetTimer(wnd, TIMER_REOPEN, 2000u << tries_++, nullptr); }

void App::Reopen() {
    KillTimer(wnd, TIMER_REOPEN);
    ready_ = fs_.Open(wnd, WM_DRIVER);
    Log(L"open=%d displays=%zu", ready_, fs_.displays.size());
    for (auto& d : fs_.displays) Log(L"  %ls on=%d mapped=%d origin=%ld,%ld", d.name.c_str(), d.on, d.mapped, d.origin.x, d.origin.y);
    if (!ready_ || fs_.displays.empty()) Retry(); else tries_ = 0;
    if (cfg_.automatic) Evaluate(false); else if (!cfg_.restore.empty()) RestoreAll();
    Changed();
}

void App::FollowMoves(HWND h) {
    DWORD pid = 0;
    if (h && fs_.displays.size() > 1) GetWindowThreadProcessId(h, &pid);
    if (pid == movePid) return;
    if (move) UnhookWinEvent(move);
    move = nullptr; movePid = pid;
    if (pid) move = SetWinEventHook(EVENT_OBJECT_LOCATIONCHANGE, EVENT_OBJECT_LOCATIONCHANGE, nullptr, OnEvent, pid, 0, WINEVENT_OUTOFCONTEXT);
}

void App::Evaluate(bool allowOff) {
    if (closed_) return;
    // Events can be late; always act on the window that is in front now.
    HWND h = GetForegroundWindow();
    auto exe = h ? WindowExe(h) : std::wstring();
    bool listed = FindApp(cfg_, exe) >= 0;
    wchar_t win[MAX_PATH]; GetWindowsDirectoryW(win, MAX_PATH);
    if (!exe.empty() && !SameText(exe, ExePath()) && !SameText(exe.substr(0, wcslen(win)), win)) lastApp_ = exe;
    lastMon = h ? MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST) : nullptr;
    if (!cfg_.automatic || !ready_) { FollowMoves(nullptr); return; }
    FollowMoves(listed ? h : nullptr);
    MONITORINFO mi{sizeof mi};
    bool haveMon = lastMon && GetMonitorInfoW(lastMon, &mi);

    bool fresh = false; // record the state to restore before the first change
    for (auto& d : fs_.displays) fresh |= cfg_.restore.emplace(d.id, d.on).second;
    if (fresh && !Store()) UiRefresh();

    bool pending = false, changed = false, failed = false;
    for (auto& d : fs_.displays) {
        bool here = haveMon && d.origin.x == mi.rcMonitor.left && d.origin.y == mi.rcMonitor.top;
        bool want = WantOn(listed, d.mapped, here);
        if (want == d.on) continue;
        if (!want && !allowOff) { pending = true; continue; }
        bool ok = fs_.Set(d, want);
        Log(L"%ls -> %d ok=%d for %ls", d.name.c_str(), want, ok, FileName(exe).c_str());
        (ok ? changed : failed) = true;
    }
    if (!pending) { KillTimer(wnd, TIMER_OFF); offPending_ = false; }
    else if (!offPending_) { SetTimer(wnd, TIMER_OFF, OFF_DELAY, nullptr); offPending_ = true; }
    if (failed) Retry();
    if (changed || failed) Changed();
}

void App::RestoreAll() {
    KillTimer(wnd, TIMER_OFF); offPending_ = false; FollowMoves(nullptr);
    for (auto& d : fs_.displays)
        if (auto it = cfg_.restore.find(d.id); it != cfg_.restore.end()) {
            bool ok = fs_.Set(d, it->second);
            Log(L"restore %ls -> %d ok=%d", d.name.c_str(), it->second, ok);
            if (ok) cfg_.restore.erase(it); // a disconnected or failed display keeps its entry for next time
        }
    Store();
}

// Used by the uninstaller: undo whatever a killed instance left behind.
bool App::RestoreOnly(const std::wstring& file) {
    file_ = file; closed_ = true;
    if (!Load(file_, cfg_)) return false;
    if (cfg_.restore.empty()) return true;
    if (!fs_.Open(nullptr, WM_NULL)) return false;
    bool ok = true;
    for (auto& d : fs_.displays)
        if (auto it = cfg_.restore.find(d.id); it != cfg_.restore.end()) ok &= fs_.Set(d, it->second);
    if (ok) RestoreAll(); // already in place, so this only clears the entries
    fs_.Close();
    return ok;
}

void App::Shutdown() {
    if (closed_) return;
    closed_ = true;
    UiClose();
    RestoreAll();
    if (fg_) UnhookWinEvent(fg_);
    if (restore_) UnhookWinEvent(restore_);
    fs_.Close();
    Tray(NIM_DELETE);
    Log(L"closed");
}

UiState App::State() {
    UiState s; s.apps = cfg_.apps; s.automatic = cfg_.automatic; s.autostart = AutostartOn(); s.error = error_;
    for (auto& d : fs_.displays) s.displays.push_back({d.name, d.on});
    if (s.error.empty() && !ready_) s.error = L"無法連接 AMD 驅動程式";
    else if (s.error.empty() && fs_.displays.empty()) s.error = L"找不到支援 FreeSync 的螢幕";
    return s;
}
void App::SetAutomatic(bool v) {
    if (cfg_.automatic == v) return;
    cfg_.automatic = v;
    if (v) { Store(); Evaluate(false); } else RestoreAll();
    Changed();
}
void App::SetAutostart(bool v) {
    LSTATUS r;
    if (v) {
        auto c = AutostartCmd();
        r = RegSetKeyValueW(HKEY_CURRENT_USER, RunKey, RunName, REG_SZ, c.c_str(), (DWORD)(c.size() + 1) * 2);
        RegDeleteKeyValueW(HKEY_CURRENT_USER, ApprovedKey, RunName);
    } else r = RegDeleteKeyValueW(HKEY_CURRENT_USER, RunKey, RunName);
    error_ = r ? L"無法變更開機啟動" : L"";
}
void App::AddApp(const std::wstring& p) {
    if (FindApp(cfg_, p) >= 0) return;
    cfg_.apps.push_back(p); Store(); Evaluate(false); UiRefresh();
}
void App::RemoveApp(size_t i) {
    if (i >= cfg_.apps.size()) return;
    cfg_.apps.erase(cfg_.apps.begin() + i); Store(); Evaluate(false); UiRefresh();
}

void App::Tray(DWORD op) {
    if (!wnd) return;
    bool any = std::any_of(fs_.displays.begin(), fs_.displays.end(), [](auto& d) { return d.on; });
    NOTIFYICONDATAW n{sizeof n}; n.hWnd = wnd; n.uID = 1; n.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP;
    n.uCallbackMessage = WM_TRAY; n.hIcon = any ? on_ : off_; n.uVersion = NOTIFYICON_VERSION_4;
    wcscpy_s(n.szTip, !ready_ ? L"無法連接 AMD 驅動程式" : any ? L"FreeSync 開" : L"FreeSync 關");
    Shell_NotifyIconW(op, &n);
    if (op == NIM_ADD) Shell_NotifyIconW(NIM_SETVERSION, &n);
}
void App::Menu() {
    auto target = lastApp_; // opening the menu changes the foreground window
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, CMD_OPEN, L"開啟");
    if (!target.empty() && FindApp(cfg_, target) < 0) {
        auto t = L"加入「" + AppTitle(target) + L"」"; std::wstring e; for (wchar_t c : t) { e += c; if (c == L'&') e += c; }
        AppendMenuW(m, MF_STRING, CMD_ADD, e.c_str());
    }
    AppendMenuW(m, MF_STRING | (cfg_.automatic ? MF_CHECKED : 0), CMD_AUTO, L"自動切換");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, CMD_EXIT, L"結束");
    SetMenuDefaultItem(m, CMD_OPEN, FALSE);
    POINT p; GetCursorPos(&p); SetForegroundWindow(wnd);
    int c = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, p.x, p.y, 0, wnd, nullptr);
    DestroyMenu(m);
    if (c == CMD_OPEN) UiShow(this);
    else if (c == CMD_ADD) AddApp(target);
    else if (c == CMD_AUTO) SetAutomatic(!cfg_.automatic);
    else if (c == CMD_EXIT) DestroyWindow(wnd);
}

LRESULT App::Handle(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m && m == taskbarMsg_) { Tray(NIM_ADD); return 0; }
    if (m && m == showMsg_) { UiShow(this); return 0; }
    switch (m) {
    case WM_TRAY:
        if (LOWORD(l) == NIN_SELECT || LOWORD(l) == NIN_KEYSELECT) UiShow(this);
        else if (LOWORD(l) == WM_CONTEXTMENU) Menu();
        return 0;
    case WM_DRIVER:
        // External changes are shown, not fought; the next foreground change applies the rule again.
        if (w == 1) SetTimer(wnd, TIMER_REOPEN, 1000, nullptr); else { fs_.Refresh(); Changed(); }
        return 0;
    case WM_DISPLAYCHANGE: tries_ = 0; SetTimer(wnd, TIMER_REOPEN, 1000, nullptr); return 0;
    case WM_POWERBROADCAST: if (w == PBT_APMRESUMEAUTOMATIC) { tries_ = 0; SetTimer(wnd, TIMER_REOPEN, 2000, nullptr); } return TRUE;
    case WM_TIMER:
        if (w == TIMER_OFF) { KillTimer(wnd, TIMER_OFF); offPending_ = false; Evaluate(true); } else if (w == TIMER_REOPEN) Reopen();
        return 0;
    case WM_ENDSESSION: if (w) Shutdown(); return 0;
    case WM_DESTROY: Shutdown(); PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int) {
    int n = 0; auto** a = CommandLineToArgvW(GetCommandLineW(), &n);
    std::wstring dir; bool tray = false, log = false, restore = false;
    for (int i = 1; i < n; ++i) {
        std::wstring s = a[i];
        if (s == L"--tray") tray = true; else if (s == L"--restore") restore = true; else if (s == L"--log") log = true; else if (s == L"--data" && i + 1 < n) dir = a[++i];
    }
    LocalFree(a);
    CreateMutexW(nullptr, FALSE, L"Local\\FreeSyncWhitelist");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        if (HWND o = FindWindowW(L"FreeSyncWhitelistHost", nullptr)) {
            AllowSetForegroundWindow(ASFW_ANY); PostMessageW(o, RegisterWindowMessageW(L"FreeSyncWhitelistShow"), 0, 0);
        }
        return 0;
    }
    if (dir.empty()) {
        PWSTR p = nullptr;
        if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &p))) return 1;
        dir = std::wstring(p) + L"\\FreeSyncWhitelist"; CoTaskMemFree(p);
    }
    CreateDirectoryW(dir.c_str(), nullptr);
    if (log) _wfopen_s(&g_log, (dir + L"\\log.txt").c_str(), L"w, ccs=UTF-8");
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 1;
    int rc = 1;
    if (restore) rc = g_app.RestoreOnly(dir + L"\\config.ini") ? 0 : 1;
    else if (g_app.Init(inst, dir + L"\\config.ini")) {
        if (AutostartOn()) g_app.SetAutostart(true); // keep the path right if the program was moved
        if (!tray) UiShow(&g_app);
        MSG m;
        while (GetMessageW(&m, nullptr, 0, 0) > 0) if (!UiTranslate(m)) { TranslateMessage(&m); DispatchMessageW(&m); }
        rc = 0;
    }
    g_app.Shutdown();
    CoUninitialize();
    return rc;
}
