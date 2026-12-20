#include <windows.h>
#include <unknwn.h>
#include <stdio.h>
#include <string.h>
#include "config.h"
#include "i18n.h"
#include "logger.h"
#include "speech.h"
#include "kof_edition.h"
#include "kof_hooks.h"
#include "ui_reader.h"
#include "combat_radar.h"
#include "audio_desc.h"

// ============================================================================
// Real SysWOW64\dinput8.dll forwarding
// ============================================================================
static HMODULE g_realDInput8 = nullptr;

typedef HRESULT (WINAPI *DirectInput8CreateFn)(HINSTANCE, DWORD, REFIID, LPVOID*, LPUNKNOWN);
typedef HRESULT (WINAPI *DllCanUnloadNowFn)();
typedef HRESULT (WINAPI *DllGetClassObjectFn)(REFCLSID, REFIID, LPVOID*);
typedef HRESULT (WINAPI *DllRegisterServerFn)();
typedef HRESULT (WINAPI *DllUnregisterServerFn)();
typedef void*   (WINAPI *GetdfDIJoystickFn)();

static DirectInput8CreateFn  g_pDirectInput8Create  = nullptr;
static DllCanUnloadNowFn     g_pDllCanUnloadNow     = nullptr;
static DllGetClassObjectFn   g_pDllGetClassObject   = nullptr;
static DllRegisterServerFn   g_pDllRegisterServer   = nullptr;
static DllUnregisterServerFn g_pDllUnregisterServer = nullptr;
static GetdfDIJoystickFn     g_pGetdfDIJoystick     = nullptr;

static bool LoadRealDInput8() {
    if (g_realDInput8) return true;

    wchar_t sysDir[MAX_PATH] = {0};
    GetSystemDirectoryW(sysDir, MAX_PATH);
    wchar_t fullPath[MAX_PATH] = {0};
    _snwprintf(fullPath, MAX_PATH - 1, L"%s\\dinput8.dll", sysDir);
    fullPath[MAX_PATH - 1] = 0;

    g_realDInput8 = LoadLibraryW(fullPath);
    if (!g_realDInput8) return false;

    g_pDirectInput8Create  = (DirectInput8CreateFn)GetProcAddress(g_realDInput8, "DirectInput8Create");
    g_pDllCanUnloadNow     = (DllCanUnloadNowFn)GetProcAddress(g_realDInput8, "DllCanUnloadNow");
    g_pDllGetClassObject   = (DllGetClassObjectFn)GetProcAddress(g_realDInput8, "DllGetClassObject");
    g_pDllRegisterServer   = (DllRegisterServerFn)GetProcAddress(g_realDInput8, "DllRegisterServer");
    g_pDllUnregisterServer = (DllUnregisterServerFn)GetProcAddress(g_realDInput8, "DllUnregisterServer");
    g_pGetdfDIJoystick     = (GetdfDIJoystickFn)GetProcAddress(g_realDInput8, "GetdfDIJoystick");
    return g_pDirectInput8Create != nullptr;
}

extern "C" {

HRESULT WINAPI DirectInput8Create(HINSTANCE hinst, DWORD dwVersion, REFIID riidltf, LPVOID* ppvOut, LPUNKNOWN punkOuter) {
    if (!LoadRealDInput8() || !g_pDirectInput8Create) return E_FAIL;
    return g_pDirectInput8Create(hinst, dwVersion, riidltf, ppvOut, punkOuter);
}

HRESULT WINAPI DllCanUnloadNow() {
    if (!LoadRealDInput8() || !g_pDllCanUnloadNow) return S_FALSE;
    return g_pDllCanUnloadNow();
}

HRESULT WINAPI DllGetClassObject(REFCLSID rclsid, REFIID riid, LPVOID* ppv) {
    if (!LoadRealDInput8() || !g_pDllGetClassObject) return CLASS_E_CLASSNOTAVAILABLE;
    return g_pDllGetClassObject(rclsid, riid, ppv);
}

HRESULT WINAPI DllRegisterServer() {
    if (!LoadRealDInput8() || !g_pDllRegisterServer) return E_FAIL;
    return g_pDllRegisterServer();
}

HRESULT WINAPI DllUnregisterServer() {
    if (!LoadRealDInput8() || !g_pDllUnregisterServer) return E_FAIL;
    return g_pDllUnregisterServer();
}

void* WINAPI GetdfDIJoystick() {
    if (!LoadRealDInput8() || !g_pGetdfDIJoystick) return nullptr;
    return g_pGetdfDIJoystick();
}

} // extern "C"

// ============================================================================
// Mod Lifecycle Thread (runs outside DllMain loader lock)
// ============================================================================
static HMODULE g_selfModule = nullptr;
static HANDLE g_mainThread = nullptr;
static volatile LONG g_modActive = 0;

static void GetModuleDir(HMODULE hMod, wchar_t* outDir, size_t maxChars) {
    GetModuleFileNameW(hMod, outDir, (DWORD)maxChars);
    wchar_t* lastSlash = wcsrchr(outDir, L'\\');
    if (lastSlash) *lastSlash = L'\0';
}

static DWORD WINAPI ModMainThread(LPVOID) {
    wchar_t gameDir[MAX_PATH] = {0};
    GetModuleDir(g_selfModule, gameDir, MAX_PATH);

    wchar_t iniPath[MAX_PATH] = {0};
    wchar_t logPath[MAX_PATH] = {0};
    _snwprintf(iniPath, MAX_PATH - 1, L"%s\\kof13_a11y.ini", gameDir);
    _snwprintf(logPath, MAX_PATH - 1, L"%s\\kof13_a11y.log", gameDir);

    LoadModConfig(iniPath);
    LogInit(logPath);
    LogInfo("==========================================================");
    LogInfo("KOF XIII Accessibility Mod v1.2.0 (Dual-Edition: SE + GM)");
    LogInfo("==========================================================");
    uintptr_t exeBase = (uintptr_t)GetModuleHandleW(nullptr);
    LogEnvironmentInfo(exeBase, (uintptr_t)g_selfModule);
    KofDetectEdition(exeBase);
    LogInfo("Detected game edition: %s", KofGetEditionName());
    I18nInit(g_config.language);

    if (!g_config.enabled) {
        LogInfo("Mod disabled in kof13_a11y.ini (Enabled=0).");
        LogFlush();
        return 0;
    }

    SpeechInit(gameDir);
    CombatRadarInit();
    AudioDescInit();
    bool hooksOk = KofHooksInstall();
    LogFlush();

    char bootMsg[256];
    if (hooksOk) {
        _snprintf(bootMsg, sizeof(bootMsg) - 1, T(STR_BOOT_OK), SpeechGetBackendName());
    } else {
        _snprintf(bootMsg, sizeof(bootMsg) - 1, T(STR_BOOT_WARN), SpeechGetBackendName());
    }
    bootMsg[sizeof(bootMsg) - 1] = '\0';
    SpeechSpeakUtf8(bootMsg, true);

    DWORD lastFlush = GetTickCount();
    while (InterlockedCompareExchange(&g_modActive, 1, 1) == 1) {
        UiReaderTick();
        CombatRadarTick();
        AudioDescTick();
        KofHotkeysPoll();
        DWORD now = GetTickCount();
        if (now - lastFlush >= 2000) {
            LogFlush();
            lastFlush = now;
        }
        Sleep(15);
    }

    KofHooksUninstall();
    AudioDescShutdown();
    CombatRadarShutdown();
    SpeechShutdown();
    LogInfo("KOF XIII Accessibility Mod shutdown complete.");
    LogShutdown();
    return 0;
}

extern "C" BOOL WINAPI DllMain(HINSTANCE hinstDLL, DWORD fdwReason, LPVOID lpvReserved) {
    if (fdwReason == DLL_PROCESS_ATTACH) {
        g_selfModule = hinstDLL;
        DisableThreadLibraryCalls(hinstDLL);
        LoadRealDInput8();
        InterlockedExchange(&g_modActive, 1);
        g_mainThread = CreateThread(nullptr, 0, ModMainThread, nullptr, 0, nullptr);
    } else if (fdwReason == DLL_PROCESS_DETACH) {
        InterlockedExchange(&g_modActive, 0);
        if (lpvReserved) {
            // Process is exiting via ExitProcess: flush throttle + [SUMMARY] safely without deadlocking
            LogShutdownOnProcessExit();
        } else {
            if (g_mainThread) {
                WaitForSingleObject(g_mainThread, 1000);
                CloseHandle(g_mainThread);
                g_mainThread = nullptr;
            }
            if (g_realDInput8) {
                FreeLibrary(g_realDInput8);
                g_realDInput8 = nullptr;
            }
        }
    }
    return TRUE;
}
