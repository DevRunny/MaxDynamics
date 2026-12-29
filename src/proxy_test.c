#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <string.h>

static int fail(const char* msg) {
    fprintf(stderr, "FAIL %s\n", msg);
    return 1;
}

int main(int argc, char** argv) {
    HMODULE dll;
    typedef void* (WINAPI *CreateFn)(UINT);
    typedef UINT (WINAPI *CountFn)(void*);
    typedef ULONG (WINAPI *RelFn)(void*);
    typedef HRESULT (WINAPI *QiFn)(void*, const GUID*, void**);
    typedef HRESULT (WINAPI *DevFn)(void*, UINT, DWORD, HWND, DWORD, void*, void**);
    CreateFn create;
    void* d3d;
    void** vt;
    GUID iid = { 0, 0, 0, { 0xC0, 0, 0, 0, 0, 0, 0, 0x46 } };
    void* unk = NULL;
    WNDCLASSA wc;
    HWND hwnd;
    struct {
        UINT BackBufferWidth, BackBufferHeight, BackBufferFormat, BackBufferCount;
        DWORD MultiSampleType;
        DWORD SwapEffect, hDeviceWindow, Windowed, EnableAutoDepthStencil, AutoDepthStencilFormat;
        DWORD Flags, FullScreen_RefreshRateInHz, FullScreen_PresentationInterval;
    } present;
    void* device = NULL;
    HRESULT hr;
    UINT adapters;
    FARPROC names[5];
    const char* exports[] = {
        "Direct3DCreate8", "DebugSetMute", "ValidatePixelShader",
        "ValidateVertexShader", "Direct3D8EnableMaximizedWindowedModeShim"
    };
    int i;

    const char* mode = argc == 2 ? argv[1] : "";
    if (!strcmp(mode, "--external") && !LoadLibraryW(L".\\MaxPayne.WidescreenFix.asi"))
        return fail("load test ASI");
    dll = LoadLibraryA("d3d8.dll");
    if (!dll)
        return fail("LoadLibrary");
    for (i = 0; i < 5; i++) {
        names[i] = GetProcAddress(dll, exports[i]);
        if (!names[i])
            return fail(exports[i]);
    }
    create = (CreateFn)names[0];
    d3d = create(220);
    {
        int solo = !strcmp(mode, "--solo");
        int pair = !strcmp(mode, "--pair");
        HMODULE fix = GetModuleHandleW(L"WidescreenFix.dll");
        if (!!GetProcAddress(dll, "MaxDynamicsWidescreenV1") != solo)
            return fail("incorrect proxy export");
        if (!!fix != pair || (fix && !GetProcAddress(fix, "MaxDynamicsWidescreenV1")))
            return fail("incorrect companion selection");
    }
    if (argc == 2 && !strcmp(argv[1], "--settings")) {
        /* The startup path runs before Direct3D initialization, even on headless CI. */
        if (d3d)
            ((RelFn)(*(void***)d3d)[2])(d3d);
        return 0;
    }
    if (!d3d) {
        /* A build server may have no Direct3D at all; a player's PC must. */
        if (GetEnvironmentVariableA("CI", NULL, 0)) {
            printf("no Direct3D on this machine, drawing is not checked\n");
            return 0;
        }
        return fail("Direct3DCreate8");
    }
    vt = *(void***)d3d;
    adapters = ((CountFn)vt[4])(d3d);
    printf("adapters %u\n", adapters);
    {
        typedef HRESULT (WINAPI *IdFn)(void*, UINT, DWORD, void*);
        struct {
            char Driver[512];
            char Description[512];
            char rest[64];
        } id;
        ZeroMemory(&id, sizeof id);
        if (((IdFn)vt[5])(d3d, 0, 2 /* no WHQL check */, &id) >= 0)
            printf("adapter %s (%s)\n", id.Description, id.Driver);
    }
    hr = ((QiFn)vt[0])(d3d, &iid, &unk);
    if (hr < 0 || unk != d3d)
        return fail("QueryInterface");

    ZeroMemory(&wc, sizeof wc);
    wc.lpfnWndProc = DefWindowProcA;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "RagdollProxyTest";
    RegisterClassA(&wc);
    hwnd = CreateWindowA(wc.lpszClassName, "t", WS_OVERLAPPEDWINDOW, 0, 0, 320, 240, NULL, NULL, wc.hInstance, NULL);
    ZeroMemory(&present, sizeof present);
    present.BackBufferWidth = 64;
    present.BackBufferHeight = 64;
    present.BackBufferFormat = 22;
    present.BackBufferCount = 1;
    present.SwapEffect = 1;
    present.Windowed = 1;
    present.hDeviceWindow = (DWORD)(ULONG_PTR)hwnd;
    hr = ((DevFn)vt[15])(d3d, 0, 1, hwnd, 0x20, &present, &device);
    if (hr < 0)
        hr = ((DevFn)vt[15])(d3d, 0, 2, hwnd, 0x20, &present, &device);
    printf("CreateDevice hr %08lx device %p\n", (unsigned long)hr, device);
    if (hr >= 0 && device) {
        typedef HRESULT (WINAPI *PresentFn)(void*, const void*, const void*, HWND, const void*);
        typedef HRESULT (WINAPI *ResetFn)(void*, void*);
        void** dvt = *(void***)device;
        present.BackBufferWidth = 128;
        present.BackBufferHeight = 72;
        hr = ((ResetFn)dvt[14])(device, &present);
        printf("Reset 16:9 hr %08lx\n", (unsigned long)hr);
        if (hr < 0)
            return fail("Reset");
        hr = ((PresentFn)dvt[15])(device, NULL, NULL, NULL, NULL);
        printf("Present hr %08lx\n", (unsigned long)hr);
        ((RelFn)dvt[2])(device);
        if (hr < 0)
            return fail("Present");
    }
    ((RelFn)vt[2])(d3d);
    printf("ok\n");
    return 0;
}
