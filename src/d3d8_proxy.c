/* d3d8 proxy. Direct3D comes from the graphics wrapper whose d3d8.dll this one
   replaced, if there was one, otherwise from the system.
   MaxDynamics starts only inside maxpayne.exe. */

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <string.h>
#include "game.h"
#include "wounds.h"
#include "stats.h"
#include "config.h"

static const GUID kIidIUnknown = { 0x00000000, 0x0000, 0x0000, { 0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46 } };
static const GUID kIidIDirect3D8 = { 0x1dd9e8da, 0x1c77, 0x4d40, { 0xb0, 0xcf, 0x98, 0xfe, 0xfd, 0xff, 0x95, 0x12 } };

typedef struct D3D8Proxy {
    void** vtbl;
    void* real;
} D3D8Proxy;

static HMODULE g_d3d;          /* who does the drawing */
static const char* g_from;     /* its file name, for the log */
static const char* g_backend = "system";
static HINSTANCE g_self;
static void* g_vtbl[16];
static volatile LONG g_started;

/* Keep graphics wrappers installed by either previous generation working. */
static const struct { const wchar_t* file; const char* name; } kSaved[] = {
    { L"d3d8.MaxDynamics-backup.dll", "d3d8.MaxDynamics-backup.dll" },
    { L"d3d8.MaxRagdolls-backup.dll", "d3d8.MaxRagdolls-backup.dll" },
    { L"d3d8.ragdolls-backup.dll", "d3d8.ragdolls-backup.dll" },
};

static const wchar_t* version_text(void* info, const WORD* language, const wchar_t* field) {
    wchar_t key[80];
    wchar_t* value;
    UINT length;
    wsprintfW(key, L"\\StringFileInfo\\%04x%04x\\%s", language[0], language[1], field);
    if (!VerQueryValueW(info, key, (void**)&value, &length) || !length || !value || value[length - 1])
        return L"";
    return value;
}

/* crosire's d3d8to9 is labelled ReShade. ReShade alone also describes
   other DLLs, so require the wrapper's own description and original name. */
static const char* wrapper_type(void* info, const WORD* language) {
    const wchar_t* product = version_text(info, language, L"ProductName");
    const wchar_t* description = version_text(info, language, L"FileDescription");
    if (wcsstr(product, L"dgVoodoo") || wcsstr(description, L"dgVoodoo"))
        return "dgVoodoo";
    if (wcsstr(product, L"DXVK") || wcsstr(description, L"DXVK"))
        return "DXVK";
    if (!_wcsicmp(description, L"d3d8to9") && !_wcsicmp(product, L"ReShade") &&
        !_wcsicmp(version_text(info, language, L"CompanyName"), L"crosire") &&
        !_wcsicmp(version_text(info, language, L"OriginalFilename"), L"d3d8.dll"))
        return "D3D8to9";
    return NULL;
}

/* Check the version resource before loading code. Other d3d8 mods can
   install their own game hooks as soon as the DLL is loaded. */
static const char* identify_wrapper(const wchar_t* path) {
    DWORD unused = 0;
    DWORD size = GetFileVersionInfoSizeW(path, &unused);
    void* info;
    WORD* language;
    UINT length;
    const char* found = NULL;
    if (!size)
        return NULL;
    info = HeapAlloc(GetProcessHeap(), 0, size);
    if (!info)
        return NULL;
    if (GetFileVersionInfoW(path, 0, size, info)
        && VerQueryValueW(info, L"\\VarFileInfo\\Translation", (void**)&language, &length) && length >= 4) {
        for (UINT i = 0; i < length / 4 && !found; i++)
            found = wrapper_type(info, language + i * 2);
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
        const char* backend;
        wcscpy_s(name + 1, MAX_PATH - (name + 1 - path), kSaved[i].file);
        if (GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES)
            continue;
        backend = identify_wrapper(path);
        if (!backend) {
            game_log("graphics: skipping %s (unrecognized wrapper)", kSaved[i].name);
            continue;
        }
        game_log("graphics: loading %s (%s)", kSaved[i].name, backend);
        found = LoadLibraryW(path);
        if (!found) {
            game_log("graphics: %s failed to load, error %lu", kSaved[i].name, GetLastError());
            continue;
        }
        if (!GetProcAddress(found, "Direct3DCreate8")) {
            game_log("graphics: %s has no Direct3DCreate8", kSaved[i].name);
            FreeLibrary(found);
            continue;
        }
        g_from = kSaved[i].name;
        g_backend = backend;
        return found;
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
        if (!g_d3d)
            game_log("graphics: system d3d8.dll failed to load, error %lu", GetLastError());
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

typedef HRESULT (WINAPI *DevicePresentFn)(void*, const void*, const void*, HWND, const void*);
typedef HRESULT (WINAPI *DeviceResetFn)(void*, void*);

/* A wrapper can return several device implementations. Their vtables
   stay patched while the game runs, so keep each pair of originals. */
typedef struct DeviceHooks {
    void** table;
    DeviceResetFn reset;
    DevicePresentFn present;
} DeviceHooks;
static DeviceHooks g_device_hooks[8];
static unsigned g_device_tables;
static void* g_body_device;

static DeviceHooks* device_hooks(void** table) {
    for (unsigned i = 0; i < g_device_tables; ++i)
        if (g_device_hooks[i].table == table)
            return &g_device_hooks[i];
    return NULL;
}

static HRESULT WINAPI p_DeviceReset(void* device, void* params) {
    DeviceHooks* hooks = device_hooks(*(void***)device);
    if (!hooks) return E_FAIL;
    if (device == g_body_device)
        wounds_reset();
    return hooks->reset(device, params);
}

static HRESULT WINAPI p_DevicePresent(void* device, const void* src, const void* dst, HWND wnd, const void* dirty) {
    HRESULT hr;
    DeviceHooks* hooks = device_hooks(*(void***)device);
    if (!hooks) return E_FAIL;
    if (device == g_body_device)
        wounds_present();
    if (!config_log())
        return hooks->present(device, src, dst, wnd, dirty);
    stats_enter(STAT_PRESENT);
    hr = hooks->present(device, src, dst, wnd, dirty);
    stats_leave();
    stats_frame();
    return hr;
}

static int hook_present(void* device) {
    void** vt = *(void***)device;
    DeviceHooks* hooks;
    DWORD old = 0;
    if (!vt || !vt[14] || !vt[15])
        return 0;
    hooks = device_hooks(vt);
    if (hooks)
        return vt[14] == (void*)p_DeviceReset && vt[15] == (void*)p_DevicePresent;
    /* Never save our own callback as the original on a copied table. */
    if (vt[14] == (void*)p_DeviceReset || vt[15] == (void*)p_DevicePresent ||
        g_device_tables == sizeof g_device_hooks / sizeof g_device_hooks[0])
        return 0;
    if (!VirtualProtect(&vt[14], 2 * sizeof(void*), PAGE_EXECUTE_READWRITE, &old))
        return 0;
    hooks = &g_device_hooks[g_device_tables];
    hooks->table = vt;
    hooks->reset = (DeviceResetFn)vt[14];
    hooks->present = (DevicePresentFn)vt[15];
    ++g_device_tables;
    vt[14] = (void*)p_DeviceReset;
    vt[15] = (void*)p_DevicePresent;
    VirtualProtect(&vt[14], 2 * sizeof(void*), old, &old);
    return 1;
}

static void boot_once(void) {
    if (InterlockedCompareExchange(&g_started, 1, 0) != 0)
        return;
    game_boot();
}

static HRESULT WINAPI p_CreateDevice(D3D8Proxy* self, UINT adapter, DWORD devtype, HWND window, DWORD flags, void* present, void** device) {
    typedef HRESULT (WINAPI *Fn)(void*, UINT, DWORD, HWND, DWORD, void*, void**);
    HRESULT hr = ((Fn)real_vt(self)[15])(self->real, adapter, devtype, window, flags, present, device);
    if (hr >= 0)
        boot_once();
    if (hr >= 0 && device && *device) {
        int hooked = hook_present(*device);
        if (!hooked)
            game_log("graphics: device hooks unavailable, skipping Wounds");
        if (game_wounds_ready()) {
            g_body_device = hooked ? *device : NULL;
            wounds_device(g_body_device);
        }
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
    game_graphics(g_backend);
    real = create_from(g_d3d, sdk);
    if (!real && strcmp(g_from, "system") != 0) {
        game_log("graphics: %s gave no Direct3D", g_from);
        g_from = g_backend = "system";
        game_graphics(g_backend);
        g_d3d = system_d3d();
        real = g_d3d ? create_from(g_d3d, sdk) : NULL;
    }
    if (!real) {
        game_log("graphics: system Direct3DCreate8 failed, SDK %u", sdk);
        return NULL;
    }
    if (!strcmp(g_from, "system"))
        game_log("graphics: system");
    else
        game_log("graphics: %s (%s)", g_from, g_backend);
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
