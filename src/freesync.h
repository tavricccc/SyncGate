#pragma once
#include "SDK/ADLXHelper/Windows/Cpp/ADLXHelper.h"
#include "SDK/Include/IDesktops.h"
#include "SDK/Include/IDisplaySettings.h"
#include "SDK/Include/IDisplays.h"
#include <windows.h>
#include <memory>
#include <string>
#include <vector>

struct Display {
    uint64_t id = 0;
    std::wstring name;
    POINT origin{};
    bool mapped = false; // origin known, so it can be matched to a Windows monitor
    bool on = false;
    adlx::IADLXDisplayFreeSyncPtr fs;
};

// Owns ADLX. UI thread only; driver callbacks are forwarded as posted messages.
// Posts (msg, 0) when FreeSync state changed and (msg, 1) when the display list changed.
class FreeSync {
public:
    FreeSync();
    ~FreeSync();
    bool Open(HWND notify, UINT msg); // connects once, then re-reads the display list on every call
    void Close();                 // final: call at exit only, the driver cannot be reopened in this process
    void Refresh();               // re-read state from the driver
    bool Set(Display& d, bool on); // no call when already there; verified by read-back
    std::vector<Display> displays; // supported displays only
private:
    struct Listener;
    bool Connect(HWND notify, UINT msg);
    ADLXHelper adlx_;
    adlx::IADLXDisplayChangedHandlingPtr handling_;
    std::unique_ptr<Listener> listener_;
    bool open_ = false;
};
