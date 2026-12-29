/* X_Character advances to the next animation event and subtracts that
   interval from the remaining frame time. An expired track can report a
   negative interval. In the port save it stayed at -0.425 s after a roll. */
static void* g_step_original;

static void __cdecl guard_character_step(float* remaining, float* step) {
    static int reports;
    float left = *remaining, next = *step;
    if (!(left > 0) || (next > 0 && next <= left && left - next < left))
        return;
    // Keep the engine's event flags and its normal 110 ms upper bound.
    // If even that cannot reduce the counter, take the normal loop exit.
    float safe = left < .11f ? left : .11f;
    if (left - safe < left)
        *step = safe;
    else
        *remaining = 0;
    if (reports < 8 && config_log()) {
        ++reports;
        game_log("character: repaired animation step %.6f remaining %.6f", next, left);
    }
}

// Just before the outer loop test. Its first instructions reload the
// remaining time, pop the x87 comparison and set the branch flags.
__declspec(naked) static void character_step_detour(void) {
    __asm {
        pushad
        lea eax, [ebp-0x18]
        push eax
        lea eax, [ebp-0x20]
        push eax
        call guard_character_step
        add esp, 8
        popad
        jmp dword ptr [g_step_original]
    }
}

static int install_step_guard(void) {
    static const unsigned char test[] = {
        0xd9, 0x45, 0xe0, 0xd8, 0x1d, 0xb0, 0xb8, 0x7c, 0, 0xdf, 0xe0,
        0xf6, 0xc4, 0x41, 0x0f, 0x84, 0xd6, 0xf6, 0xff, 0xff
    };
    return install_hook(find_sig(0x288a37, test, sizeof test), (void*)character_step_detour, &g_step_original);
}

/* Last resort for a busy loop that never reaches the step guard. Only an
   odd epoch denotes an active outermost CharacterTick. No frame or Present
   timeout: the game can sit in a menu or load a level indefinitely. */
static volatile LONG g_tick_epoch, g_tick_thread;
struct TickWatch {
    LONG epoch;
    DWORD start, last;
    ULONGLONG firstCpu, lastCpu;
};

static int tick_stalled(struct TickWatch* watch, LONG epoch, DWORD now, ULONGLONG cpu) {
    if (!(epoch & 1) || epoch != watch->epoch || now - watch->last > 2500 || cpu <= watch->lastCpu) {
        watch->epoch = epoch;
        watch->start = now;
        watch->firstCpu = cpu;
    }
    watch->last = now;
    watch->lastCpu = cpu;
    // GetThreadTimes reports user time in units of 100 ns.
    return (epoch & 1) && now - watch->start >= 15000 && cpu - watch->firstCpu >= 80000000ULL;
}

static DWORD WINAPI watch_character_tick(void* thread) {
    struct TickWatch watch = {0};
    while (WaitForSingleObject(thread, 1000) == WAIT_TIMEOUT) {
        FILETIME created, exited, kernel, user;
        LONG epoch = g_tick_epoch;
        if (!(epoch & 1) || IsDebuggerPresent() || !GetThreadTimes(thread, &created, &exited, &kernel, &user)
            || epoch != g_tick_epoch) {
            watch.epoch = 0;
            continue;
        }
        ULONGLONG cpu = ((ULONGLONG)user.dwHighDateTime << 32) | user.dwLowDateTime;
        if (tick_stalled(&watch, epoch, GetTickCount(), cpu) && !IsDebuggerPresent() &&
            InterlockedCompareExchange(&g_tick_epoch, 0, 0) == epoch) {
            // Avoid CRT, logging and DLL teardown locks on the stuck thread.
            TerminateProcess(GetCurrentProcess(), ERROR_TIMEOUT);
        }
    }
    CloseHandle(thread);
    return 0;
}

static void start_tick_watch(DWORD id) {
    HANDLE target, process = GetCurrentProcess();
    if (InterlockedCompareExchange(&g_tick_thread, (LONG)id, 0))
        return;
    if (DuplicateHandle(process, GetCurrentThread(), process, &target,
                        THREAD_QUERY_INFORMATION | SYNCHRONIZE, FALSE, 0)) {
        HANDLE worker = CreateThread(NULL, 0, watch_character_tick, target, 0, NULL);
        if (worker) {
            CloseHandle(worker);
            game_log("character: busy loop watchdog ready on thread %lu", id);
            return;
        }
        CloseHandle(target);
    }
    InterlockedExchange(&g_tick_thread, -1);
    game_log("character: busy loop watchdog unavailable");
}

static void __fastcall watched_character_tick(void* actor, void* edx, void* time) {
    DWORD id = GetCurrentThreadId();
    if (!g_tick_thread)
        start_tick_watch(id);
    if ((DWORD)g_tick_thread != id || (g_tick_epoch & 1)) {
        character_tick_detour(actor, edx, time);
        return;
    }
    InterlockedIncrement(&g_tick_epoch);
    __try {
        character_tick_detour(actor, edx, time);
    } __finally {
        InterlockedIncrement(&g_tick_epoch);
    }
}
