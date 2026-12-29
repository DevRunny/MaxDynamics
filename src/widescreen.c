/* Optional companion for MaxDynamics. Also a standalone Direct3D 8 proxy
   when installed as d3d8.dll. No physics, menu settings or game INI. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <intrin.h>
#include <math.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include "wide_api.h"
#include "MinHook.h"

static WideLog g_host_log;

void game_log(const char* fmt, ...) {
    if (!g_host_log) return;
    char line[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    g_host_log("%s", line);
}

#include "game_common.inl"
#include "widescreen.inl"

typedef HRESULT (WINAPI *DeviceResetFn)(void*, void*);
static DeviceResetFn g_real_reset;

/* Read the full view only at creation/reset. During rendering the game
   also uses partial viewports for portals, menus and other passes. */
static void device_size(void* device, const void* present) {
    typedef HRESULT (WINAPI *GetViewportFn)(void*, void*);
    struct { DWORD x, y, width, height; float minZ, maxZ; } view;
    const UINT* size = (const UINT*)present;
    if (size && size[0] && size[1]) {
        wide_backbuffer(size[0], size[1]);
    } else if (device && SUCCEEDED(((GetViewportFn)(*(void***)device)[41])(device, &view))) {
        wide_backbuffer(view.width, view.height);
    }
}

static HRESULT WINAPI p_DeviceReset(void* device, void* present) {
    HRESULT hr = g_real_reset(device, present);
    if (SUCCEEDED(hr))
        device_size(device, present);
    return hr;
}

static void wide_watch_reset(void* device) {
    void** vt = *(void***)device;
    DWORD old;
    if (!vt || !vt[14] || g_real_reset || vt[14] == (void*)p_DeviceReset)
        return;
    if (!VirtualProtect(&vt[14], sizeof(void*), PAGE_EXECUTE_READWRITE, &old))
        return;
    g_real_reset = (DeviceResetFn)vt[14];
    vt[14] = (void*)p_DeviceReset;
    VirtualProtect(&vt[14], sizeof(void*), old, &old);
}

void WINAPI MaxDynamicsWidescreenV1(void* device, const void* present, WideLog log) {
    if (!device || !wide_game() || external_widescreen() || !GetModuleHandleW(L"e2mfc.dll"))
        return;
    if (!g_base) {
        HMODULE self;
        /* Our callbacks must outlive the renderer. */
        if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                (LPCWSTR)MaxDynamicsWidescreenV1, &self) || MH_Initialize() != MH_OK)
            return;
        g_base = (unsigned char*)GetModuleHandleW(NULL);
        g_host_log = log;
    }
    device_size(device, present);
    wide_watch_reset(device);
}
