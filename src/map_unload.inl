/* 1.05 uses the same invalidation routine for device resets and destruction.
   Only P_Map::destruct discards the restored G_Image immediately. Follow the
   existing no-readback branch in that case, keeping both driver callbacks,
   the DriverMap destructor and the engine's memory and FPU scopes intact. */
static void *g_unload_original, *g_unload_release;
static const void *g_unload_caller, *g_unload_driver_slot, *g_unload_readback;
static unsigned g_unload_count, g_unload_native;
static ULONGLONG g_unload_bytes;

static void map_unload_reset(void) {
    g_unload_count = g_unload_native = 0;
    g_unload_bytes = 0;
}

static void map_unload_report(void) {
    game_log("load #%u unload readbacks_skipped=%u bytes_saved=%llu native=%u",
        g_load_trace.serial, g_unload_count, g_unload_bytes, g_unload_native);
}

static int __stdcall map_discard_readback(const BYTE* map, const void* caller) {
    TransferImage color;
    unsigned size[2];
    if (!texture_active() || !caller || caller != g_unload_caller) return 0;
    BYTE* driver = rd_ptr(g_unload_driver_slot, 0);
    if (!map || !g_unload_readback || rd_ptr(rd_ptr(driver, 0), 0x90) != g_unload_readback ||
        !rd(map + 0x2c, &color, sizeof color) || color.live || color.pixels || color.aux ||
        color.bitmap || color.dds || !rd(map + 0x74, size, sizeof size) ||
        !size[0] || !size[1] || size[0] > 8192 || size[1] > 8192) {
        ++g_unload_native;
        return 0;
    }
    ++g_unload_count;
    g_unload_bytes += (ULONGLONG)size[0] * size[1] * 4;
    return 1;
}

/* ESI holds P_Map, EBP belongs to the invalidation routine. Its original
   type and driver-format checks have already passed at this point. */
__declspec(naked) static void map_readback_detour(void) {
    __asm {
        pushfd
        pushad
        push dword ptr [ebp+4]
        push esi
        call map_discard_readback
        test eax, eax
        jz restore_image
        popad
        popfd
        jmp dword ptr [g_unload_release]
    restore_image:
        popad
        popfd
        jmp dword ptr [g_unload_original]
    }
}

static void map_unload_install(HMODULE e2, HMODULE driver) {
    static const BYTE destruct[] = {0x8b,0xce,0xe8,0x74,0x11,0,0,0x8b,0x7e,0x10};
    static const BYTE destroyImages[] = {0x8d,0x4a,0x2c,0xff,0xd6,0x8b,0x7d,0xec,0x8d,0x4f,0x4d,0xff,0xd6};
    static const BYTE frame[] = {0x55,0x8b,0xec,0x6a,0xff,0x68};
    static const BYTE self[] = {0x8b,0xf1,0x83,0x7e,8,4,0x57,0x89,0x65,0xf0};
    static const BYTE checks[] = {0x39,0xbe,0x8c,0,0,0,0x75,0x76,0x8b,0x46,4,0x39,0x78,0x1c,0x75,0x6e};
    static const BYTE alloc[] = {0x8b,0x4e,0x78,0x8b,0x56,0x74,0x51,0x52,0x8d,0x4e,0x2c,0xff,0x15};
    static const BYTE readback[] = {0xff,0x93,0x90,0,0,0,0xc7,0x46,8,3,0,0,0};
    static const BYTE getDriver[] = {0x8b,0x0d};
    static const BYTE release[] = {0x8b,1,0x56,0xff,0x90,0x88,0,0,0,0x8b,0x4e,4,0x3b,0xcf};
    void* at = inner_entry(e2, 0x20a13, alloc, sizeof alloc);
    if (!at || !driver || !inner_entry(e2, 0x1f825, destruct, sizeof destruct) ||
        !inner_entry(e2, 0x1f935, destroyImages, sizeof destroyImages) ||
        !inner_entry(e2, 0x209a0, frame, sizeof frame) || !inner_entry(e2, 0x209bd, self, sizeof self) ||
        !inner_entry(e2, 0x20a03, checks, sizeof checks) || !inner_entry(e2, 0x20a69, readback, sizeof readback) ||
        !inner_entry(e2, 0x20a87, release, sizeof release)) goto unavailable;
    g_unload_driver_slot = (void*)GetProcAddress(e2, "?m_initializedDriver@P_Driver@@0PAV1@A");
    g_unload_readback = (void*)GetProcAddress(driver, "?DRV_unconvertMap@P_D3D@@UAEXPAVP_Map@@HPBVP_TextureFormat@@PAXHHH@Z");
    g_unload_release = inner_entry(e2, 0x20a81, getDriver, sizeof getDriver);
    if (!g_unload_driver_slot || !g_unload_readback || !g_unload_release ||
        rd_ptr(g_unload_release, 2) != g_unload_driver_slot) goto unavailable;
    g_unload_caller = (BYTE*)e2 + 0x1f82c;
    if (install_hook(at, (void*)map_readback_detour, &g_unload_original)) {
        game_log("load fast map unload enabled");
        return;
    }
unavailable:
    game_log("load fast map unload unavailable");
}
