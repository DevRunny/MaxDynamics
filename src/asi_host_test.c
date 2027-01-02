/* An isolated 32-bit process with the game's two relevant imports. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <string.h>
__declspec(dllimport) int fixture_run(int late);
__declspec(dllimport) void DirectInputCreateA(void); /* Only the import is used. */
typedef void (__cdecl *InitializeFn)(void);

int main(int argc, char** argv) {
    HMODULE asi;
    InitializeFn init;
    int byLoader = argc > 1 && !strcmp(argv[1], "--loader");
    int late = argc > 1 && !strcmp(argv[1], "--late");
    printf("DirectInput import %p\n", (void*)DirectInputCreateA);
    asi = byLoader ? GetModuleHandleW(L"MaxDynamics.asi") : LoadLibraryW(L"scripts\\MaxDynamics.asi");
    if (!asi || GetProcAddress(asi, "Direct3DCreate8")) {
        fprintf(stderr, "MaxDynamics.asi missing or invalid (error %lu)\n", GetLastError());
        return 1;
    }
    init = (InitializeFn)GetProcAddress(asi, "InitializeASI");
    if (!init) return 2;
    if (!byLoader) {
        init();
        init();
    }
    if (!fixture_run(late)) return 3;
    if (GetModuleHandleW(L"d3d8.dll")) return 4;
    if (GetFileAttributesW(L"scripts\\MaxDynamics.ini") != INVALID_FILE_ATTRIBUTES) return 5;
    puts("ASI callbacks returned, no graphics DLL loaded by plugin");
    return 0;
}
