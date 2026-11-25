#pragma once
#include <windows.h>
#include <string>
#include <vector>

struct UiState {
    struct Disp { std::wstring name; bool on; };
    std::vector<Disp> displays;
    std::vector<std::wstring> apps;
    bool automatic = true, autostart = false;
    std::wstring error;
};
struct UiHost {
    virtual UiState State() = 0;
    virtual void SetAutomatic(bool) = 0;
    virtual void SetAutostart(bool) = 0;
    virtual void AddApp(const std::wstring& path) = 0;
    virtual void RemoveApp(size_t i) = 0;
};
std::wstring AppTitle(const std::wstring& path);
std::wstring WindowExe(HWND w); // full path, resolving UWP frame hosts; empty when unreadable
void UiShow(UiHost* host);      // creates or activates the window
void UiRefresh();
void UiClose();                 // the window and all drawing resources exist only while visible
bool UiTranslate(MSG& m);       // keyboard navigation
