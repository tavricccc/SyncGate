// Repeated display changes must not crash the driver library. Read-only: never changes FreeSync.
#include "../src/freesync.h"
#include <cstdio>
int wmain() {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    FreeSync fs;
    if (!fs.Open(nullptr, WM_NULL)) { puts("skipped: no AMD driver"); return 77; }
    for (int i = 0; i < 50; ++i) if (!fs.Open(nullptr, WM_NULL)) { printf("FAIL: reopen %d\n", i); return 1; }
    fs.Close();
    puts("all passed");
    return 0;
}
