/* Exercise backup selection and device callbacks without a graphics driver. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <string.h>

enum { OK, LOAD_ERROR, NO_EXPORT, NO_DEVICE };
typedef struct {
    const wchar_t *product, *description, *company, *original;
    int error;
} Wrapper;
static Wrapper files[3];
static Wrapper systemDll;
static int loaded, unloaded;
static const char* reported;
static const char* created[2];
static int calls;

static int slot(const wchar_t* path) {
    const wchar_t* name = wcsrchr(path, L'\\');
    if (!name) return -1;
    if (!wcscmp(name + 1, L"d3d8.MaxDynamics-backup.dll")) return 0;
    if (!wcscmp(name + 1, L"d3d8.MaxRagdolls-backup.dll")) return 1;
    if (!wcscmp(name + 1, L"d3d8.ragdolls-backup.dll")) return 2;
    return -1;
}

static DWORD attributes(const wchar_t* path) {
    int i = slot(path);
    return i >= 0 && files[i].product ? FILE_ATTRIBUTE_NORMAL : INVALID_FILE_ATTRIBUTES;
}
static BOOL query(const Wrapper* info, const wchar_t* key, void** out, UINT* length) {
    static WORD language[] = {0x400, 1200};
    const wchar_t* text = NULL;
    if (!wcscmp(key, L"\\VarFileInfo\\Translation")) {
        *out = language;
        *length = sizeof language;
        return TRUE;
    }
    if (!wcscmp(key, L"\\StringFileInfo\\040004b0\\ProductName")) text = info->product;
    if (!wcscmp(key, L"\\StringFileInfo\\040004b0\\FileDescription")) text = info->description;
    if (!wcscmp(key, L"\\StringFileInfo\\040004b0\\CompanyName")) text = info->company;
    if (!wcscmp(key, L"\\StringFileInfo\\040004b0\\OriginalFilename")) text = info->original;
    if (!text) return FALSE;
    *out = (void*)text;
    *length = (UINT)wcslen(text) + 1;
    return TRUE;
}
static HMODULE load(const wchar_t* path) {
    int i = slot(path);
    if (i < 0)
        return !wcscmp(wcsrchr(path, L'\\'), L"\\d3d8.dll") ? (HMODULE)&systemDll : NULL;
    loaded |= 1 << i;
    return files[i].error == LOAD_ERROR ? NULL : (HMODULE)&files[i];
}
static void* WINAPI create(UINT sdk) {
    if (calls < 2) created[calls++] = reported;
    return sdk == 220 ? &systemDll : NULL;
}
static void* WINAPI no_device(UINT sdk) {
    create(sdk);
    return NULL;
}
static FARPROC get_proc(HMODULE module, const char* name) {
    int error = ((Wrapper*)module)->error;
    if (error == NO_EXPORT || strcmp(name, "Direct3DCreate8")) return NULL;
    return error == NO_DEVICE ? (FARPROC)no_device : (FARPROC)create;
}

#define GetFileAttributesW attributes
#define GetFileVersionInfoSizeW(path, unused) sizeof(Wrapper)
#define GetFileVersionInfoW(path, handle, size, info) (memcpy(info, &files[slot(path)], size) != NULL)
#define VerQueryValueW query
#define LoadLibraryW load
#define FreeLibrary(module) (++unloaded)
#define GetProcAddress get_proc
void game_graphics(const char* backend) { reported = backend; }
#include "d3d8_proxy.c"
static int ready, logging, resets, frames, statDepth, woundPresents;
static void* bound;
void game_boot(void) {}
void game_log(const char* fmt, ...) {}
int game_wounds_ready(void) { return ready; }
void wounds_device(void* device) { bound = device; }
void wounds_reset(void) { ++resets; }
void wounds_present(void) { ++woundPresents; }
int config_log(void) { return logging; }
void stats_enter(int part) { if (part == STAT_PRESENT) ++statDepth; }
void stats_leave(void) { --statDepth; }
void stats_frame(void) { ++frames; }

static int check(const char* expected, int mask) {
    g_d3d = NULL;
    g_from = NULL;
    g_backend = "system";
    reported = NULL;
    loaded = unloaded = calls = 0;
    void* proxy = Direct3DCreate8(220);
    if (!proxy) return 0;
    HeapFree(GetProcessHeap(), 0, proxy);
    return loaded == mask && calls && created[calls - 1] && !strcmp(created[calls - 1], expected);
}
#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "wrapper test line %d: %s\n", __LINE__, #expr); return 1; \
} } while (0)

static HRESULT WINAPI create_device(void* self, UINT adapter, DWORD type, HWND window, DWORD flags,
                                    void* present, void** out) {
    *out = present;
    return present ? S_OK : E_FAIL;
}
static HRESULT WINAPI reset_a(void* device, void* params) {
    return params == device ? 100 + resets : E_FAIL;
}
static HRESULT WINAPI reset_b(void* device, void* params) {
    return params == device ? 200 + resets : E_FAIL;
}
static HRESULT WINAPI present_a(void* device, const void* src, const void* dst, HWND wnd, const void* dirty) {
    return src == device && statDepth == logging ? 10 : E_FAIL;
}
static HRESULT WINAPI present_b(void* device, const void* src, const void* dst, HWND wnd, const void* dirty) {
    return src == device && statDepth == logging ? 20 : E_FAIL;
}
static HRESULT attach(D3D8Proxy* proxy, void* device) {
    void* out = NULL;
    return p_CreateDevice(proxy, 0, 0, NULL, 0, device, &out);
}
static HRESULT reset(void*** device) {
    return ((DeviceResetFn)(*device)[14])(device, device);
}
static HRESULT present(void*** device) {
    return ((DevicePresentFn)(*device)[15])(device, device, NULL, NULL, NULL);
}
static int device_test(void) {
    static void *factory[16], *first[16], *second[16];
    void **real = factory, **a = first, **sibling = first, **b = second, **invalid = NULL;
    D3D8Proxy proxy = {NULL, &real};
    factory[15] = (void*)create_device;
    first[14] = (void*)reset_a;
    first[15] = (void*)present_a;
    second[14] = (void*)reset_b;
    second[15] = (void*)present_b;

    CHECK(attach(&proxy, &a) == S_OK && !bound);
    CHECK(reset(&a) == 100 && present(&a) == 10 && !frames);
    ready = 1;
    CHECK(attach(&proxy, &a) == S_OK && bound == &a);
    CHECK(reset(&a) == 101);
    CHECK(attach(&proxy, &sibling) == S_OK && bound == &sibling);
    CHECK(reset(&a) == 101 && reset(&sibling) == 102);
    CHECK(attach(&proxy, &b) == S_OK && bound == &b);
    CHECK(attach(&proxy, NULL) == E_FAIL && bound == &b);
    CHECK(reset(&a) == 102 && reset(&b) == 203);
    CHECK(present(&sibling) == 10 && !woundPresents);
    CHECK(present(&b) == 20 && woundPresents == 1 && !frames);
    logging = 1;
    CHECK(present(&a) == 10 && present(&b) == 20 && frames == 2 && !statDepth);
    CHECK(woundPresents == 2);
    CHECK(attach(&proxy, &invalid) == S_OK && !bound && reset(&b) == 203);
    CHECK(attach(&proxy, &a) == S_OK && bound == &a && reset(&a) == 104);
    /* A later overlay replaced only Present. Do not chain Reset to itself. */
    first[15] = (void*)present_b;
    CHECK(attach(&proxy, &a) == S_OK && !bound && reset(&a) == 104);
    CHECK(first[15] == (void*)present_b && present(&b) == 20);
    puts("D3D8 Reset, Present and device changes ok");
    return 0;
}

int main(void) {
    Wrapper official = { L"ReShade", L"d3d8to9", L"crosire", L"d3d8.dll" };
    Wrapper dg = { L"dgVoodoo 2" }, dx = { L"Direct3D", L"DXVK D3D8" };
    CHECK(check("system", 0));
    files[0] = official;
    CHECK(check("D3D8to9", 1));
    files[0].description = L"ReShade";
    CHECK(check("system", 0));
    files[0].description = L"d3d8to9 with ASI loader";
    CHECK(check("system", 0));
    files[0] = official;
    files[0].company = NULL;
    CHECK(check("system", 0));
    files[0] = official;
    files[0].original = L"d3d9.dll";
    CHECK(check("system", 0));
    files[0].product = L"MaxDynamics";
    files[0].original = L"d3d8.dll";
    files[2] = dx;
    CHECK(check("DXVK", 4));
    files[1] = dg;
    CHECK(check("dgVoodoo", 2));
    files[0] = official;
    CHECK(check("D3D8to9", 1));
    files[0].error = LOAD_ERROR;
    CHECK(check("dgVoodoo", 3));
    files[0].error = NO_EXPORT;
    CHECK(check("dgVoodoo", 3) && unloaded == 1);
    files[0].error = NO_DEVICE;
    CHECK(check("system", 1) && calls == 2 && !strcmp(created[0], "D3D8to9"));
    puts("D3D8 wrapper selection and fallback ok");
    return device_test();
}
