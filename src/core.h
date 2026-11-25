#pragma once
#include <windows.h>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

struct Config {
    bool automatic = true;
    std::vector<std::wstring> apps;        // full paths; matched by file name so updates that move the folder still match
    std::map<uint64_t, bool> restore;      // state to put back per display; present only while we own the setting
};

std::wstring FileName(const std::wstring& path);
bool SameText(const std::wstring& a, const std::wstring& b);
int FindApp(const Config& c, const std::wstring& path); // -1 when absent
std::string Serialize(const Config& c);
Config Parse(const std::string& text);
bool Load(const std::wstring& file, Config& out);       // a missing file is a default config
bool Save(const std::wstring& file, const Config& c);   // atomic replace

// The rule: on only for a listed app, on the display that shows it. Unmapped displays follow the app anywhere.
inline bool WantOn(bool listed, bool mapped, bool onThisDisplay) { return listed && (!mapped || onThisDisplay); }
