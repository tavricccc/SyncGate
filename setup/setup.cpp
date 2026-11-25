// Per-user installer and uninstaller in one file (the app is embedded as a resource).
//   FreeSyncWhitelistSetup.exe [/S] [/autostart]
//   Uninstall.exe --uninstall [/S] [/purge]
#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>
#include <shlobj.h>
#include <wrl/client.h>
#include <string>
#include "../res/resource.h"
using Microsoft::WRL::ComPtr;

constexpr wchar_t Title[] = L"FreeSync 白名單";
constexpr wchar_t Arp[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\FreeSyncWhitelist";
constexpr wchar_t RunKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t ApprovedKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run";
constexpr wchar_t RunName[] = L"FreeSyncWhitelist";
static bool g_silent;

static std::wstring Folder(REFKNOWNFOLDERID id) {
    PWSTR p = nullptr; std::wstring r;
    if (SUCCEEDED(SHGetKnownFolderPath(id, KF_FLAG_CREATE, nullptr, &p))) r = p;
    CoTaskMemFree(p);
    return r;
}
static std::wstring g_dir, g_app, g_un, g_link, g_data;
static bool InitPaths() {
    auto local = Folder(FOLDERID_LocalAppData), menu = Folder(FOLDERID_Programs);
    if (local.empty() || menu.empty()) return false;
    g_dir = local + L"\\Programs\\FreeSyncWhitelist"; g_app = g_dir + L"\\FreeSyncWhitelist.exe"; g_un = g_dir + L"\\Uninstall.exe";
    g_link = menu + L"\\FreeSync 白名單.lnk"; g_data = local + L"\\FreeSyncWhitelist";
    return true;
}
static int Fail(const wchar_t* what, DWORD err) {
    if (!g_silent) {
        wchar_t b[256]; swprintf_s(b, L"%s（錯誤 %lu）", what, err);
        TaskDialog(nullptr, nullptr, Title, b, nullptr, TDCBF_CLOSE_BUTTON, TD_ERROR_ICON, nullptr);
    }
    return 1;
}
// Cancel -> 0. The button text doubles as the action label.
static bool Ask(const wchar_t* heading, const wchar_t* action, const wchar_t* check, bool& checked) {
    TASKDIALOG_BUTTON b{100, action};
    TASKDIALOGCONFIG c{sizeof c};
    c.hInstance = GetModuleHandleW(nullptr); c.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION | (checked ? TDF_VERIFICATION_FLAG_CHECKED : 0);
    c.dwCommonButtons = TDCBF_CANCEL_BUTTON; c.pszWindowTitle = Title; c.pszMainIcon = MAKEINTRESOURCEW(IDI_ON);
    c.pszMainInstruction = heading; c.pButtons = &b; c.cButtons = 1; c.nDefaultButton = 100; c.pszVerificationText = check;
    int r = 0; BOOL v = FALSE;
    if (FAILED(TaskDialogIndirect(&c, &r, nullptr, &v))) return false;
    checked = v != 0;
    return r == 100;
}
// Asks a running copy to exit so it restores FreeSync itself; never kills it.
static bool CloseRunning() {
    HWND h = FindWindowW(L"FreeSyncWhitelistHost", nullptr);
    if (!h) return true;
    DWORD pid = 0; GetWindowThreadProcessId(h, &pid);
    HANDLE p = OpenProcess(SYNCHRONIZE, FALSE, pid);
    if (!p) return false;
    PostMessageW(h, WM_CLOSE, 0, 0);
    bool ok = WaitForSingleObject(p, 10000) == WAIT_OBJECT_0;
    CloseHandle(p);
    return ok;
}
static DWORD Start(std::wstring cmd, bool wait, DWORD flags = 0) {
    STARTUPINFOW si{sizeof si}; PROCESS_INFORMATION pi{};
    wchar_t sys[MAX_PATH]; GetSystemDirectoryW(sys, MAX_PATH); // never hold the install folder as a working directory
    if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, flags, nullptr, sys, &si, &pi)) return GetLastError();
    DWORD code = 0;
    if (wait) code = WaitForSingleObject(pi.hProcess, 15000) == WAIT_OBJECT_0 && GetExitCodeProcess(pi.hProcess, &code) ? code : ERROR_TIMEOUT;
    CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
    return code;
}
static bool SetStr(const wchar_t* key, const wchar_t* name, const std::wstring& v) {
    return !RegSetKeyValueW(HKEY_CURRENT_USER, key, name, REG_SZ, v.c_str(), (DWORD)(v.size() + 1) * 2);
}
static void SetNum(const wchar_t* name, DWORD v) { RegSetKeyValueW(HKEY_CURRENT_USER, Arp, name, REG_DWORD, &v, sizeof v); }

static int Install(bool autostart) {
    bool upgrade = GetFileAttributesW(g_app.c_str()) != INVALID_FILE_ATTRIBUTES;
    if (!g_silent) {
        if (upgrade) autostart = !RegGetValueW(HKEY_CURRENT_USER, RunKey, RunName, RRF_RT_REG_SZ, nullptr, nullptr, nullptr);
        else autostart = true;
        if (!Ask(upgrade ? L"更新 FreeSync 白名單" : L"安裝 FreeSync 白名單", upgrade ? L"更新" : L"安裝", L"開機時啟動", autostart)) return 2;
    }
    if (!CloseRunning()) return Fail(L"無法關閉執行中的程式", ERROR_BUSY);
    int e = SHCreateDirectoryExW(nullptr, g_dir.c_str(), nullptr);
    if (e && e != ERROR_ALREADY_EXISTS && e != ERROR_FILE_EXISTS) return Fail(L"無法建立安裝資料夾", e);

    HRSRC r = FindResourceW(nullptr, L"APP", RT_RCDATA);
    HGLOBAL g = r ? LoadResource(nullptr, r) : nullptr;
    void* data = g ? LockResource(g) : nullptr; DWORD size = r ? SizeofResource(nullptr, r) : 0, n = 0;
    if (!data || !size) return Fail(L"安裝檔不完整", GetLastError());
    auto tmp = g_app + L".new";
    HANDLE f = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return Fail(L"無法寫入檔案", GetLastError());
    BOOL ok = WriteFile(f, data, size, &n, nullptr) && n == size; DWORD err = GetLastError();
    CloseHandle(f);
    if (!ok || !MoveFileExW(tmp.c_str(), g_app.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        if (ok) err = GetLastError();
        DeleteFileW(tmp.c_str());
        return Fail(L"無法寫入程式", err);
    }
    wchar_t self[2048]; GetModuleFileNameW(nullptr, self, 2048);
    if (_wcsicmp(self, g_un.c_str()) && !CopyFileW(self, g_un.c_str(), FALSE)) return Fail(L"無法寫入解除安裝程式", GetLastError());

    ComPtr<IShellLinkW> link; ComPtr<IPersistFile> pf;
    HRESULT hr = CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link));
    if (SUCCEEDED(hr)) hr = link->SetPath(g_app.c_str());
    if (SUCCEEDED(hr)) hr = link->SetWorkingDirectory(g_dir.c_str());
    if (SUCCEEDED(hr)) hr = link.As(&pf);
    if (SUCCEEDED(hr)) hr = pf->Save(g_link.c_str(), TRUE);
    if (FAILED(hr)) return Fail(L"無法建立開始功能表捷徑", (DWORD)hr);

    if (!SetStr(Arp, L"DisplayName", Title) || !SetStr(Arp, L"UninstallString", L"\"" + g_un + L"\" --uninstall") ||
        !SetStr(Arp, L"QuietUninstallString", L"\"" + g_un + L"\" --uninstall /S")) return Fail(L"無法登錄解除安裝資訊", GetLastError());
    SetStr(Arp, L"DisplayVersion", L"" APP_VERSION); SetStr(Arp, L"DisplayIcon", g_app); SetStr(Arp, L"InstallLocation", g_dir);
    SetNum(L"NoModify", 1); SetNum(L"NoRepair", 1); SetNum(L"EstimatedSize", size * 3 / 1024);

    if (autostart) {
        if (!SetStr(RunKey, RunName, L"\"" + g_app + L"\" --tray")) return Fail(L"無法設定開機啟動", GetLastError());
        RegDeleteKeyValueW(HKEY_CURRENT_USER, ApprovedKey, RunName);
    } else if (!g_silent) RegDeleteKeyValueW(HKEY_CURRENT_USER, RunKey, RunName);
    if (!g_silent && Start(L"\"" + g_app + L"\"", false)) return Fail(L"已安裝，但無法啟動", GetLastError());
    return 0;
}

static int Uninstall(bool purge) {
    if (!g_silent && !Ask(L"解除安裝 FreeSync 白名單", L"解除安裝", L"同時刪除白名單設定", purge)) return 2;
    if (!CloseRunning()) return Fail(L"無法關閉執行中的程式", ERROR_BUSY);
    // Covers an earlier forced kill that left FreeSync changed.
    if (GetFileAttributesW(g_app.c_str()) != INVALID_FILE_ATTRIBUTES)
        if (DWORD e = Start(L"\"" + g_app + L"\" --restore", true)) return Fail(L"無法還原 FreeSync，已停止解除安裝", e);
    if (!DeleteFileW(g_app.c_str()) && GetLastError() != ERROR_FILE_NOT_FOUND && GetLastError() != ERROR_PATH_NOT_FOUND) return Fail(L"無法刪除程式", GetLastError());
    DeleteFileW(g_link.c_str());
    RegDeleteKeyValueW(HKEY_CURRENT_USER, RunKey, RunName); RegDeleteKeyValueW(HKEY_CURRENT_USER, ApprovedKey, RunName);
    if (purge) { DeleteFileW((g_data + L"\\config.ini").c_str()); DeleteFileW((g_data + L"\\log.txt").c_str()); RemoveDirectoryW(g_data.c_str()); }
    RegDeleteTreeW(HKEY_CURRENT_USER, Arp);
    // This file is running, so a helper removes it and the (then empty) folder afterwards.
    wchar_t sys[MAX_PATH]; GetSystemDirectoryW(sys, MAX_PATH);
    std::wstring s = sys;
    Start(L"\"" + s + L"\\cmd.exe\" /d /c \"\"" + s + L"\\ping.exe\" -n 3 127.0.0.1 >nul & del \"" + g_un + L"\" & rmdir \"" + g_dir + L"\"\"", false, CREATE_NO_WINDOW);
    if (!g_silent) TaskDialog(nullptr, nullptr, Title, L"已解除安裝", nullptr, TDCBF_OK_BUTTON, nullptr, nullptr);
    return 0;
}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    int n = 0; auto** a = CommandLineToArgvW(GetCommandLineW(), &n);
    bool un = false, autostart = false, purge = false;
    for (int i = 1; i < n; ++i) {
        std::wstring s = a[i];
        if (s == L"/S") g_silent = true; else if (s == L"--uninstall") un = true;
        else if (s == L"/autostart") autostart = true; else if (s == L"/purge") purge = true;
    }
    LocalFree(a);
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)) || !InitPaths()) return Fail(L"無法初始化", GetLastError());
    int rc = un ? Uninstall(purge) : Install(autostart);
    CoUninitialize();
    return rc;
}
