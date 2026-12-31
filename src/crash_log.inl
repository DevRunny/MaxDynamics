/* Only installed in a pinned MaxDynamics DLL while logging is requested.
   Never handle the exception here. The game and other fixes keep their
   own error dialogs, crash reporting and recovery decisions. */
typedef DWORD (WINAPI *MappedNameFn)(HANDLE, LPVOID, LPWSTR, DWORD);
static struct {
    BOOL pinned;
    volatile LONG installed, writing;
    LPTOP_LEVEL_EXCEPTION_FILTER previous;
    MappedNameFn mappedName;
    HANDLE volatile output;
    const char* backend;
    const char* kind;
    const char* stage;
    unsigned serial, count;
    char line[768];
    wchar_t path[1024];
} g_crash;

void game_graphics(const char* backend) {
    /* The proxy passes a string literal, including on system fallback. */
    g_crash.backend = backend;
}

/* Avoid printf, game_log, heap allocation and DLL enumeration on a failing
   thread. The buffers are owned by the one writer holding the log handle. */
static char* crash_text(char* dst, const char* src) {
    for (unsigned i = 0; src && src[i] && i < 80 && dst < g_crash.line + sizeof g_crash.line - 2; ++i)
        *dst++ = src[i];
    return dst;
}

static char* crash_number(char* dst, DWORD number, unsigned base) {
    char digits[11];
    unsigned n = sizeof digits - 1;
    digits[n] = 0;
    do {
        digits[--n] = "0123456789ABCDEF"[number % base];
        number /= base;
    } while (number || (base == 16 && n > 2));
    if (base == 16) dst = crash_text(dst, "0x");
    return crash_text(dst, digits + n);
}

static char* crash_module(char* dst, void* pc) {
    MEMORY_BASIC_INFORMATION region;
    if (!VirtualQuery(pc, &region, sizeof region) || region.Type != MEM_IMAGE)
        return crash_text(dst, " module=unknown");
    DWORD cap = sizeof g_crash.path / sizeof *g_crash.path;
    DWORD len = g_crash.mappedName ? g_crash.mappedName(GetCurrentProcess(), pc, g_crash.path, cap) : 0;
    DWORD first = len;
    if (len < cap)
        while (first && g_crash.path[first - 1] != L'\\' && g_crash.path[first - 1] != L'/') --first;
    dst = crash_text(dst, " module=");
    if (!first || first >= len || len >= cap) {
        dst = crash_text(dst, "unknown");
    } else {
        for (DWORD i = first; i < len && i - first < 96 && dst < g_crash.line + sizeof g_crash.line - 2; ++i) {
            wchar_t c = g_crash.path[i];
            *dst++ = c >= 32 && c <= 126 ? (char)c : '?';
        }
    }
    return crash_number(crash_text(dst, " offset="), (DWORD)((ULONG_PTR)pc - (ULONG_PTR)region.AllocationBase), 16);
}

static LONG crash_record(const char* event, EXCEPTION_POINTERS* info) {
    DWORD saved = GetLastError();
    /* A toggle can close and reopen the log during a write. Serialize the
       scratch buffers separately and take ownership of the current handle. */
    if (InterlockedCompareExchange(&g_crash.writing, 1, 0))
        return EXCEPTION_CONTINUE_SEARCH;
    HANDLE file = g_crash.output;
    if (!file || file == INVALID_HANDLE_VALUE ||
        InterlockedCompareExchangePointer(&g_crash.output, INVALID_HANDLE_VALUE, file) != file) {
        InterlockedExchange(&g_crash.writing, 0);
        return EXCEPTION_CONTINUE_SEARCH;
    }
    __try {
        EXCEPTION_RECORD* e = info ? info->ExceptionRecord : NULL;
        DWORD wrote;
        char* p = crash_text(g_crash.line, event);
        p = crash_text(p, " MaxDynamics " MAXDYNAMICS_VERSION);
        p = crash_number(crash_text(p, " thread="), GetCurrentThreadId(), 10);
        if (e) {
            p = crash_number(crash_text(p, " code="), e->ExceptionCode, 16);
            p = crash_number(crash_text(p, " address="), (DWORD)(ULONG_PTR)e->ExceptionAddress, 16);
            p = crash_module(p, e->ExceptionAddress);
            if ((e->ExceptionCode == EXCEPTION_ACCESS_VIOLATION || e->ExceptionCode == EXCEPTION_IN_PAGE_ERROR)
                && e->NumberParameters >= 2) {
                ULONG_PTR op = e->ExceptionInformation[0];
                p = crash_text(p, op == 0 ? " read=" : op == 1 ? " write=" : op == 8 ? " execute=" : " target=");
                p = crash_number(p, (DWORD)e->ExceptionInformation[1], 16);
            }
        }
        p = crash_text(crash_text(p, " graphics="), g_crash.backend ? g_crash.backend : "initializing");
        if (g_crash.serial) {
            p = crash_number(crash_text(p, " last_load="), g_crash.serial, 10);
            p = crash_text(crash_text(p, " kind="), g_crash.kind);
            p = crash_text(crash_text(p, " last_progress="), g_crash.stage);
            p = crash_number(crash_text(p, " n="), g_crash.count, 10);
        }
        *p++ = '\r';
        *p++ = '\n';
        WriteFile(file, g_crash.line, (DWORD)(p - g_crash.line), &wrote, NULL);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        /* Even a damaged exception record must not block the earlier filter. */
    }
    if (InterlockedCompareExchangePointer(&g_crash.output, file, INVALID_HANDLE_VALUE) != INVALID_HANDLE_VALUE)
        CloseHandle(file);
    InterlockedExchange(&g_crash.writing, 0);
    SetLastError(saved);
    return EXCEPTION_CONTINUE_SEARCH;
}

static LONG WINAPI crash_filter(EXCEPTION_POINTERS* info) {
    crash_record("unhandled exception", info);
    if (g_crash.previous && g_crash.previous != crash_filter)
        return g_crash.previous(info);
    return EXCEPTION_CONTINUE_SEARCH;
}

static void crash_open(HANDLE log) {
    HANDLE output, process = GetCurrentProcess();
    if (!g_crash.pinned || !DuplicateHandle(process, log, process, &output, 0, FALSE, DUPLICATE_SAME_ACCESS))
        return;
    if (InterlockedCompareExchangePointer(&g_crash.output, output, NULL)) {
        CloseHandle(output);
        return;
    }
    if (!InterlockedCompareExchange(&g_crash.installed, 1, 0)) {
        g_crash.mappedName = (MappedNameFn)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "K32GetMappedFileNameW");
        g_crash.previous = SetUnhandledExceptionFilter(crash_filter);
    }
}

static void crash_close(void) {
    /* Never reset the process filter. Another fix may have installed one
       since ours. With no file this filter only forwards to its predecessor. */
    HANDLE file = InterlockedExchangePointer(&g_crash.output, NULL);
    if (file && file != INVALID_HANDLE_VALUE) CloseHandle(file);
    g_crash.serial = 0;
}
