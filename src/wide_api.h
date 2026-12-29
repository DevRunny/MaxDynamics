/* One function, called only after a successful IDirect3D8::CreateDevice.
   The standalone proxy and the optional companion use the same entry point.
   Do not share CRT objects or hook state across DLL boundaries. */
#ifndef MAXDYNAMICS_WIDE_API_H
#define MAXDYNAMICS_WIDE_API_H

typedef void (__cdecl *WideLog)(const char* fmt, ...);
typedef void (WINAPI *WideAttach)(void* device, const void* present, WideLog log);
void WINAPI MaxDynamicsWidescreenV1(void* device, const void* present, WideLog log);

static int wide_game(void) {
    return GetModuleHandleW(L"maxpayne.exe") == GetModuleHandleW(NULL);
}

static int external_widescreen(void) {
    return GetModuleHandleW(L"MaxPayne.WidescreenFix.asi") != NULL ||
           GetModuleHandleW(L"WidescreenFix.asi") != NULL;
}

#endif
