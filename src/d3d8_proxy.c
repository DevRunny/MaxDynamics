/* d3d8 proxy. Direct3D comes from the graphics wrapper whose d3d8.dll this one
   replaced, if there was one, otherwise from the system.
   MaxDynamics starts only inside maxpayne.exe. */

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <string.h>
#include "wide_api.h"
#ifdef WIDESCREEN_FIX
void game_log(const char* fmt, ...);
#else
#include "game.h"
#include "stats.h"
#include "config.h"
#endif

static const GUID kIidIUnknown = { 0x00000000, 0x0000, 0x0000, { 0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46 } };
static const GUID kIidIDirect3D8 = { 0x1dd9e8da, 0x1c77, 0x4d40, { 0xb0, 0xcf, 0x98, 0xfe, 0xfd, 0xff, 0x95, 0x12 } };

typedef struct D3D8Proxy {
    void** vtbl;
    void* real;
} D3D8Proxy;

static HMODULE g_d3d;          /* who does the drawing */
static const char* g_from;     /* its file name, for the log */
static HINSTANCE g_self;
static void* g_vtbl[16];

/* Keep graphics wrappers installed by either previous generation working. */
static const struct { const wchar_t* file; const char* name; } kSaved[] = {
    { L"d3d8.MaxDynamics-backup.dll", "d3d8.MaxDynamics-backup.dll" },
    { L"d3d8.MaxRagdolls-backup.dll", "d3d8.MaxRagdolls-backup.dll" },
    { L"d3d8.ragdolls-backup.dll", "d3d8.ragdolls-backup.dll" },
};

/* Only wrappers that draw are chained. Another mod that also comes as d3d8.dll
   would hook the same game, so it stays unused. */
static int matches_product(const wchar_t* path, int widescreen) {
    static const wchar_t* const kKeys[] = { L"ProductName", L"FileDescription" };
    DWORD unused = 0;
    DWORD size = GetFileVersionInfoSizeW(path, &unused);
    void* info;
    WORD* language;
    UINT length;
    int found = 0, i;
    if (!size)
        return 0;
    info = HeapAlloc(GetProcessHeap(), 0, size);
    if (!info)
        return 0;
    if (GetFileVersionInfoW(path, 0, size, info)
        && VerQueryValueW(info, L"\\VarFileInfo\\Translation", (void**)&language, &length) && length >= 4) {
        for (i = 0; i < (widescreen ? 1 : 2) && !found; i++) {
            wchar_t key[80];
            wchar_t* value;
            wsprintfW(key, L"\\StringFileInfo\\%04x%04x\\%s", language[0], language[1], kKeys[i]);
            if (VerQueryValueW(info, key, (void**)&value, &length) && length)
                found = widescreen ? !wcscmp(value, L"MaxDynamics Widescreen Fix") :
                    wcsstr(value, L"dgVoodoo") != NULL || wcsstr(value, L"DXVK") != NULL;
        }
    }
    HeapFree(GetProcessHeap(), 0, info);
    return found;
}

static HMODULE system_d3d(void) {
    wchar_t path[MAX_PATH];
    UINT n = GetSystemDirectoryW(path, MAX_PATH);
    if (n == 0 || n >= MAX_PATH - 10)
        return NULL;
    wcscat_s(path, MAX_PATH, L"\\d3d8.dll");
    return LoadLibraryW(path);
}

static HMODULE saved_wrapper(void) {
    wchar_t path[MAX_PATH];
    wchar_t* name;
    DWORD n = GetModuleFileNameW(g_self, path, MAX_PATH);
    int i;
    if (n == 0 || n >= MAX_PATH)
        return NULL;
    name = wcsrchr(path, L'\\');
    if (!name || name - path > MAX_PATH - 40)
        return NULL;
    for (i = 0; i < (int)(sizeof kSaved / sizeof kSaved[0]); i++) {
        HMODULE found;
        wcscpy_s(name + 1, MAX_PATH - (name + 1 - path), kSaved[i].file);
        if (!matches_product(path, 0))
            continue;
        found = LoadLibraryW(path);
        if (found) {
            g_from = kSaved[i].name;
            return found;
        }
    }
    return NULL;
}

static int load_d3d(void) {
    if (g_d3d)
        return 1;
    g_d3d = saved_wrapper();
    if (!g_d3d) {
        g_d3d = system_d3d();
        g_from = "system";
    }
    return g_d3d != NULL;
}

static void* create_from(HMODULE library, UINT sdk) {
    typedef void* (WINAPI *Fn)(UINT);
    Fn fn = (Fn)GetProcAddress(library, "Direct3DCreate8");
    return fn ? fn(sdk) : NULL;
}

static void** real_vt(D3D8Proxy* self) {
    return *(void***)self->real;
}

static HRESULT WINAPI p_QueryInterface(D3D8Proxy* self, const GUID* iid, void** out) {
    typedef HRESULT (WINAPI *Fn)(void*, const GUID*, void**);
    typedef ULONG (WINAPI *RelFn)(void*);
    Fn fn = (Fn)real_vt(self)[0];
    HRESULT hr = fn(self->real, iid, out);
    if (hr < 0 || !out || !*out || !iid)
        return hr;
    if (IsEqualGUID(iid, &kIidIUnknown) || IsEqualGUID(iid, &kIidIDirect3D8)) {
        RelFn release = (RelFn)(*(void***)(*out))[2];
        release(*out);
        *out = self;
        ((ULONG (WINAPI*)(D3D8Proxy*))g_vtbl[1])(self);
    }
    return hr;
}

static ULONG WINAPI p_AddRef(D3D8Proxy* self) {
    typedef ULONG (WINAPI *Fn)(void*);
    return ((Fn)real_vt(self)[1])(self->real);
}

static ULONG WINAPI p_Release(D3D8Proxy* self) {
    typedef ULONG (WINAPI *Fn)(void*);
    ULONG left = ((Fn)real_vt(self)[2])(self->real);
    if (left == 0)
        HeapFree(GetProcessHeap(), 0, self);
    return left;
}

static HRESULT WINAPI p_RegisterSoftwareDevice(D3D8Proxy* self, void* init_fn) {
    typedef HRESULT (WINAPI *Fn)(void*, void*);
    return ((Fn)real_vt(self)[3])(self->real, init_fn);
}

static UINT WINAPI p_GetAdapterCount(D3D8Proxy* self) {
    typedef UINT (WINAPI *Fn)(void*);
    return ((Fn)real_vt(self)[4])(self->real);
}

static HRESULT WINAPI p_GetAdapterIdentifier(D3D8Proxy* self, UINT adapter, DWORD flags, void* id) {
    typedef HRESULT (WINAPI *Fn)(void*, UINT, DWORD, void*);
    return ((Fn)real_vt(self)[5])(self->real, adapter, flags, id);
}

static UINT WINAPI p_GetAdapterModeCount(D3D8Proxy* self, UINT adapter) {
    typedef UINT (WINAPI *Fn)(void*, UINT);
    return ((Fn)real_vt(self)[6])(self->real, adapter);
}

static HRESULT WINAPI p_EnumAdapterModes(D3D8Proxy* self, UINT adapter, UINT mode, void* out) {
    typedef HRESULT (WINAPI *Fn)(void*, UINT, UINT, void*);
    return ((Fn)real_vt(self)[7])(self->real, adapter, mode, out);
}

static HRESULT WINAPI p_GetAdapterDisplayMode(D3D8Proxy* self, UINT adapter, void* mode) {
    typedef HRESULT (WINAPI *Fn)(void*, UINT, void*);
    return ((Fn)real_vt(self)[8])(self->real, adapter, mode);
}

static HRESULT WINAPI p_CheckDeviceType(D3D8Proxy* self, UINT adapter, DWORD devtype, DWORD display, DWORD back, BOOL windowed) {
    typedef HRESULT (WINAPI *Fn)(void*, UINT, DWORD, DWORD, DWORD, BOOL);
    return ((Fn)real_vt(self)[9])(self->real, adapter, devtype, display, back, windowed);
}

static HRESULT WINAPI p_CheckDeviceFormat(D3D8Proxy* self, UINT adapter, DWORD devtype, DWORD adapter_fmt, DWORD usage, DWORD rtype, DWORD check) {
    typedef HRESULT (WINAPI *Fn)(void*, UINT, DWORD, DWORD, DWORD, DWORD, DWORD);
    return ((Fn)real_vt(self)[10])(self->real, adapter, devtype, adapter_fmt, usage, rtype, check);
}

static HRESULT WINAPI p_CheckDeviceMultiSampleType(D3D8Proxy* self, UINT adapter, DWORD devtype, DWORD format, BOOL windowed, DWORD samples) {
    typedef HRESULT (WINAPI *Fn)(void*, UINT, DWORD, DWORD, BOOL, DWORD);
    return ((Fn)real_vt(self)[11])(self->real, adapter, devtype, format, windowed, samples);
}

static HRESULT WINAPI p_CheckDepthStencilMatch(D3D8Proxy* self, UINT adapter, DWORD devtype, DWORD adapter_fmt, DWORD target, DWORD depth) {
    typedef HRESULT (WINAPI *Fn)(void*, UINT, DWORD, DWORD, DWORD, DWORD);
    return ((Fn)real_vt(self)[12])(self->real, adapter, devtype, adapter_fmt, target, depth);
}

static HRESULT WINAPI p_GetDeviceCaps(D3D8Proxy* self, UINT adapter, DWORD devtype, void* caps) {
    typedef HRESULT (WINAPI *Fn)(void*, UINT, DWORD, void*);
    return ((Fn)real_vt(self)[13])(self->real, adapter, devtype, caps);
}

static HMONITOR WINAPI p_GetAdapterMonitor(D3D8Proxy* self, UINT adapter) {
    typedef HMONITOR (WINAPI *Fn)(void*, UINT);
    return ((Fn)real_vt(self)[14])(self->real, adapter);
}

#ifndef WIDESCREEN_FIX
static WideAttach g_wide_attach;

/* Only the named companion next to this proxy is eligible. A different
   mod may use the same filename. Check its resources before loading it. */
static void load_companion(void) {
    static const wchar_t file[] = L"WidescreenFix.dll";
    wchar_t path[MAX_PATH];
    if (!wide_game() || external_widescreen())
        return;
    DWORD len = GetModuleFileNameW(g_self, path, MAX_PATH);
    if (!len || len >= MAX_PATH) return;
    wchar_t* name = wcsrchr(path, L'\\');
    if (!name || name + 1 - path + sizeof file / sizeof file[0] > MAX_PATH) return;
    memcpy(name + 1, file, sizeof file);
    if (!matches_product(path, 1)) return;
    HMODULE companion = LoadLibraryW(path);
    if (companion) {
        g_wide_attach = (WideAttach)GetProcAddress(companion, "MaxDynamicsWidescreenV1");
        if (!g_wide_attach) FreeLibrary(companion);
    }
    game_log("graphics: WidescreenFix.dll %s", g_wide_attach ? "loaded" : "unavailable");
}

typedef HRESULT (WINAPI *DevicePresentFn)(void*, const void*, const void*, HWND, const void*);
static DevicePresentFn g_real_present;

static HRESULT WINAPI p_DevicePresent(void* device, const void* src, const void* dst, HWND wnd, const void* dirty) {
    HRESULT hr;
    if (!config_log())
        return g_real_present(device, src, dst, wnd, dirty);
    stats_enter(STAT_PRESENT);
    hr = g_real_present(device, src, dst, wnd, dirty);
    stats_leave();
    stats_frame();
    return hr;
}

static void hook_present(void* device) {
    void** vt;
    DWORD old = 0;
    if (!device)
        return;
    vt = *(void***)device;
    if (!vt || vt[15] == (void*)p_DevicePresent)
        return;
    if (!VirtualProtect(&vt[15], sizeof(void*), PAGE_EXECUTE_READWRITE, &old))
        return;
    g_real_present = (DevicePresentFn)vt[15];
    vt[15] = (void*)p_DevicePresent;
    VirtualProtect(&vt[15], sizeof(void*), old, &old);
}
#endif

static void boot_once(void) {
#ifndef WIDESCREEN_FIX
    static volatile LONG g_started;
    if (InterlockedCompareExchange(&g_started, 1, 0) != 0)
        return;
    game_boot();
    load_companion();
#endif
}

static HRESULT WINAPI p_CreateDevice(D3D8Proxy* self, UINT adapter, DWORD devtype, HWND window, DWORD flags, void* present, void** device) {
    typedef HRESULT (WINAPI *Fn)(void*, UINT, DWORD, HWND, DWORD, void*, void**);
    HRESULT hr = ((Fn)real_vt(self)[15])(self->real, adapter, devtype, window, flags, present, device);
    if (hr >= 0)
        boot_once();
    if (hr >= 0 && device && *device) {
#ifdef WIDESCREEN_FIX
        MaxDynamicsWidescreenV1(*device, present, NULL);
#else
        if (g_wide_attach)
            g_wide_attach(*device, present, game_log);
        hook_present(*device);
#endif
    }
    return hr;
}

static void init_vtbl(void) {
    if (g_vtbl[0])
        return;
    g_vtbl[0] = (void*)p_QueryInterface;
    g_vtbl[1] = (void*)p_AddRef;
    g_vtbl[2] = (void*)p_Release;
    g_vtbl[3] = (void*)p_RegisterSoftwareDevice;
    g_vtbl[4] = (void*)p_GetAdapterCount;
    g_vtbl[5] = (void*)p_GetAdapterIdentifier;
    g_vtbl[6] = (void*)p_GetAdapterModeCount;
    g_vtbl[7] = (void*)p_EnumAdapterModes;
    g_vtbl[8] = (void*)p_GetAdapterDisplayMode;
    g_vtbl[9] = (void*)p_CheckDeviceType;
    g_vtbl[10] = (void*)p_CheckDeviceFormat;
    g_vtbl[11] = (void*)p_CheckDeviceMultiSampleType;
    g_vtbl[12] = (void*)p_CheckDepthStencilMatch;
    g_vtbl[13] = (void*)p_GetDeviceCaps;
    g_vtbl[14] = (void*)p_GetAdapterMonitor;
    g_vtbl[15] = (void*)p_CreateDevice;
}

void* WINAPI Direct3DCreate8(UINT sdk) {
    typedef ULONG (WINAPI *RelFn)(void*);
    void* real;
    D3D8Proxy* proxy;
    boot_once();
    if (!load_d3d())
        return NULL;
    real = create_from(g_d3d, sdk);
    if (!real && strcmp(g_from, "system") != 0) {
        game_log("graphics: %s gave no Direct3D", g_from);
        g_d3d = system_d3d();
        g_from = "system";
        real = g_d3d ? create_from(g_d3d, sdk) : NULL;
    }
    game_log("graphics: %s", g_from);
    if (!real)
        return NULL;
    init_vtbl();
    proxy = (D3D8Proxy*)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof *proxy);
    if (!proxy) {
        RelFn release = (RelFn)(*(void***)real)[2];
        release(real);
        return NULL;
    }
    proxy->vtbl = g_vtbl;
    proxy->real = real;
    return proxy;
}

void WINAPI DebugSetMute(void) {
    typedef void (WINAPI *Fn)(void);
    Fn fn;
    if (!load_d3d())
        return;
    fn = (Fn)GetProcAddress(g_d3d, "DebugSetMute");
    if (fn)
        fn();
}

int WINAPI Direct3D8EnableMaximizedWindowedModeShim(int enable) {
    typedef int (WINAPI *Fn)(int);
    Fn fn;
    if (!load_d3d())
        return 0;
    fn = (Fn)GetProcAddress(g_d3d, "Direct3D8EnableMaximizedWindowedModeShim");
    return fn ? fn(enable) : 0;
}

HRESULT WINAPI ValidatePixelShader(const DWORD* shader, const void* caps, BOOL return_errors, char** errors) {
    typedef HRESULT (WINAPI *Fn)(const DWORD*, const void*, BOOL, char**);
    Fn fn;
    if (!load_d3d())
        return E_FAIL;
    fn = (Fn)GetProcAddress(g_d3d, "ValidatePixelShader");
    return fn ? fn(shader, caps, return_errors, errors) : E_FAIL;
}

HRESULT WINAPI ValidateVertexShader(const DWORD* shader, const DWORD* decl, const void* caps, BOOL return_errors, char** errors) {
    typedef HRESULT (WINAPI *Fn)(const DWORD*, const DWORD*, const void*, BOOL, char**);
    Fn fn;
    if (!load_d3d())
        return E_FAIL;
    fn = (Fn)GetProcAddress(g_d3d, "ValidateVertexShader");
    return fn ? fn(shader, decl, caps, return_errors, errors) : E_FAIL;
}

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID reserved) {
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH)
        g_self = inst;
    return TRUE;
}
