#include "BH.h"
#include <Windows.h>

namespace {
    DWORD WINAPI InitializeLab(LPVOID module) {
        BH::Startup(static_cast<HMODULE>(module), nullptr);
        return 0;
    }
}

BOOL WINAPI DllMain(HMODULE instance, DWORD reason, VOID*) {
    if (reason == DLL_PROCESS_ATTACH) {
        HANDLE thread = CreateThread(nullptr, 0, InitializeLab, instance, 0, nullptr);
        if (!thread) return FALSE;
        CloseHandle(thread);
    }
    return TRUE;
}