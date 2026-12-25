#pragma once
#include <cstring>
#include <windows.h>

// Use the very same mounted files as the game, including data overrides.
// The reader may only use the buffer during the callback.
namespace rise_file {
using Reader = bool (*)(const unsigned char*, unsigned, int);

// KF2 skeletal tracks in the original game have byte-sized frame indices
// and 3x4 local transforms. Reject other encodings and incomplete keys.
struct Track {
    char name[32], parent[32];
    unsigned frames, fps, keys;
    const unsigned char* first;
    unsigned index(unsigned k) const { return first[51 * k + 1]; }
    void matrix(unsigned k, float* out) const { memcpy(out, first + 51 * k + 3, 48); }

    static unsigned word(const unsigned char* p) {
        unsigned value;
        memcpy(&value, p, sizeof(value));
        return value;
    }

    bool parse(const unsigned char*& bytes, unsigned& left) {
        const unsigned char* p = bytes;
        if (left < 48 || p[0] != 12 || word(p + 1) != 0x10012 || word(p + 5) != 5 ||
            p[13] != 12 || word(p + 14) != 0x10013 || p[26] != 13 || p[27] != 20)
            return false;
        unsigned size = word(p + 9), n = p[28];
        if (size > left || !n || n >= sizeof(name) || size < 42 + n || word(p + 22) != 20 + n ||
            p[29 + n] != 20 || p[33 + n] != 13 || p[34 + n] != 20)
            return false;
        memcpy(name, p + 29, n);
        name[n] = 0;
        fps = p[30 + n];
        unsigned m = p[35 + n];
        if (m >= sizeof(parent) || size < 42 + n + m)
            return false;
        memcpy(parent, p + 36 + n, m);
        parent[m] = 0;
        const unsigned char* counts = p + 36 + n + m;
        if (counts[0] != 14 || counts[2] != 17 || counts[4] != 17)
            return false;
        frames = counts[3];
        keys = counts[5];
        if (fps < 10 || fps > 90 || !frames || frames > 120 || keys < 1 || keys > frames ||
            size < 42 + n + m + 51 * keys)
            return false;
        first = counts + 6;
        for (unsigned k = 0; k < keys; ++k)
            if (first[51 * k] != 17 || first[51 * k + 2] != 26 || index(k) >= frames ||
                (k ? index(k) <= index(k - 1) : index(k) != 0))
                return false;
        left -= size;
        bytes += size;
        return true;
    }
};

inline bool read(HMODULE lib, int slot, Reader reader) {
    static const char* const names[] = {
        "data\\database\\skeletons\\default_skeleton\\anim\\ShootDodgeLeft_Getup.kf2",
        "data\\database\\skeletons\\default_skeleton\\anim\\ShootDodgeRight_Getup.kf2",
        "data\\database\\skeletons\\default_skeleton\\anim\\ShootDodgeForward_Getup.kf2",
        "data\\database\\skeletons\\default_skeleton\\anim\\ShootDodgeBackward_Getup.kf2"
    };
    if (!lib || slot < 0 || slot >= 4)
        return false;
    auto file = reinterpret_cast<void**>(GetProcAddress(lib, "?File@@3PAVR_File@@A"));
    auto exists = reinterpret_cast<int (__thiscall*)(void*, const char*)>(GetProcAddress(lib, "?exists@R_File@@QAEHPBD@Z"));
    auto size = reinterpret_cast<unsigned (__thiscall*)(void*, const char*)>(GetProcAddress(lib, "?size@R_File@@QAEIPBD@Z"));
    auto load = reinterpret_cast<void (__thiscall*)(void*, void*, const char*, unsigned)>(
        GetProcAddress(lib, "?load@R_File@@QAEXPAXPBDI@Z"));
    if (!file || !*file || !exists || !size || !load)
        return false;
    char full[128] = "\\";
    strcat_s(full, names[slot]);
    const char* path = exists(*file, full) ? full : names[slot];
    if (path != full && !exists(*file, path))
        return false;
    unsigned length = size(*file, path);
    if (length < 128 || length > 256 * 1024)
        return false;
    auto data = static_cast<unsigned char*>(HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, length + 1));
    if (!data)
        return false;
    load(*file, data, path, length);
    bool ok = reader(data, length, slot);
    HeapFree(GetProcessHeap(), 0, data);
    return ok;
}
}
