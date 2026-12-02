#pragma once
#include <windows.h>
#include <stdint.h>

struct InlineHook {
    uintptr_t targetAddr;
    size_t    patchLen;
    uint8_t   origBytes[16];
    void*     trampoline;
    bool      installed;
};

// Verifies expected prologue bytes at targetAddr, builds an executable trampoline,
// and installs a 5-byte x86 JMP detour to detourFn.
bool HookInstall(InlineHook* hook, uintptr_t targetAddr, void* detourFn,
                 const uint8_t* expectedBytes, size_t patchLen);

void HookRemove(InlineHook* hook);
