#include "core.h"
#include <sstream>

static std::string Utf8(const std::wstring& s) {
    int n = WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0, nullptr, nullptr);
    std::string r(n, 0);
    WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), r.data(), n, nullptr, nullptr);
    return r;
}
static std::wstring Wide(const std::string& s) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring r(n, 0);
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), r.data(), n);
    return r;
}
std::wstring FileName(const std::wstring& p) { return p.substr(p.find_last_of(L"\\/") + 1); }
bool SameText(const std::wstring& a, const std::wstring& b) {
    return CompareStringOrdinal(a.c_str(), (int)a.size(), b.c_str(), (int)b.size(), TRUE) == CSTR_EQUAL;
}
int FindApp(const Config& c, const std::wstring& path) {
    auto n = FileName(path);
    if (n.empty()) return -1;
    for (size_t i = 0; i < c.apps.size(); ++i) if (SameText(FileName(c.apps[i]), n)) return (int)i;
    return -1;
}
std::string Serialize(const Config& c) {
    std::string s = std::string("auto=") + (c.automatic ? "1" : "0") + "\n";
    for (auto& a : c.apps) s += "app=" + Utf8(a) + "\n";
    for (auto& [id, on] : c.restore) s += "restore=" + std::to_string(id) + ":" + (on ? "1" : "0") + "\n";
    return s;
}
Config Parse(const std::string& text) {
    Config c;
    std::istringstream in(text);
    std::string l;
    while (std::getline(in, l)) {
        if (!l.empty() && l.back() == '\r') l.pop_back();
        if (l.rfind("auto=", 0) == 0) c.automatic = l.substr(5) != "0";
        else if (l.rfind("app=", 0) == 0) {
            auto p = Wide(l.substr(4));
            if (!p.empty() && FindApp(c, p) < 0) c.apps.push_back(p);
        } else if (l.rfind("restore=", 0) == 0) {
            char* end = nullptr;
            uint64_t id = strtoull(l.c_str() + 8, &end, 10);
            if (end != l.c_str() + 8 && *end == ':' && (end[1] == '0' || end[1] == '1')) c.restore[id] = end[1] == '1';
        }
    }
    return c;
}
bool Load(const std::wstring& file, Config& out) {
    HANDLE h = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) { out = {}; return GetLastError() == ERROR_FILE_NOT_FOUND || GetLastError() == ERROR_PATH_NOT_FOUND; }
    std::string s; char buf[4096]; DWORD n = 0; BOOL ok;
    while ((ok = ReadFile(h, buf, sizeof buf, &n, nullptr)) && n) s.append(buf, n);
    CloseHandle(h);
    out = Parse(s);
    return ok != 0;
}
bool Save(const std::wstring& file, const Config& c) {
    auto tmp = file + L".tmp", dir = file.substr(0, file.find_last_of(L'\\'));
    CreateDirectoryW(dir.c_str(), nullptr);
    HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    auto s = Serialize(c); DWORD n = 0;
    bool ok = WriteFile(h, s.data(), (DWORD)s.size(), &n, nullptr) && n == s.size() && FlushFileBuffers(h);
    CloseHandle(h);
    return ok && MoveFileExW(tmp.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
}
