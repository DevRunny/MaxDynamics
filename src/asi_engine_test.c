/* Minimal engine fixture. Long enough prologues for the same hooks as 1.05. */
#include <windows.h>
static volatile int calls;
static int renderer;
#pragma comment(linker, "/EXPORT:?init@P_Driver@@QAEXPBVP_HWAccelerationLevel@1@@Z=@test_init@12")
#pragma comment(linker, "/EXPORT:?beginScene@P_Driver@@QAEXXZ=@test_begin@8")
void __fastcall test_init(void* self, void* edx, const void* level) {
    if (self == &renderer && level == &calls) ++calls;
}
void __fastcall test_begin(void* self, void* edx) {
    if (self == &renderer) ++calls;
}
__declspec(dllexport) int fixture_run(int late) {
    typedef void (__fastcall *Init)(void*, void*, const void*);
    typedef void (__fastcall *Begin)(void*, void*);
    HMODULE e2 = GetModuleHandleW(L"e2mfc.dll");
    Init init = (Init)GetProcAddress(e2, "?init@P_Driver@@QAEXPBVP_HWAccelerationLevel@1@@Z");
    Begin begin = (Begin)GetProcAddress(e2, "?beginScene@P_Driver@@QAEXXZ");
    if (!init || !begin) return 0;
    if (!late) init(&renderer, NULL, (const void*)&calls);
    begin(&renderer, NULL);
    begin(&renderer, NULL);
    return calls == (late ? 2 : 3);
}
