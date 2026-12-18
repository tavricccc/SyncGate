#include "freesync.h"
#include <map>
using namespace adlx;

struct FreeSync::Listener : IADLXDisplaySettingsChangedListener, IADLXDisplayListChangedListener {
    HWND wnd; UINT msg;
    Listener(HWND w, UINT m) : wnd(w), msg(m) {}
    adlx_bool ADLX_STD_CALL OnDisplaySettingsChanged(IADLXDisplaySettingsChangedEvent* e) override {
        if (e->IsFreeSyncChanged()) PostMessageW(wnd, msg, 0, 0);
        return true;
    }
    adlx_bool ADLX_STD_CALL OnDisplayListChanged(IADLXDisplayList*) override {
        PostMessageW(wnd, msg, 1, 0);
        return true;
    }
};

FreeSync::FreeSync() = default;
FreeSync::~FreeSync() { Close(); }

static std::wstring Wide(const char* s) {
    if (!s) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, nullptr, 0);
    std::wstring r(n ? n - 1 : 0, 0);
    MultiByteToWideChar(CP_UTF8, 0, s, -1, r.data(), n);
    return r;
}

// The driver keeps amdadlx64.dll loaded once displays have been enumerated, and initializing
// that leftover copy again dereferences null inside it. So: one session per process.
bool FreeSync::Connect(HWND notify, UINT msg) {
    if (open_) return true;
    if (ADLX_FAILED(adlx_.Initialize())) { adlx_.Terminate(); return false; } // nothing enumerated yet, so a retry is safe
    open_ = true;
    listener_ = std::make_unique<Listener>(notify, msg);
    IADLXDisplayServicesPtr svc;
    if (ADLX_SUCCEEDED(adlx_.GetSystemServices()->GetDisplaysServices(&svc)) && ADLX_SUCCEEDED(svc->GetDisplayChangedHandling(&handling_))) {
        handling_->AddDisplaySettingsEventListener(listener_.get());
        handling_->AddDisplayListEventListener(listener_.get());
    }
    return true;
}

bool FreeSync::Open(HWND notify, UINT msg) {
    displays.clear();
    if (!Connect(notify, msg)) return false;
    IADLXDisplayServicesPtr svc;
    IADLXDisplayListPtr list;
    if (ADLX_FAILED(adlx_.GetSystemServices()->GetDisplaysServices(&svc)) || ADLX_FAILED(svc->GetDisplays(&list))) return false;
    // Only plain one-display desktops can be matched to a monitor by position.
    std::map<uint64_t, POINT> origins;
    IADLXDesktopServicesPtr dsvc;
    IADLXDesktopListPtr desks;
    if (ADLX_SUCCEEDED(adlx_.GetSystemServices()->GetDesktopsServices(&dsvc)) && ADLX_SUCCEEDED(dsvc->GetDesktops(&desks)))
        for (adlx_uint i = desks->Begin(); i != desks->End(); ++i) {
            IADLXDesktopPtr desk; IADLXDisplayListPtr dl; ADLX_Point p{};
            if (ADLX_FAILED(desks->At(i, &desk)) || ADLX_FAILED(desk->TopLeft(&p)) || ADLX_FAILED(desk->GetDisplays(&dl)) || dl->Size() != 1) continue;
            IADLXDisplayPtr d; adlx_size id = 0;
            if (ADLX_SUCCEEDED(dl->At(dl->Begin(), &d)) && ADLX_SUCCEEDED(d->UniqueId(&id))) origins[id] = {p.x, p.y};
        }
    for (adlx_uint i = list->Begin(); i != list->End(); ++i) {
        IADLXDisplayPtr disp; Display d; adlx_size id = 0; const char* name = nullptr; adlx_bool sup = 0, on = 0;
        if (ADLX_FAILED(list->At(i, &disp)) || ADLX_FAILED(disp->UniqueId(&id)) || ADLX_FAILED(svc->GetFreeSync(disp, &d.fs)) ||
            ADLX_FAILED(d.fs->IsSupported(&sup)) || !sup || ADLX_FAILED(d.fs->IsEnabled(&on))) continue;
        disp->Name(&name);
        d.id = id; d.name = Wide(name); d.on = on != 0;
        if (auto it = origins.find(id); it != origins.end()) { d.mapped = true; d.origin = it->second; }
        displays.push_back(d);
    }
    return true;
}

void FreeSync::Close() {
    if (!open_) return;
    if (handling_) {
        handling_->RemoveDisplaySettingsEventListener(listener_.get());
        handling_->RemoveDisplayListEventListener(listener_.get());
        handling_ = nullptr;
    }
    displays.clear();
    adlx_.Terminate();
    listener_.reset();
    open_ = false;
}
void FreeSync::Refresh() {
    for (auto& d : displays) { adlx_bool on = 0; if (ADLX_SUCCEEDED(d.fs->IsEnabled(&on))) d.on = on != 0; }
}

bool FreeSync::Set(Display& d, bool on) {
    if (d.on == on) return true;
    adlx_bool now = !on;
    if (ADLX_FAILED(d.fs->SetEnabled(on)) || ADLX_FAILED(d.fs->IsEnabled(&now))) return false;
    d.on = now != 0;
    return d.on == on;
}
