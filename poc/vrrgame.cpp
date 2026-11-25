// Fake game: borderless fullscreen flip-model swapchain presenting at a fixed rate with
// tearing allowed. Prints the vblank interval each second. vrrgame [fps] [seconds] [excl]
#include <windows.h>
#include <d3d11_1.h>
#include <dxgi1_6.h>
#include <wrl/client.h>
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
using Microsoft::WRL::ComPtr;
static double NowMs() {
    LARGE_INTEGER f, t; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&t);
    return t.QuadPart * 1000.0 / f.QuadPart;
}
static void Check(HRESULT hr, const char* what) {
    if (FAILED(hr)) { printf("%s failed 0x%08lx\n", what, (unsigned long)hr); exit(1); }
}
static LRESULT CALLBACK Proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_DESTROY || (m == WM_KEYDOWN && w == VK_ESCAPE)) { PostQuitMessage(0); return 0; }
    if (m == WM_DISPLAYCHANGE) printf("  [game] WM_DISPLAYCHANGE\n");
    return DefWindowProcW(h, m, w, l);
}
int wmain(int argc, wchar_t** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    double fps = argc > 1 ? _wtof(argv[1]) : 90, secs = argc > 2 ? _wtof(argv[2]) : 20;
    bool excl = argc > 3 && std::wstring(argv[3]) == L"excl";
    ComPtr<IDXGIFactory6> f; Check(CreateDXGIFactory1(IID_PPV_ARGS(&f)), "factory");
    BOOL tearing = FALSE; f->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING, &tearing, sizeof tearing);
    ComPtr<IDXGIAdapter1> a; ComPtr<IDXGIOutput> out;
    for (UINT i = 0; f->EnumAdapters1(i, &a) == S_OK; ++i, a.Reset()) {
        DXGI_ADAPTER_DESC1 d; a->GetDesc1(&d);
        if (d.VendorId == 0x1002 && a->EnumOutputs(0, &out) == S_OK) break;
    }
    if (!out) { printf("no AMD output\n"); return 1; }
    DXGI_OUTPUT_DESC od; out->GetDesc(&od);
    RECT r = od.DesktopCoordinates; UINT w = r.right - r.left, h = r.bottom - r.top;
    WNDCLASSW wc{}; wc.lpfnWndProc = Proc; wc.hInstance = GetModuleHandleW(nullptr); wc.lpszClassName = L"vrrgame";
    RegisterClassW(&wc);
    HWND wnd = CreateWindowExW(WS_EX_TOPMOST, L"vrrgame", L"vrrgame", WS_POPUP | WS_VISIBLE, r.left, r.top, w, h, nullptr, nullptr, wc.hInstance, nullptr);
    SetForegroundWindow(wnd);
    ComPtr<ID3D11Device> dev; ComPtr<ID3D11DeviceContext> ctx;
    Check(D3D11CreateDevice(a.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &dev, nullptr, &ctx), "device");
    ComPtr<ID3D11DeviceContext1> ctx1; Check(ctx.As(&ctx1), "ctx1");
    DXGI_SWAP_CHAIN_DESC1 sd{}; sd.Width = w; sd.Height = h; sd.Format = DXGI_FORMAT_R8G8B8A8_UNORM; sd.SampleDesc.Count = 1;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT; sd.BufferCount = 3; sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    sd.Flags = tearing && !excl ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0;
    ComPtr<IDXGISwapChain1> sc; Check(f->CreateSwapChainForHwnd(dev.Get(), wnd, &sd, nullptr, nullptr, &sc), "swapchain");
    f->MakeWindowAssociation(wnd, DXGI_MWA_NO_ALT_ENTER);
    if (excl) {
        Check(sc->SetFullscreenState(TRUE, out.Get()), "SetFullscreenState");
        Check(sc->ResizeBuffers(0, 0, 0, DXGI_FORMAT_UNKNOWN, sd.Flags), "ResizeBuffers");
    }
    printf("[game] %ux%u fps=%.0f tearing=%d exclusive=%d\n", w, h, fps, tearing, excl);
    HANDLE onSignal = CreateEventW(nullptr, TRUE, FALSE, L"Local\\fspoc_on");
    std::mutex m; std::vector<double> gaps; std::atomic<bool> run{true};
    std::thread vb([&] { double last = 0; while (run) { if (FAILED(out->WaitForVBlank())) { Sleep(5); continue; }
        double t = NowMs(); std::lock_guard l(m); if (last) gaps.push_back(t - last); last = t; } });
    double start = NowMs(), next = start, sec = start; int frames = 0; unsigned x = 0; bool quit = false;
    while (!quit && NowMs() - start < secs * 1000) {
        MSG msg; while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) { if (msg.message == WM_QUIT) quit = true; DispatchMessageW(&msg); }
        while (NowMs() < next) YieldProcessor();
        next += 1000 / fps;
        ComPtr<ID3D11Texture2D> tex; Check(sc->GetBuffer(0, IID_PPV_ARGS(&tex)), "buffer");
        ComPtr<ID3D11RenderTargetView> rtv; Check(dev->CreateRenderTargetView(tex.Get(), nullptr, &rtv), "rtv");
        float bg[4]{.15f, .15f, .15f, 1}, fg[4]{.7f, .15f, .15f, 1};
        if (WaitForSingleObject(onSignal, 0) == WAIT_OBJECT_0) { fg[0] = .15f; fg[1] = .7f; }
        ctx->ClearRenderTargetView(rtv.Get(), bg);
        x = (x + 12) % (w - 60); D3D11_RECT bar{(LONG)x, 0, (LONG)x + 60, (LONG)h};
        ctx1->ClearView(rtv.Get(), fg, &bar, 1);
        HRESULT hr = sc->Present(0, sd.Flags ? DXGI_PRESENT_ALLOW_TEARING : 0);
        if (hr != S_OK) printf("  [game] Present 0x%08lx\n", (unsigned long)hr);
        if (FAILED(hr)) break;
        ++frames;
        double n = NowMs();
        if (n - sec >= 1000) {
            std::lock_guard l(m); auto g = gaps; gaps.clear(); std::sort(g.begin(), g.end());
            if (!g.empty()) printf("  [game] t=%4.1f fps=%d vblank n=%zu p5=%.2f med=%.2f p95=%.2f max=%.2f foreground=%d\n", (n - start) / 1000,
                frames, g.size(), g[g.size() / 20], g[g.size() / 2], g[g.size() * 95 / 100], g.back(), GetForegroundWindow() == wnd);
            frames = 0; sec = n;
        }
    }
    run = false; vb.join();
    if (excl) sc->SetFullscreenState(FALSE, nullptr);
    return 0;
}
