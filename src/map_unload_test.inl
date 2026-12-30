static void map_unload_test(void) {
    BYTE map[0xa0] = {0};
    void* vtable[40] = {0};
    void** driver = vtable;
    void*** slot = &driver;
    DWORD oldThread = g_texture_thread;
    TransferImage* color = (TransferImage*)(map + 0x2c);
    g_unload_driver_slot = &slot;
    g_unload_readback = vtable[0x90/4] = map + 1;
    g_unload_caller = map + 2;
    *(unsigned*)(map + 0x74) = 1024;
    *(unsigned*)(map + 0x78) = 512;
    map_unload_reset();
    g_texture_thread = 0;
    CHECK(!map_discard_readback(map, g_unload_caller));
    g_texture_thread = GetCurrentThreadId();
    CHECK(!map_discard_readback(map, map + 3)); /* device reset */
    CHECK(map_discard_readback(map, g_unload_caller));
    color->live = 1;
    CHECK(!map_discard_readback(map, g_unload_caller));
    color->live = 0;
    color->pixels = map;
    CHECK(!map_discard_readback(map, g_unload_caller));
    color->pixels = NULL;
    vtable[0x90/4] = map + 4;
    CHECK(!map_discard_readback(map, g_unload_caller));
    CHECK(g_unload_count == 1 && g_unload_bytes == 2097152 && g_unload_native == 3);
    g_texture_thread = oldThread;
    g_unload_caller = g_unload_readback = g_unload_driver_slot = NULL;
    map_unload_reset();
}
