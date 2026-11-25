// FreeSync whitelist PoC.
//   fspoc status                  read-only
//   fspoc toggle [cycles] [ms]    toggle every supported display, measure, restore
//   fspoc set on|off              set every supported display and leave it (recovery)
//   fspoc watch a.exe [b.exe...]  FreeSync on only while a listed exe is foreground
//                                 (/t:N stops after N seconds)
// The original state is restored on normal exit, Ctrl+C and console close
// (not when the process is killed).
#include "SDK/ADLXHelper/Windows/Cpp/ADLXHelper.h"
#include "SDK/Include/IDisplaySettings.h"
#include "SDK/Include/IDisplays.h"
#include <windows.h>
#include <dxgi.h>
#include <wrl/client.h>
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>
using namespace adlx;
using Microsoft::WRL::ComPtr;

static double NowMs() {
    static const double f = [] { LARGE_INTEGER x; QueryPerformanceFrequency(&x); return x.QuadPart / 1000.0; }();
    LARGE_INTEGER t; QueryPerformanceCounter(&t); return t.QuadPart / f;
}

static HANDLE g_stop;
static HANDLE g_restored;
static HANDLE g_onSignal; // set while FreeSync reads back ON; vrrgame colours its bar from it
static BOOL WINAPI OnCtrl(DWORD) {
    SetEvent(g_stop);
    WaitForSingleObject(g_restored, 4000); // keep a closing console alive until restored
    return TRUE;
}

struct Display {
    std::string name;
    adlx_size id = 0;
    IADLXDisplayFreeSyncPtr fs;
    bool supported = false, original = false, current = false;
};

// Reports driver notifications, to learn when (and whether) changes are signalled.
class Listener : public IADLXDisplaySettingsChangedListener {
public:
    std::atomic<double> last{0};
    adlx_bool ADLX_STD_CALL OnDisplaySettingsChanged(IADLXDisplaySettingsChangedEvent* e) override {
        if (e->IsFreeSyncChanged()) {
            last = NowMs();
            printf("    [event] FreeSync changed, origin=%d\n", (int)e->GetOrigin());
        }
        return true;
    }
};

// Records vblank intervals per AMD output. A long gap means scanout was interrupted or
// the mode was re-set. Panel-side blanking cannot be seen from here.
class VblankMonitor {
    struct Output { std::wstring name; ComPtr<IDXGIOutput> out; std::vector<double> stamps; int errors = 0; };
    std::vector<Output> outs_;
    std::vector<std::thread> threads_;
    std::mutex m_;
    std::atomic<bool> run_{true};
public:
    bool Start() {
        ComPtr<IDXGIFactory1> f;
        if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&f)))) return false;
        ComPtr<IDXGIAdapter1> a;
        for (UINT i = 0; f->EnumAdapters1(i, &a) == S_OK; ++i, a.Reset()) {
            DXGI_ADAPTER_DESC1 d; a->GetDesc1(&d);
            if (d.VendorId != 0x1002) continue;
            ComPtr<IDXGIOutput> o;
            for (UINT j = 0; a->EnumOutputs(j, &o) == S_OK; ++j, o.Reset()) {
                DXGI_OUTPUT_DESC od; o->GetDesc(&od);
                outs_.push_back({od.DeviceName, o, {}});
            }
        }
        for (auto& o : outs_) threads_.emplace_back([this, p = &o] {
            SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
            while (run_) {
                HRESULT hr = p->out->WaitForVBlank();
                { std::lock_guard l(m_); if (SUCCEEDED(hr)) p->stamps.push_back(NowMs()); else p->errors++; }
                if (FAILED(hr)) Sleep(5);
            }
        });
        return !outs_.empty();
    }
    void Report(double from, double to) {
        std::lock_guard l(m_);
        for (auto& o : outs_) {
            std::vector<double> d;
            for (size_t i = 1; i < o.stamps.size(); ++i)
                if (o.stamps[i] >= from && o.stamps[i - 1] <= to) d.push_back(o.stamps[i] - o.stamps[i - 1]);
            if (d.empty()) { printf("    vblank %ls: NO SAMPLES errors=%d\n", o.name.c_str(), o.errors); continue; }
            std::sort(d.begin(), d.end());
            double med = d[d.size() / 2];
            auto longGaps = std::count_if(d.begin(), d.end(), [&](double x) { return x > 1.8 * med; });
            printf("    vblank %ls: n=%zu median=%.3fms max=%.3fms gaps>1.8x=%lld errors=%d\n",
                   o.name.c_str(), d.size(), med, d.back(), (long long)longGaps, o.errors);
        }
    }
    ~VblankMonitor() { run_ = false; for (auto& t : threads_) t.join(); }
};

static bool Set(Display& d, bool on) {
    double t = NowMs();
    ADLX_RESULT r = d.fs->SetEnabled(on);
    double t1 = NowMs();
    adlx_bool now = !on;
    ADLX_RESULT r2 = d.fs->IsEnabled(&now);
    bool ok = ADLX_SUCCEEDED(r) && ADLX_SUCCEEDED(r2) && (now != 0) == on;
    if (ADLX_SUCCEEDED(r2)) { d.current = now != 0; d.current ? SetEvent(g_onSignal) : ResetEvent(g_onSignal); }
    printf("  %s -> %s: %s set=%d (%.2fms) readback=%d/%d (%.2fms)\n", d.name.c_str(), on ? "ON" : "OFF",
           ok ? "OK" : "FAILED", (int)r, t1 - t, (int)r2, (int)now, NowMs() - t1);
    return ok;
}

static bool Restore(std::vector<Display>& ds) {
    bool ok = true;
    for (auto& d : ds) if (d.supported) {
        adlx_bool now = 0;
        if (ADLX_FAILED(d.fs->IsEnabled(&now)) || (now != 0) != d.original) ok &= Set(d, d.original);
    }
    printf("restore: %s\n", ok ? "OK" : "FAILED");
    return ok;
}

static std::vector<Display>* g_ds;
static std::set<std::wstring> g_list;
static std::wstring Lower(std::wstring s) { CharLowerBuffW(s.data(), (DWORD)s.size()); return s; }

static void OnForeground(HWND h) {
    if (!h) return;
    DWORD pid = 0; GetWindowThreadProcessId(h, &pid);
    std::wstring exe;
    if (HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) {
        wchar_t b[1024]; DWORD n = 1024;
        if (QueryFullProcessImageNameW(p, 0, b, &n)) exe = Lower(std::wstring(b, n));
        CloseHandle(p);
    }
    auto base = exe.substr(exe.find_last_of(L'\\') + 1);
    bool want = g_list.contains(base);
    printf("foreground: %ls want=%d\n", base.empty() ? L"<unreadable>" : base.c_str(), want);
    for (auto& d : *g_ds) if (d.supported && d.current != want) Set(d, want);
}
static void CALLBACK WinEvent(HWINEVENTHOOK, DWORD, HWND h, LONG, LONG, DWORD, DWORD) {
    // Events can arrive late; act on the current foreground window.
    HWND now = GetForegroundWindow();
    OnForeground(now ? now : h);
}

static int Run(int argc, wchar_t** argv, ADLXHelper& adlx) {
    std::wstring mode = argc > 1 ? argv[1] : L"status";
    ADLX_RESULT r = adlx.Initialize();
    printf("ADLX init=%d runtime=%s\n", (int)r, adlx.QueryVersion() ? adlx.QueryVersion() : "?");
    if (ADLX_FAILED(r)) return 1;

    IADLXDisplayServicesPtr svc;
    IADLXDisplayListPtr list;
    if (ADLX_FAILED(r = adlx.GetSystemServices()->GetDisplaysServices(&svc)) || ADLX_FAILED(r = svc->GetDisplays(&list))) {
        printf("display enumeration failed: %d\n", (int)r); return 1;
    }
    std::vector<Display> ds;
    for (adlx_uint i = list->Begin(); i != list->End(); ++i) {
        IADLXDisplayPtr disp;
        if (ADLX_FAILED(list->At(i, &disp))) continue;
        Display d;
        const char* n = nullptr; disp->Name(&n); if (n) d.name = n;
        disp->UniqueId(&d.id);
        adlx_double hz = 0; disp->RefreshRate(&hz);
        adlx_bool sup = 0, en = 0;
        ADLX_RESULT a = svc->GetFreeSync(disp, &d.fs), b = ADLX_FAIL, c = ADLX_FAIL;
        if (ADLX_SUCCEEDED(a)) b = d.fs->IsSupported(&sup);
        if (ADLX_SUCCEEDED(b) && sup) c = d.fs->IsEnabled(&en);
        d.supported = ADLX_SUCCEEDED(c);
        d.original = d.current = en != 0;
        if (d.supported && en) SetEvent(g_onSignal);
        printf("[%u] %s id=%zu %.2fHz get=%d supported=%d/%d enabled=%d/%d\n", i, d.name.c_str(), (size_t)d.id, hz,
               (int)a, (int)b, (int)sup, (int)c, (int)en);
        ds.push_back(d);
    }
    if (mode == L"status") return 0;
    if (std::none_of(ds.begin(), ds.end(), [](auto& d) { return d.supported; })) { printf("no supported display\n"); return 1; }

    if (mode == L"set" && argc == 3) {
        std::wstring v = argv[2];
        if (v != L"on" && v != L"off") { printf("usage: set on|off\n"); return 1; }
        bool done = true;
        for (auto& d : ds) if (d.supported) done &= Set(d, v == L"on");
        return done ? 0 : 2;
    }

    IADLXDisplayChangedHandlingPtr handling;
    Listener listener;
    bool listening = ADLX_SUCCEEDED(svc->GetDisplayChangedHandling(&handling)) &&
                     ADLX_SUCCEEDED(handling->AddDisplaySettingsEventListener(&listener));
    printf("settings listener: %s\n", listening ? "OK" : "FAILED");
    bool ok = true;

    if (mode == L"toggle") {
        int cycles = argc > 2 ? _wtoi(argv[2]) : 2;
        DWORD dwell = argc > 3 ? (DWORD)_wtoi(argv[3]) : 3000;
        VblankMonitor mon;
        if (!mon.Start()) printf("WARNING: no vblank source\n");
        double t = NowMs();
        WaitForSingleObject(g_stop, dwell);
        printf("baseline:\n"); mon.Report(t, NowMs());
        for (int i = 0; i < cycles * 2 && WaitForSingleObject(g_stop, 0) != WAIT_OBJECT_0; ++i) {
            for (auto& d : ds) if (d.supported) {
                t = NowMs(); listener.last = 0;
                ok &= Set(d, !d.current);
                WaitForSingleObject(g_stop, dwell);
                double ev = listener.last;
                if (ev > 0) printf("    event after %.1fms\n", ev - t);
                mon.Report(t, NowMs());
            }
        }
    } else if (mode == L"watch" && argc > 2) {
        g_ds = &ds;
        double limit = 0;
        for (int i = 2; i < argc; ++i) {
            if (!wcsncmp(argv[i], L"/t:", 3)) limit = _wtof(argv[i] + 3) * 1000;
            else g_list.insert(Lower(argv[i]));
        }
        const double begin = NowMs();
        HWINEVENTHOOK hook = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, WinEvent, 0, 0,
                                             WINEVENT_OUTOFCONTEXT);
        if (!hook) { printf("SetWinEventHook failed\n"); ok = false; }
        else {
            OnForeground(GetForegroundWindow());
            printf("watching, Ctrl+C to stop\n");
            for (;;) {
                DWORD wait = INFINITE;
                if (limit > 0) {
                    double left = limit - (NowMs() - begin);
                    if (left <= 0) break;
                    wait = (DWORD)left + 1;
                }
                if (MsgWaitForMultipleObjects(1, &g_stop, FALSE, wait, QS_ALLINPUT) == WAIT_OBJECT_0) break;
                MSG m; while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
            }
            UnhookWinEvent(hook);
        }
    } else { printf("usage: status | toggle [cycles] [ms] | watch a.exe ...\n"); ok = false; }

    ok &= Restore(ds);
    if (listening) handling->RemoveDisplaySettingsEventListener(&listener);
    return ok ? 0 : 2;
}

int wmain(int argc, wchar_t** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    g_stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    g_onSignal = CreateEventW(nullptr, TRUE, FALSE, L"Local\\fspoc_on");
    g_restored = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    SetConsoleCtrlHandler(OnCtrl, TRUE);
    ADLXHelper adlx;
    int rc = Run(argc, argv, adlx); // every ADLX interface is released before Terminate
    ADLX_RESULT t = adlx.Terminate();
    if (ADLX_FAILED(t)) printf("ADLX terminate=%d\n", (int)t);
    SetEvent(g_restored);
    return rc;
}
