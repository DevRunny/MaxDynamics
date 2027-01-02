/* Model the renderer's device changes and other overlays without a GPU. */
#include <stdio.h>
#include "asi.c"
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

void game_graphics(const char* backend) { (void)backend; }
#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "wrapper test line %d: %s\n", __LINE__, #expr); return 1; \
} } while (0)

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
static HRESULT reset(void*** device) {
    return ((DeviceResetFn)(*device)[14])(device, device);
}
static HRESULT present(void*** device) {
    return ((DevicePresentFn)(*device)[15])(device, device, NULL, NULL, NULL);
}
static int device_test(void) {
    static void *first[16], *second[16], *overlay[16];
    void **a = first, **sibling = first, **b = second, **invalid = NULL;
    first[14] = (void*)reset_a;
    first[15] = (void*)present_a;
    second[14] = (void*)reset_b;
    second[15] = (void*)present_b;

    bind_device(&a); CHECK(!bound);
    CHECK(reset(&a) == 100 && present(&a) == 10 && !frames);
    ready = 1;
    bind_device(&a); CHECK(bound == &a);
    CHECK(reset(&a) == 101);
    bind_device(&sibling); CHECK(bound == &sibling);
    CHECK(reset(&a) == 101 && reset(&sibling) == 102);
    bind_device(&b); CHECK(bound == &b);
    CHECK(reset(&a) == 102 && reset(&b) == 203);
    CHECK(present(&sibling) == 10 && !woundPresents);
    CHECK(present(&b) == 20 && woundPresents == 1 && !frames);
    logging = 1;
    CHECK(present(&a) == 10 && present(&b) == 20 && frames == 2 && !statDepth);
    CHECK(woundPresents == 2);
    bind_device(&invalid); CHECK(!bound && reset(&b) == 203);
    bind_device(&a); CHECK(bound == &a && reset(&a) == 104);
    memcpy(overlay, first, sizeof overlay);
    a = overlay;
    CHECK(reset(&a) == 105 && present(&a) == 10);
    a = first;
    /* A later overlay replaced only Present. Do not chain Reset to itself. */
    first[15] = (void*)present_b;
    bind_device(&a); CHECK(!bound && reset(&a) == 105);
    CHECK(first[15] == (void*)present_b && present(&b) == 20);
    bind_device(NULL);
    CHECK(!bound);
    puts("D3D8 Reset, Present and device changes ok");
    return 0;
}

/* Optional local integration test. Map the retail renderer as data, then
   pass a real D3D8 device through the same path as P_Driver::beginScene. */
static int retail_test(const wchar_t* renderer, const wchar_t* wrapper) {
    typedef void* (WINAPI *CreateFn)(UINT);
    typedef HRESULT (WINAPI *DevFn)(void*, UINT, DWORD, HWND, DWORD, void*, void**);
    typedef ULONG (WINAPI *RelFn)(void*);
    void* driver[0xd0 / sizeof(void*) + 1] = {0};
    DWORD pp[13] = {128, 128, 22, 1, 0, 1, 0, TRUE};
    wchar_t system[MAX_PATH];
    HMODULE d3d, image = LoadLibraryExW(renderer, NULL, DONT_RESOLVE_DLL_REFERENCES);
    CreateFn create;
    HWND window;
    void* api;
    void* device = NULL;
    void** vt;
    CHECK(image);
    driver[0] = (BYTE*)image + 0x63a7c;
    CHECK(known_driver(image, (void**)driver[0]));
    if (!wrapper) {
        CHECK(GetSystemDirectoryW(system, MAX_PATH) && !wcscat_s(system, MAX_PATH, L"\\d3d8.dll"));
        wrapper = system;
    }
    d3d = LoadLibraryW(wrapper);
    CHECK(d3d);
    create = (CreateFn)GetProcAddress(d3d, "Direct3DCreate8");
    CHECK(create && (api = create(220)) != NULL);
    window = CreateWindowW(L"STATIC",L"",WS_POPUP,0,0,128,128,NULL,NULL,GetModuleHandleW(NULL),NULL);
    CHECK(window);
    pp[6] = (DWORD)(UINT_PTR)window;
    CHECK(SUCCEEDED(((DevFn)(*(void***)api)[15])(api, 0, 1, window, 0x20, pp, &device)) && device);
    driver[0xd0 / sizeof(void*)] = device;
    ready = logging = 1;
    observe_device(driver);
    observe_device(driver);
    CHECK(g_supported && bound == device);
    vt = *(void***)device;
    CHECK(SUCCEEDED(((DeviceResetFn)vt[14])(device, pp)));
    CHECK(SUCCEEDED(((DevicePresentFn)vt[15])(device, NULL, NULL, NULL, NULL)));
    CHECK(resets == 1 && woundPresents == 1 && frames == 1);
    driver[0xd0 / sizeof(void*)] = NULL;
    observe_device(driver);
    CHECK(!bound);
    printf("Retail renderer layout, device, Reset and Present ok (%s)\n", active_backend());
    ((RelFn)vt[2])(device);
    ((RelFn)(*(void***)api)[2])(api);
    DestroyWindow(window);
    FreeLibrary(d3d);
    FreeLibrary(image);
    return 0;
}

int wmain(int argc, wchar_t** argv) {
    if (argc >= 2) return retail_test(argv[1], argc > 2 ? argv[2] : NULL);
    CHECK(!known_driver(NULL, NULL));
    return device_test();
}
