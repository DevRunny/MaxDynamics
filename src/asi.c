/* Win32 ASI entry point. The game chooses and loads its own D3D8 library.
   Install the mod on the game thread once the renderer is present. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <string.h>
#include "MinHook.h"
#include "game.h"
#include "wounds.h"
#include "stats.h"
#include "config.h"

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
    if (!_wcsicmp(product, L"MaxDynamics") || !_wcsicmp(product, L"MaxRagdolls"))
        return "legacy";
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

/* Read version resources only. The game owns DLL selection and loading. */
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
static void* g_bound_device;
static DeviceHooks* g_bound_hooks;

static DeviceHooks* device_hooks(void** table) {
    for (unsigned i = 0; i < g_device_tables; ++i)
        if (g_device_hooks[i].table == table)
            return &g_device_hooks[i];
    return NULL;
}

/* An overlay may install a private copy of the table after us. Its saved
   callbacks still need to reach the original methods for this device. */
static DeviceHooks* original_methods(void* device) {
    if (device == g_bound_device) return g_bound_hooks;
    return device_hooks(*(void***)device);
}

static HRESULT WINAPI p_DeviceReset(void* device, void* params) {
    DeviceHooks* hooks = original_methods(device);
    if (!hooks) return E_FAIL;
    if (device == g_body_device)
        wounds_reset();
    return hooks->reset(device, params);
}

static HRESULT WINAPI p_DevicePresent(void* device, const void* src, const void* dst, HWND wnd, const void* dirty) {
    HRESULT hr;
    DeviceHooks* hooks = original_methods(device);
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
    if (!VirtualProtect(&vt[14], 2 * sizeof(void*), PAGE_READWRITE, &old))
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

static void bind_device(void* device) {
    int hooked = device && hook_present(device);
    if (hooked) {
        g_bound_hooks = device_hooks(*(void***)device);
        g_bound_device = device;
    }
    if (device && !hooked)
        game_log("graphics: device callbacks unavailable, skipping Wounds");
    if (game_wounds_ready()) {
        g_body_device = hooked ? device : NULL;
        wounds_device(g_body_device);
    }
}

/* In 1.05, DRV_beginScene reads [esi+0xd0] for TestCooperativeLevel.
   Verify the class and the instruction before trusting that private field.
   The device itself can belong to any D3D8 wrapper. */
static int known_driver(HMODULE driver, void** table) {
    static const BYTE readDevice[] = {0x8b, 0x86, 0xd0, 0, 0, 0, 0x8b, 0x08};
    BYTE* begin;
    if (!driver || !table) return 0;
    begin = (BYTE*)GetProcAddress(driver, "?DRV_beginScene@P_D3D@@UAEXXZ");
    if (!begin || table[12] != begin || !table[14] ||
        table[14] != (void*)GetProcAddress(driver, "?DRV_init@P_D3D@@UAEXHPBVP_HWAccelerationLevel@P_Driver@@@Z"))
        return 0;
    if (*begin == 0xe9) begin += 5 + *(const LONG*)(begin + 1);
    return begin == (BYTE*)driver + 0x28340 &&
        !memcmp(begin + 31, readDevice, sizeof readDevice);
}

static const char* active_backend(void) {
    wchar_t path[MAX_PATH], sys[MAX_PATH];
    HMODULE d3d = GetModuleHandleW(L"d3d8.dll");
    DWORD len;
    const char* name;
    if (!d3d) return NULL;
    len = GetModuleFileNameW(d3d, path, MAX_PATH);
    if (!len || len >= MAX_PATH) return "unknown";
    len = GetSystemDirectoryW(sys, MAX_PATH);
    if (len && len + 10 < MAX_PATH && !wcscat_s(sys, MAX_PATH, L"\\d3d8.dll") && !_wcsicmp(path, sys))
        return "system";
    len = GetSystemWow64DirectoryW(sys, MAX_PATH);
    if (len && len + 10 < MAX_PATH && !wcscat_s(sys, MAX_PATH, L"\\d3d8.dll") && !_wcsicmp(path, sys))
        return "system";
    name = identify_wrapper(path);
    return name ? name : "custom d3d8.dll";
}

typedef void (__fastcall *DriverInitFn)(void*, void*, const void*);
typedef void (__fastcall *BeginSceneFn)(void*, void*);
static DriverInitFn g_init;
static BeginSceneFn g_begin;
static volatile LONG g_initialized, g_started;
static void** g_checked;
static int g_supported;
static void* g_seen_device;

static void start_game(void) {
    if (InterlockedCompareExchange(&g_started, 1, 0) != 0) return;
    game_graphics(active_backend());
    game_boot();
    game_log("ASI: MaxDynamics.asi, driver init %d, scene %d", !!g_init, !!g_begin);
}

static void __fastcall driver_init(void* self, void* edx, const void* level) {
    start_game();
    g_checked = NULL;
    g_seen_device = NULL;
    g_init(self, edx, level);
}

static void observe_device(void* self) {
    void* device = NULL;
    __try {
        void** table = *(void***)self;
        if (table != g_checked) {
            const char* backend = active_backend();
            g_checked = table;
            g_supported = known_driver(GetModuleHandleW(L"e2_d3d8_driver_mfc.dll"), table);
            game_graphics(backend);
            game_log("graphics: %s, D3D8 driver layout %s",
                     backend ? backend : "unknown", g_supported ? "ready" : "unsupported");
        }
        if (table && g_supported) {
            device = *(void**)((BYTE*)self + 0xd0);
            if (device && device == g_seen_device) return;
            if (device) {
                void** vt = *(void***)device;
                if (!vt || !vt[0] || !vt[2] || !vt[3] || !vt[14] || !vt[15]) device = NULL;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_supported = 0;
        device = NULL;
    }
    if (device != g_seen_device || (!device && g_body_device)) {
        g_seen_device = device;
        bind_device(device);
    }
}

static void __fastcall begin_scene(void* self, void* edx) {
    if (!g_started) start_game(); /* Also handles ASI loaders started after init. */
    observe_device(self);
    g_begin(self, edx);
}

static void install_driver_hook(HMODULE e2, const char* name, void* callback, void** original) {
    void* target = (void*)GetProcAddress(e2, name);
    if (target && MH_CreateHook(target, callback, original) == MH_OK &&
        MH_EnableHook(target) != MH_OK) {
        MH_RemoveHook(target);
        *original = NULL;
    }
}

/* Ultimate ASI Loader calls this export after loading the plugin. No engine
   work or thread creation in DllMain. Keep callbacks alive until process exit. */
void __cdecl InitializeASI(void) {
    wchar_t path[MAX_PATH], key[64];
    wchar_t* name;
    const char* local;
    HMODULE e2, self;
    HANDLE instance;
    DWORD len = GetModuleFileNameW(NULL, path, MAX_PATH);
    if (!len || len >= MAX_PATH) return;
    name = wcsrchr(path, L'\\');
    if (!name || _wcsicmp(name + 1, L"maxpayne.exe")) return;
    e2 = GetModuleHandleW(L"e2mfc.dll");
    if (!e2 || InterlockedCompareExchange(&g_initialized, 1, 0)) return;

    /* Old MaxDynamics installs its own engine hooks on Direct3DCreate8.
       Do not run both generations when a user extracts over an old copy. */
    wcscpy_s(name + 1, MAX_PATH - (name + 1 - path), L"d3d8.dll");
    local = identify_wrapper(path);
    if (local && !strcmp(local, "legacy")) {
        OutputDebugStringW(L"MaxDynamics.asi skipped: remove the previous MaxDynamics d3d8.dll first.\n");
        return;
    }
    wsprintfW(key, L"Local\\MaxDynamics.ASI.%lu", GetCurrentProcessId());
    instance = CreateEventW(NULL, TRUE, FALSE, key);
    if (!instance) return;
    if (GetLastError() == ERROR_ALREADY_EXISTS ||
        !GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                            (LPCWSTR)InitializeASI, &self) || MH_Initialize() != MH_OK) {
        CloseHandle(instance);
        return;
    }
    install_driver_hook(e2, "?init@P_Driver@@QAEXPBVP_HWAccelerationLevel@1@@Z",
                        (void*)driver_init, (void**)&g_init);
    install_driver_hook(e2, "?beginScene@P_Driver@@QAEXXZ", (void*)begin_scene, (void**)&g_begin);
    if (!g_init && !g_begin) CloseHandle(instance);
}
