#include "hook.h"
#include "logger.h"
#include <string.h>

bool HookInstall(InlineHook* hook, uintptr_t targetAddr, void* detourFn,
                 const uint8_t* expectedBytes, size_t patchLen) {
    if (!hook || !targetAddr || !detourFn || patchLen < 5 || patchLen > 16) {
        return false;
    }
    memset(hook, 0, sizeof(*hook));
    hook->targetAddr = targetAddr;
    hook->patchLen = patchLen;

    const uint8_t* targetPtr = (const uint8_t*)targetAddr;
    if (IsBadReadPtr(targetPtr, patchLen)) {
        LogInfo("HookInstall FAILED: unreadable memory at 0x%08X", (unsigned)targetAddr);
        return false;
    }
    if (expectedBytes && memcmp(targetPtr, expectedBytes, patchLen) != 0) {
        LogInfo("HookInstall FAILED: signature mismatch at 0x%08X (got %02X %02X %02X %02X %02X)",
                (unsigned)targetAddr, targetPtr[0], targetPtr[1], targetPtr[2], targetPtr[3], targetPtr[4]);
        return false;
    }

    memcpy(hook->origBytes, targetPtr, patchLen);

    // Allocate executable trampoline: [original bytes] + [E9 rel32 back to target+patchLen]
    uint8_t* tramp = (uint8_t*)VirtualAlloc(nullptr, 32, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!tramp) {
        LogInfo("HookInstall FAILED: VirtualAlloc failed for 0x%08X", (unsigned)targetAddr);
        return false;
    }

    memcpy(tramp, hook->origBytes, patchLen);
    tramp[patchLen] = 0xE9; // JMP rel32
    int32_t backRel = (int32_t)((targetAddr + patchLen) - ((uintptr_t)tramp + patchLen + 5));
    memcpy(tramp + patchLen + 1, &backRel, 4);
    FlushInstructionCache(GetCurrentProcess(), tramp, patchLen + 5);

    // Patch target function prologue
    DWORD oldProt = 0;
    if (!VirtualProtect((void*)targetAddr, patchLen, PAGE_EXECUTE_READWRITE, &oldProt)) {
        VirtualFree(tramp, 0, MEM_RELEASE);
        LogInfo("HookInstall FAILED: VirtualProtect failed for 0x%08X", (unsigned)targetAddr);
        return false;
    }

    uint8_t* dst = (uint8_t*)targetAddr;
    dst[0] = 0xE9; // JMP rel32
    int32_t detourRel = (int32_t)((uintptr_t)detourFn - (targetAddr + 5));
    memcpy(dst + 1, &detourRel, 4);
    for (size_t i = 5; i < patchLen; i++) {
        dst[i] = 0x90; // NOP
    }

    DWORD tmpProt = 0;
    VirtualProtect((void*)targetAddr, patchLen, oldProt, &tmpProt);
    FlushInstructionCache(GetCurrentProcess(), (void*)targetAddr, patchLen);

    hook->trampoline = tramp;
    hook->installed = true;
    LogInfo("HookInstall OK: 0x%08X -> 0x%08X (trampoline=0x%08X, len=%u)",
            (unsigned)targetAddr, (unsigned)(uintptr_t)detourFn, (unsigned)(uintptr_t)tramp, (unsigned)patchLen);
    return true;
}

void HookRemove(InlineHook* hook) {
    if (!hook || !hook->installed) return;

    DWORD oldProt = 0;
    if (VirtualProtect((void*)hook->targetAddr, hook->patchLen, PAGE_EXECUTE_READWRITE, &oldProt)) {
        memcpy((void*)hook->targetAddr, hook->origBytes, hook->patchLen);
        DWORD tmpProt = 0;
        VirtualProtect((void*)hook->targetAddr, hook->patchLen, oldProt, &tmpProt);
        FlushInstructionCache(GetCurrentProcess(), (void*)hook->targetAddr, hook->patchLen);
    }
    if (hook->trampoline) {
        VirtualFree(hook->trampoline, 0, MEM_RELEASE);
        hook->trampoline = nullptr;
    }
    hook->installed = false;
}
