#include "../src/core.h"
#include <cstdio>
static int fails;
#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); ++fails; } } while (0)
int wmain() {
    Config c; c.automatic = false; c.apps = {L"C:\\遊戲\\A.exe", L"D:\\b c.exe"}; c.restore[18446744073709551615ull] = true; c.restore[7] = false;
    Config d = Parse(Serialize(c));
    CHECK(d.automatic == false && d.apps == c.apps && d.restore == c.restore);
    CHECK(FindApp(c, L"X:\\other\\a.EXE") == 0 && FindApp(c, L"z.exe") == -1 && FindApp(c, L"") == -1);
    Config e = Parse("auto=1\r\napp=C:\\x.exe\r\napp=D:\\X.EXE\njunk\nrestore=abc:1\nrestore=5:9\nrestore=5\n");
    CHECK(e.automatic && e.apps.size() == 1 && e.restore.empty());
    CHECK(!WantOn(false, false, true) && !WantOn(false, true, true) && WantOn(true, true, true) && !WantOn(true, true, false) && WantOn(true, false, false));
    wchar_t t[MAX_PATH]; GetTempPathW(MAX_PATH, t);
    std::wstring f = std::wstring(t) + L"syncgate_test.ini"; Config g;
    DeleteFileW(f.c_str());
    CHECK(Load(f, g) && g.automatic && g.apps.empty());
    CHECK(Save(f, c) && Save(f, c) && Load(f, g) && g.apps == c.apps);
    DeleteFileW(f.c_str());
    CHECK(!Save(L"Z:\\nope\\nope\\x.ini", c));
    printf(fails ? "FAILED\n" : "all passed\n");
    return fails;
}
