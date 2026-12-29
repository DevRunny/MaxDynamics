/* Shared by the two independent DLLs. Each module owns its own hook state. */
typedef void (__fastcall *ThisFn)(void* object, void* edx);

static unsigned char* g_base;

static int rd(const void* p, void* out, size_t n) {
    __try {
        memcpy(out, p, n);
        return 1;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

static unsigned char* rd_ptr(const void* object, int off) {
    unsigned v = 0;
    if (!object || !rd((const unsigned char*)object + off, &v, 4) || v < 0x10000u || v >= 0xFFFF0000u)
        return NULL;
    return (unsigned char*)(ULONG_PTR)v;
}

static void read_text(const char* s, char* out, int cap) {
    int i;
    out[0] = 0;
    if (!s)
        return;
    for (i = 0; i + 1 < cap; i++) {
        char c = 0;
        if (!rd(s + i, &c, 1) || c < 32 || c > 126)
            break;
        out[i] = c;
        out[i + 1] = 0;
    }
}

static void* find_sig(DWORD rva, const unsigned char* sig, size_t n) {
    unsigned char got[32];
    if (!g_base || n > sizeof got || !rd(g_base + rva, got, n) || memcmp(got, sig, n) != 0) {
        game_log("nothing known at %08X, a part of the mod is off", (unsigned)rva);
        return NULL;
    }
    return g_base + rva;
}

static int install_hook(void* target, void* detour, void** original) {
    return target && MH_CreateHook(target, detour, original) == MH_OK && MH_EnableHook(target) == MH_OK;
}
