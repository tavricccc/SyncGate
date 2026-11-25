#include "ui.h"
#include "core.h"
#include "../res/resource.h"
#include <windowsx.h>
#include <commdlg.h>
#include <d2d1.h>
#include <dwmapi.h>
#include <dwrite.h>
#include <shellapi.h>
#include <shlobj.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
using Microsoft::WRL::ComPtr;

std::wstring AppTitle(const std::wstring& path) {
    DWORD z = 0, n = GetFileVersionInfoSizeW(path.c_str(), &z);
    std::wstring r;
    if (n) {
        std::vector<BYTE> b(n);
        struct LC { WORD l, c; }* t = nullptr; UINT len = 0;
        if (GetFileVersionInfoW(path.c_str(), 0, n, b.data()) && VerQueryValueW(b.data(), L"\\VarFileInfo\\Translation", (void**)&t, &len) && len >= sizeof(LC)) {
            wchar_t q[80]; swprintf_s(q, L"\\StringFileInfo\\%04x%04x\\FileDescription", t->l, t->c);
            wchar_t* s = nullptr;
            if (VerQueryValueW(b.data(), q, (void**)&s, &len) && len > 1) r = s;
        }
    }
    while (!r.empty() && r.back() == L' ') r.pop_back();
    if (r.empty() || r == L"BootstrapPackagedGame") { // Unreal's placeholder says nothing
        r = FileName(path);
        if (auto p = r.find_last_of(L'.'); p != r.npos) r.resize(p);
    }
    return r;
}

static std::wstring PidExe(DWORD pid) {
    std::wstring r;
    if (HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) {
        wchar_t b[2048]; DWORD n = 2048;
        if (QueryFullProcessImageNameW(p, 0, b, &n)) r.assign(b, n);
        CloseHandle(p);
    }
    return r;
}
std::wstring WindowExe(HWND w) {
    DWORD pid = 0; GetWindowThreadProcessId(w, &pid);
    auto r = PidExe(pid);
    if (!SameText(FileName(r), L"ApplicationFrameHost.exe")) return r;
    struct Ctx { DWORD host, found; } c{pid, 0};
    EnumChildWindows(w, [](HWND h, LPARAM l) -> BOOL {
        auto& x = *(Ctx*)l; DWORD p = 0; GetWindowThreadProcessId(h, &p);
        if (p && p != x.host) { x.found = p; return FALSE; }
        return TRUE; }, (LPARAM)&c);
    return c.found ? PidExe(c.found) : r;
}

namespace {
enum Kind { None, Auto, Boot, Add, Remove, Back, Browse, Pick };
struct Item { D2D1_RECT_F r; Kind k; size_t i; bool scrolls; };
struct Running { std::wstring path; };
struct Theme { UINT bg, card, hover, text, dim, line, accent, knob, danger; };
const Theme Dark{0x202020, 0x2c2c2c, 0x383838, 0xffffff, 0xa8a8a8, 0x3c3c3c, 0x3ecf8e, 0x16201b, 0xff7b72};
const Theme Light{0xf5f5f5, 0xffffff, 0xececec, 0x1b1b1b, 0x666666, 0xe0e0e0, 0x0a8f5b, 0xffffff, 0xc42b1c};

class Window {
public:
    Window(UiHost* h) : host_(h) {}
    HWND wnd = nullptr;
    bool Create();
    LRESULT Handle(UINT, WPARAM, LPARAM);
    bool Key(WPARAM vk);
    void Refresh() { state_ = host_->State(); Clamp(); if (pick_) Scan(); InvalidateRect(wnd, nullptr, FALSE); }
private:
    UiHost* host_; UiState state_; std::vector<Running> running_;
    std::vector<Item> items_; Kind hotK_ = None; size_t hotI_ = 0; bool tracking_ = false;
    int focus_ = -1; bool pick_ = false, dark_ = false; float scroll_ = 0, maxScroll_ = 0, dpi_ = 96;
    float anim_[2]{}; ULONGLONG animAt_ = 0; bool animInit_ = false;
    ComPtr<ID2D1Factory> d2d_; ComPtr<IDWriteFactory> dw_; ComPtr<IWICImagingFactory> wic_;
    ComPtr<ID2D1HwndRenderTarget> rt_; ComPtr<ID2D1SolidColorBrush> br_;
    ComPtr<IDWriteTextFormat> body_, strong_, glyph_;
    std::map<std::wstring, ComPtr<ID2D1Bitmap>> icons_; std::map<std::wstring, std::wstring> titles_;

    const Theme& T() const { return dark_ ? Dark : Light; }
    void ReadTheme() {
        DWORD v = 1, n = sizeof v;
        RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &v, &n);
        dark_ = v == 0; BOOL d = dark_;
        DwmSetWindowAttribute(wnd, 20 /*DWMWA_USE_IMMERSIVE_DARK_MODE*/, &d, sizeof d);
        COLORREF cap = RGB(T().bg >> 16, (T().bg >> 8) & 255, T().bg & 255);
        DwmSetWindowAttribute(wnd, 35 /*DWMWA_CAPTION_COLOR*/, &cap, sizeof cap);
    }
    ID2D1Brush* B(UINT c, float a = 1) { br_->SetColor(D2D1::ColorF(c, a)); return br_.Get(); }
    void Round(D2D1_RECT_F r, float rad, UINT c) { rt_->FillRoundedRectangle({r, rad, rad}, B(c)); }
    void Text(const std::wstring& s, D2D1_RECT_F r, UINT c, IDWriteTextFormat* f, DWRITE_TEXT_ALIGNMENT al = DWRITE_TEXT_ALIGNMENT_LEADING) {
        f->SetTextAlignment(al);
        rt_->DrawText(s.c_str(), (UINT32)s.size(), f, r, B(c), D2D1_DRAW_TEXT_OPTIONS_CLIP);
    }
    bool Target(); void Paint(); void Scan();
    ID2D1Bitmap* Icon(const std::wstring& path);
    const std::wstring& Title(const std::wstring& p) { auto& t = titles_[p]; if (t.empty()) t = AppTitle(p); return t; }
    bool Hot(Kind k, size_t i) const { return hotK_ == k && hotI_ == i; }
    void Clamp() { if (focus_ >= (int)items_.size()) focus_ = -1; }
    void Put(D2D1_RECT_F r, Kind k, size_t i = 0, bool s = false) { items_.push_back({r, k, i, s}); }
    void Toggle(D2D1_RECT_F row, const wchar_t* label, Kind k, float t);
    void Button(D2D1_RECT_F r, const wchar_t* label, Kind k);
    void List(D2D1_RECT_F area);
    void Activate(Kind k, size_t i); void Animate();
    void SetPick(bool p) { pick_ = p; scroll_ = 0; focus_ = -1; hotK_ = None; if (p) Scan(); InvalidateRect(wnd, nullptr, FALSE); }
    void AddPath(std::wstring p);
    void DoBrowse();
    const Item* Hit(LPARAM l) {
        float x = GET_X_LPARAM(l) * 96 / dpi_, y = GET_Y_LPARAM(l) * 96 / dpi_;
        for (auto& i : items_) if (x >= i.r.left && x < i.r.right && y >= i.r.top && y < i.r.bottom) return &i;
        return nullptr;
    }
};
std::unique_ptr<Window> g_win;

LRESULT CALLBACK Proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (g_win && (g_win->wnd == h || m == WM_NCCREATE)) { g_win->wnd = h; return g_win->Handle(m, w, l); }
    return DefWindowProcW(h, m, w, l);
}

bool Window::Create() {
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, d2d_.GetAddressOf())) ||
        FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), (IUnknown**)dw_.GetAddressOf())) ||
        FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic_)))) return false;
    auto fmt = [&](const wchar_t* fam, DWRITE_FONT_WEIGHT w, float size, ComPtr<IDWriteTextFormat>& f) {
        if (FAILED(dw_->CreateTextFormat(fam, nullptr, w, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, size, L"zh-TW", &f))) return false;
        f->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER); f->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        ComPtr<IDWriteInlineObject> dots; dw_->CreateEllipsisTrimmingSign(f.Get(), &dots);
        DWRITE_TRIMMING tr{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0}; f->SetTrimming(&tr, dots.Get());
        return true; };
    if (!fmt(L"Microsoft JhengHei UI", DWRITE_FONT_WEIGHT_NORMAL, 14, body_) || !fmt(L"Microsoft JhengHei UI", DWRITE_FONT_WEIGHT_BOLD, 15, strong_) ||
        !fmt(L"Segoe MDL2 Assets", DWRITE_FONT_WEIGHT_NORMAL, 13, glyph_)) return false;
    state_ = host_->State();
    HINSTANCE inst = GetModuleHandleW(nullptr);
    WNDCLASSW wc{}; wc.lpfnWndProc = Proc; wc.hInstance = inst; wc.lpszClassName = L"FreeSyncWhitelistUi";
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW); wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(IDI_ON));
    RegisterClassW(&wc);
    POINT c; GetCursorPos(&c);
    MONITORINFO mi{sizeof mi}; GetMonitorInfoW(MonitorFromPoint(c, MONITOR_DEFAULTTONEAREST), &mi);
    wnd = CreateWindowExW(0, wc.lpszClassName, L"FreeSync 白名單", WS_OVERLAPPEDWINDOW & ~WS_MAXIMIZEBOX, mi.rcWork.left, mi.rcWork.top, 100, 100, nullptr, nullptr, inst, nullptr);
    if (!wnd) return false;
    dpi_ = (float)GetDpiForWindow(wnd);
    int w = (int)(420 * dpi_ / 96), h = (int)(600 * dpi_ / 96);
    SetWindowPos(wnd, nullptr, (mi.rcWork.left + mi.rcWork.right - w) / 2, (mi.rcWork.top + mi.rcWork.bottom - h) / 2, w, h, SWP_NOZORDER);
    DragAcceptFiles(wnd, TRUE); ReadTheme();
    ShowWindow(wnd, SW_SHOWNORMAL); SetForegroundWindow(wnd);
    return true;
}

bool Window::Target() {
    if (rt_) return true;
    RECT r; GetClientRect(wnd, &r);
    // Software rendering on purpose: it avoids loading a D3D driver into a resident process.
    auto p = D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_SOFTWARE, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE), dpi_, dpi_);
    if (FAILED(d2d_->CreateHwndRenderTarget(p, D2D1::HwndRenderTargetProperties(wnd, D2D1::SizeU(r.right, r.bottom), D2D1_PRESENT_OPTIONS_IMMEDIATELY), &rt_))) return false;
    return SUCCEEDED(rt_->CreateSolidColorBrush(D2D1::ColorF(0), &br_));
}

ID2D1Bitmap* Window::Icon(const std::wstring& path) {
    if (auto it = icons_.find(path); it != icons_.end()) return it->second.Get();
    auto& out = icons_[path];
    SHFILEINFOW fi{};
    bool exists = GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
    SHGetFileInfoW(path.c_str(), FILE_ATTRIBUTE_NORMAL, &fi, sizeof fi, SHGFI_ICON | SHGFI_LARGEICON | (exists ? 0 : SHGFI_USEFILEATTRIBUTES));
    if (fi.hIcon) {
        ComPtr<IWICBitmap> b; ComPtr<IWICFormatConverter> c;
        if (SUCCEEDED(wic_->CreateBitmapFromHICON(fi.hIcon, &b)) && SUCCEEDED(wic_->CreateFormatConverter(&c)) &&
            SUCCEEDED(c->Initialize(b.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom)))
            rt_->CreateBitmapFromWicBitmap(c.Get(), &out);
        DestroyIcon(fi.hIcon);
    }
    return out.Get();
}

void Window::Scan() {
    running_.clear();
    EnumWindows([](HWND h, LPARAM l) -> BOOL {
        auto& self = *(Window*)l;
        if (h == self.wnd || !IsWindowVisible(h) || GetWindow(h, GW_OWNER) || (GetWindowLongW(h, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) || !GetWindowTextLengthW(h)) return TRUE;
        DWORD cloaked = 0; DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof cloaked);
        auto p = cloaked ? L"" : WindowExe(h);
        if (p.empty()) return TRUE;
        auto n = FileName(p);
        auto same = [&](const std::wstring& q) { return SameText(FileName(q), n); };
        if (SameText(n, L"explorer.exe") || SameText(n, L"ApplicationFrameHost.exe") || std::any_of(self.state_.apps.begin(), self.state_.apps.end(), same) ||
            std::any_of(self.running_.begin(), self.running_.end(), [&](auto& r) { return same(r.path); })) return TRUE;
        self.running_.push_back({p});
        return TRUE; }, (LPARAM)this);
}

void Window::Toggle(D2D1_RECT_F row, const wchar_t* label, Kind k, float t) {
    Round(row, 8, Hot(k, 0) ? T().hover : T().card);
    Text(label, {row.left + 16, row.top, row.right - 80, row.bottom}, T().text, body_.Get());
    float cy = (row.top + row.bottom) / 2, x = row.right - 56;
    D2D1_RECT_F tr{x, cy - 10, x + 40, cy + 10};
    Round(tr, 10, T().line);
    rt_->FillRoundedRectangle({tr, 10, 10}, B(T().accent, t));
    rt_->FillEllipse({{x + 10 + 20 * t, cy}, 6, 6}, B(t > .5f ? T().knob : T().dim));
    Put(row, k);
}
void Window::Button(D2D1_RECT_F r, const wchar_t* label, Kind k) {
    Round(r, 8, Hot(k, 0) ? T().hover : T().card);
    Text(label, r, T().accent, strong_.Get(), DWRITE_TEXT_ALIGNMENT_CENTER);
    Put(r, k);
}

void Window::List(D2D1_RECT_F a) {
    const float H = 52;
    size_t n = pick_ ? running_.size() : state_.apps.size();
    maxScroll_ = std::max(0.f, n * H - (a.bottom - a.top)); scroll_ = std::clamp(scroll_, 0.f, maxScroll_);
    if (!n) { Text(pick_ ? L"沒有可加入的執行中程式" : L"把遊戲拖到這裡", a, T().dim, body_.Get(), DWRITE_TEXT_ALIGNMENT_CENTER); return; }
    rt_->PushAxisAlignedClip(a, D2D1_ANTIALIAS_MODE_ALIASED);
    for (size_t i = 0; i < n; ++i) {
        float y = a.top + i * H - scroll_;
        const std::wstring& path = pick_ ? running_[i].path : state_.apps[i];
        D2D1_RECT_F r{a.left, y, a.right, y + H - 4};
        bool vis = r.bottom > a.top && r.top < a.bottom;
        D2D1_RECT_F hit = pick_ ? r : D2D1_RECT_F{r.right - 44, r.top + 4, r.right - 4, r.bottom - 4};
        Put(hit, pick_ ? Pick : Remove, i, true);
        auto& h = items_.back().r; // clip the hit area, keep off-screen items reachable by keyboard
        if (vis) { h.top = std::max(h.top, a.top); h.bottom = std::min(h.bottom, a.bottom); }
        else { h.bottom = h.top = -1; }
        if (!vis) continue;
        Round(r, 8, pick_ && Hot(Pick, i) ? T().hover : T().card);
        if (auto* b = Icon(path)) rt_->DrawBitmap(b, {r.left + 14, y + 12, r.left + 38, y + 36}, 1, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
        Text(Title(path), {r.left + 52, r.top, r.right - (pick_ ? 16.f : 52.f), r.bottom}, T().text, body_.Get());
        if (!pick_) {
            if (Hot(Remove, i)) Round(hit, 6, T().hover);
            Text(L"\xE711", hit, Hot(Remove, i) ? T().danger : T().dim, glyph_.Get(), DWRITE_TEXT_ALIGNMENT_CENTER);
        }
    }
    if (maxScroll_ > 0) {
        float view = a.bottom - a.top, len = std::max(24.f, view * view / (n * H)), y = a.top + (view - len) * scroll_ / maxScroll_;
        Round({a.right + 5, y, a.right + 8, y + len}, 1.5f, T().dim);
    }
    rt_->PopAxisAlignedClip();
}

void Window::Paint() {
    PAINTSTRUCT ps; BeginPaint(wnd, &ps);
    if (Target()) {
        items_.clear();
        rt_->BeginDraw(); rt_->Clear(D2D1::ColorF(T().bg));
        auto sz = rt_->GetSize(); float L = 20, R = sz.width - 20, y = 12;
        if (!animInit_) { anim_[0] = state_.automatic; anim_[1] = state_.autostart; animInit_ = true; }
        if (pick_) {
            D2D1_RECT_F b{L, y, L + 36, y + 36};
            if (Hot(Back, 0)) Round(b, 6, T().hover);
            Text(L"\xE72B", b, T().text, glyph_.Get(), DWRITE_TEXT_ALIGNMENT_CENTER); Put(b, Back);
            Text(L"加入程式", {L + 46, y, R, y + 36}, T().text, strong_.Get());
            List({L, y + 48, R, sz.height - 72});
            Button({L, sz.height - 60, R, sz.height - 16}, L"瀏覽…", Browse);
        } else {
            if (!state_.error.empty()) { Text(state_.error, {L, y, R, y + 36}, T().danger, body_.Get()); y += 40; }
            for (auto& d : state_.displays) {
                Text(d.name, {L, y, R - 110, y + 36}, T().text, strong_.Get());
                UINT c = d.on ? T().accent : T().dim;
                Text(d.on ? L"FreeSync 開" : L"FreeSync 關", {R - 120, y, R, y + 36}, c, body_.Get(), DWRITE_TEXT_ALIGNMENT_TRAILING);
                rt_->FillEllipse({{R - 89, y + 18}, 4, 4}, B(c));
                y += 36;
            }
            y += 8;
            Toggle({L, y, R, y + 48}, L"自動切換", Auto, anim_[0]);
            List({L, y + 64, R, sz.height - 132});
            Button({L, sz.height - 120, R, sz.height - 76}, L"加入程式", Add);
            Toggle({L, sz.height - 64, R, sz.height - 16}, L"開機時啟動", Boot, anim_[1]);
        }
        Clamp();
        if (focus_ >= 0) { auto r = items_[focus_].r; if (r.bottom > r.top) rt_->DrawRoundedRectangle({{r.left + 1, r.top + 1, r.right - 1, r.bottom - 1}, 7, 7}, B(T().text), 2); }
        if (rt_->EndDraw() == D2DERR_RECREATE_TARGET) { rt_.Reset(); br_.Reset(); icons_.clear(); InvalidateRect(wnd, nullptr, FALSE); }
    }
    EndPaint(wnd, &ps);
}

void Window::Animate() {
    ULONGLONG now = GetTickCount64(); float step = (now - animAt_) / 140.f; animAt_ = now;
    bool done = true; float goal[2]{state_.automatic ? 1.f : 0.f, state_.autostart ? 1.f : 0.f};
    for (int i = 0; i < 2; ++i) {
        float d = goal[i] - anim_[i];
        if (std::fabs(d) <= step) anim_[i] = goal[i]; else { anim_[i] += d > 0 ? step : -step; done = false; }
    }
    if (done) KillTimer(wnd, 1);
    InvalidateRect(wnd, nullptr, FALSE);
}

void Window::AddPath(std::wstring p) {
    if (p.size() > 4 && SameText(p.substr(p.size() - 4), L".lnk")) {
        ComPtr<IShellLinkW> link; ComPtr<IPersistFile> pf; wchar_t t[MAX_PATH]{};
        if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link))) && SUCCEEDED(link.As(&pf)) &&
            SUCCEEDED(pf->Load(p.c_str(), STGM_READ)) && link->GetPath(t, MAX_PATH, nullptr, 0) == S_OK) p = t;
    }
    if (p.size() > 4 && SameText(p.substr(p.size() - 4), L".exe")) host_->AddApp(p);
    else MessageBoxW(wnd, L"請選擇 .exe 程式或指向它的捷徑。", L"無法加入", MB_OK | MB_ICONINFORMATION);
}
void Window::DoBrowse() {
    wchar_t f[2048]{}; OPENFILENAMEW o{sizeof o}; o.hwndOwner = wnd; o.lpstrFile = f; o.nMaxFile = 2048;
    o.lpstrFilter = L"程式\0*.exe;*.lnk\0"; o.Flags = OFN_FILEMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR;
    if (GetOpenFileNameW(&o)) { AddPath(f); SetPick(false); }
}
void Window::Activate(Kind k, size_t i) {
    switch (k) {
    case Auto: host_->SetAutomatic(!state_.automatic); break;
    case Boot: host_->SetAutostart(!state_.autostart); break;
    case Add: SetPick(true); return;
    case Back: SetPick(false); return;
    case Browse: DoBrowse(); return;
    case Pick: if (i < running_.size()) { auto p = running_[i].path; SetPick(false); host_->AddApp(p); } break;
    case Remove: if (i < state_.apps.size()) host_->RemoveApp(i); break;
    default: return;
    }
    Refresh();
    if (k == Auto || k == Boot) { animAt_ = GetTickCount64(); SetTimer(wnd, 1, 15, nullptr); }
}

bool Window::Key(WPARAM vk) {
    int n = (int)items_.size();
    if (vk == VK_ESCAPE) { if (pick_) SetPick(false); else PostMessageW(wnd, WM_CLOSE, 0, 0); return true; }
    if (!n) return false;
    if (vk == VK_TAB || vk == VK_DOWN || vk == VK_UP) {
        bool back = vk == VK_UP || (vk == VK_TAB && GetKeyState(VK_SHIFT) < 0);
        focus_ = focus_ < 0 ? (back ? n - 1 : 0) : (focus_ + (back ? n - 1 : 1)) % n;
        if (items_[focus_].scrolls) { // bring the focused row to the middle of the list
            RECT c; GetClientRect(wnd, &c);
            scroll_ = std::clamp(items_[focus_].i * 52.f - c.bottom * 96 / dpi_ * .25f, 0.f, maxScroll_);
        }
        InvalidateRect(wnd, nullptr, FALSE); return true;
    }
    if ((vk == VK_RETURN || vk == VK_SPACE) && focus_ >= 0) { auto it = items_[focus_]; Activate(it.k, it.i); return true; }
    if (vk == VK_DELETE && focus_ >= 0 && items_[focus_].k == Remove) { auto it = items_[focus_]; Activate(it.k, it.i); return true; }
    return false;
}

LRESULT Window::Handle(UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_PAINT: Paint(); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_SIZE: if (rt_) rt_->Resize(D2D1::SizeU(LOWORD(l), HIWORD(l))); InvalidateRect(wnd, nullptr, FALSE); return 0;
    case WM_GETMINMAXINFO: { float s = GetDpiForWindow(wnd) / 96.f; ((MINMAXINFO*)l)->ptMinTrackSize = {(LONG)(360 * s), (LONG)(440 * s)}; return 0; }
    case WM_DPICHANGED: {
        dpi_ = LOWORD(w); if (rt_) rt_->SetDpi(dpi_, dpi_);
        auto* r = (RECT*)l; SetWindowPos(wnd, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE); return 0; }
    case WM_SETTINGCHANGE: ReadTheme(); InvalidateRect(wnd, nullptr, FALSE); return 0;
    case WM_TIMER: Animate(); return 0;
    case WM_ACTIVATE: if (LOWORD(w) != WA_INACTIVE) Refresh(); return 0;
    case WM_MOUSEMOVE: {
        if (!tracking_) { TRACKMOUSEEVENT t{sizeof t, TME_LEAVE, wnd, 0}; tracking_ = TrackMouseEvent(&t); }
        auto* i = Hit(l); Kind k = i ? i->k : None; size_t n = i ? i->i : 0;
        if (k != hotK_ || n != hotI_) { hotK_ = k; hotI_ = n; InvalidateRect(wnd, nullptr, FALSE); }
        return 0; }
    case WM_MOUSELEAVE: tracking_ = false; hotK_ = None; InvalidateRect(wnd, nullptr, FALSE); return 0;
    case WM_LBUTTONUP: if (auto* i = Hit(l)) { auto it = *i; focus_ = -1; Activate(it.k, it.i); } return 0;
    case WM_MOUSEWHEEL: scroll_ = std::clamp(scroll_ - GET_WHEEL_DELTA_WPARAM(w) * .6f, 0.f, maxScroll_); InvalidateRect(wnd, nullptr, FALSE); return 0;
    case WM_DROPFILES: {
        HDROP d = (HDROP)w; std::vector<std::wstring> fs;
        for (UINT i = 0, n = DragQueryFileW(d, ~0u, nullptr, 0); i < n; ++i) { wchar_t f[2048]; if (DragQueryFileW(d, i, f, 2048)) fs.push_back(f); }
        DragFinish(d);
        if (pick_) SetPick(false);
        for (auto& f : fs) AddPath(f);
        Refresh(); return 0; }
    case WM_CLOSE: DestroyWindow(wnd); return 0;
    case WM_NCDESTROY: { HWND h = wnd; auto keep = std::move(g_win); return DefWindowProcW(h, m, w, l); } // frees all drawing resources
    }
    return DefWindowProcW(wnd, m, w, l);
}
} // namespace

void UiShow(UiHost* host) {
    if (g_win && g_win->wnd) { ShowWindow(g_win->wnd, SW_RESTORE); SetForegroundWindow(g_win->wnd); return; }
    g_win = std::make_unique<Window>(host);
    if (!g_win->Create()) { if (g_win && g_win->wnd) DestroyWindow(g_win->wnd); g_win.reset(); MessageBoxW(nullptr, L"無法建立視窗。", L"FreeSync 白名單", MB_ICONERROR); }
}
void UiRefresh() { if (g_win && g_win->wnd) g_win->Refresh(); }
void UiClose() { if (g_win && g_win->wnd) DestroyWindow(g_win->wnd); }
bool UiTranslate(MSG& m) { return m.message == WM_KEYDOWN && g_win && m.hwnd == g_win->wnd && g_win->Key(m.wParam); }
