#include "speech.h"
#include "config.h"
#include "logger.h"
#include <sapi.h>
#include <oleauto.h>
#include <string.h>
#include <stdio.h>

// GUID constants defined locally to avoid linking uuid.lib
static const GUID KOF_CLSID_SpVoice  = {0x96749377, 0x3391, 0x11D2, {0x9E, 0xE3, 0x00, 0xC0, 0x4F, 0x79, 0x73, 0x96}};
static const GUID KOF_IID_ISpVoice   = {0x6C44DF74, 0x72B9, 0x4992, {0xA1, 0xEC, 0xEF, 0x99, 0x6E, 0x04, 0x22, 0xD4}};
static const GUID KOF_IID_IDispatch  = {0x00020400, 0x0000, 0x0000, {0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};
static const GUID KOF_IID_NULL       = {0x00000000, 0x0000, 0x0000, {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}};

// Tolk function signatures (cdecl in Tolk.dll)
typedef void (__cdecl *TolkLoadFn)();
typedef void (__cdecl *TolkUnloadFn)();
typedef bool (__cdecl *TolkIsLoadedFn)();
typedef void (__cdecl *TolkTrySAPIFn)(bool);
typedef const wchar_t* (__cdecl *TolkDetectScreenReaderFn)();
typedef bool (__cdecl *TolkOutputFn)(const wchar_t*, bool);
typedef bool (__cdecl *TolkSpeakFn)(const wchar_t*, bool);
typedef bool (__cdecl *TolkSilenceFn)();

// NVDA Controller Client signatures (stdcall in nvdaControllerClient32.dll)
typedef unsigned long (__stdcall *NvdaTestIfRunningFn)();
typedef unsigned long (__stdcall *NvdaSpeakTextFn)(const wchar_t*);
typedef unsigned long (__stdcall *NvdaCancelSpeechFn)();
typedef unsigned long (__stdcall *NvdaBrailleMessageFn)(const wchar_t*);

struct SpeechItem {
    wchar_t text[1024];
    bool    interrupt;
    bool    silenceOnly;
};

static const int QUEUE_CAP = 64;
static SpeechItem g_queue[QUEUE_CAP];
static int g_qHead = 0, g_qTail = 0, g_qCount = 0;

static CRITICAL_SECTION g_cs;
static HANDLE g_wakeEvent = nullptr;
static HANDLE g_readyEvent = nullptr;
static HANDLE g_workerThread = nullptr;
static volatile LONG g_running = 0;
static volatile LONG g_muted = 0;

static wchar_t g_gameDir[MAX_PATH] = {0};
static wchar_t g_lastSpoken[1024] = {0};
static DWORD   g_lastSpokenTick = 0;

static SpeechBackendType g_activeBackend = BACKEND_NONE;
static char g_backendName[64] = "ninguno";

// Backend handles (owned by speech worker thread)
static HMODULE g_tolkMod = nullptr;
static TolkLoadFn g_tolkLoad = nullptr;
static TolkUnloadFn g_tolkUnload = nullptr;
static TolkTrySAPIFn g_tolkTrySAPI = nullptr;
static TolkDetectScreenReaderFn g_tolkDetect = nullptr;
static TolkOutputFn g_tolkOutput = nullptr;
static TolkSpeakFn g_tolkSpeak = nullptr;
static TolkSilenceFn g_tolkSilence = nullptr;

static HMODULE g_nvdaMod = nullptr;
static NvdaTestIfRunningFn g_nvdaTest = nullptr;
static NvdaSpeakTextFn g_nvdaSpeak = nullptr;
static NvdaCancelSpeechFn g_nvdaCancel = nullptr;
static NvdaBrailleMessageFn g_nvdaBraille = nullptr;

static IDispatch* g_jawsDisp = nullptr;
static DISPID g_jawsSayStringId = DISPID_UNKNOWN;
static DISPID g_jawsStopSpeechId = DISPID_UNKNOWN;

static ISpVoice* g_sapiVoice = nullptr;

static bool TryInitTolk() {
    wchar_t path[MAX_PATH];
    _snwprintf(path, MAX_PATH - 1, L"%s\\Tolk.dll", g_gameDir);
    path[MAX_PATH - 1] = 0;

    g_tolkMod = LoadLibraryW(path);
    if (!g_tolkMod) g_tolkMod = LoadLibraryW(L"Tolk.dll");
    if (!g_tolkMod) return false;

    g_tolkLoad    = (TolkLoadFn)GetProcAddress(g_tolkMod, "Tolk_Load");
    g_tolkUnload  = (TolkUnloadFn)GetProcAddress(g_tolkMod, "Tolk_Unload");
    g_tolkTrySAPI = (TolkTrySAPIFn)GetProcAddress(g_tolkMod, "Tolk_TrySAPI");
    g_tolkDetect  = (TolkDetectScreenReaderFn)GetProcAddress(g_tolkMod, "Tolk_DetectScreenReader");
    g_tolkOutput  = (TolkOutputFn)GetProcAddress(g_tolkMod, "Tolk_Output");
    g_tolkSpeak   = (TolkSpeakFn)GetProcAddress(g_tolkMod, "Tolk_Speak");
    g_tolkSilence = (TolkSilenceFn)GetProcAddress(g_tolkMod, "Tolk_Silence");

    if (!g_tolkLoad || (!g_tolkOutput && !g_tolkSpeak)) {
        FreeLibrary(g_tolkMod);
        g_tolkMod = nullptr;
        return false;
    }

    if (g_tolkTrySAPI) g_tolkTrySAPI(true);
    g_tolkLoad();

    const wchar_t* sr = g_tolkDetect ? g_tolkDetect() : nullptr;
    if (sr && sr[0]) {
        char srUtf8[48] = {0};
        WideCharToMultiByte(CP_UTF8, 0, sr, -1, srUtf8, sizeof(srUtf8), nullptr, nullptr);
        _snprintf(g_backendName, sizeof(g_backendName) - 1, "Tolk (%s)", srUtf8);
    } else {
        _snprintf(g_backendName, sizeof(g_backendName) - 1, "Tolk");
    }
    g_activeBackend = BACKEND_TOLK;
    return true;
}

static bool TryInitNvda() {
    wchar_t path[MAX_PATH];
    _snwprintf(path, MAX_PATH - 1, L"%s\\nvdaControllerClient32.dll", g_gameDir);
    path[MAX_PATH - 1] = 0;

    g_nvdaMod = LoadLibraryW(path);
    if (!g_nvdaMod) g_nvdaMod = LoadLibraryW(L"nvdaControllerClient32.dll");
    if (!g_nvdaMod) g_nvdaMod = LoadLibraryW(L"C:\\NvdaSapi\\nvdaControllerClient32.dll");
    if (!g_nvdaMod) return false;

    g_nvdaTest    = (NvdaTestIfRunningFn)GetProcAddress(g_nvdaMod, "nvdaController_testIfRunning");
    g_nvdaSpeak   = (NvdaSpeakTextFn)GetProcAddress(g_nvdaMod, "nvdaController_speakText");
    g_nvdaCancel  = (NvdaCancelSpeechFn)GetProcAddress(g_nvdaMod, "nvdaController_cancelSpeech");
    g_nvdaBraille = (NvdaBrailleMessageFn)GetProcAddress(g_nvdaMod, "nvdaController_brailleMessage");

    if (!g_nvdaTest || !g_nvdaSpeak) {
        FreeLibrary(g_nvdaMod);
        g_nvdaMod = nullptr;
        return false;
    }

    if (g_nvdaTest() != 0) {
        // NVDA is not currently running
        FreeLibrary(g_nvdaMod);
        g_nvdaMod = nullptr;
        return false;
    }

    g_activeBackend = BACKEND_NVDA;
    _snprintf(g_backendName, sizeof(g_backendName) - 1, "NVDA");
    return true;
}

static bool TryInitJaws() {
    // Only try JAWS if JAWS window is present to avoid spawning JAWS unexpectedly
    if (!FindWindowW(L"JFWUI2", nullptr)) return false;

    CLSID clsid;
    if (FAILED(CLSIDFromProgID(L"FreedomSci.JawsApi", &clsid))) return false;

    IDispatch* disp = nullptr;
    if (FAILED(CoCreateInstance(clsid, nullptr, CLSCTX_INPROC_SERVER | CLSCTX_LOCAL_SERVER,
                                KOF_IID_IDispatch, (void**)&disp)) || !disp) {
        return false;
    }

    LPOLESTR sayName = (LPOLESTR)L"SayString";
    LPOLESTR stopName = (LPOLESTR)L"StopSpeech";
    if (FAILED(disp->GetIDsOfNames(KOF_IID_NULL, &sayName, 1, LOCALE_USER_DEFAULT, &g_jawsSayStringId))) {
        disp->Release();
        return false;
    }
    disp->GetIDsOfNames(KOF_IID_NULL, &stopName, 1, LOCALE_USER_DEFAULT, &g_jawsStopSpeechId);

    g_jawsDisp = disp;
    g_activeBackend = BACKEND_JAWS;
    _snprintf(g_backendName, sizeof(g_backendName) - 1, "JAWS");
    return true;
}

static bool TryInitSapi() {
    ISpVoice* voice = nullptr;
    HRESULT hr = CoCreateInstance(KOF_CLSID_SpVoice, nullptr, CLSCTX_ALL, KOF_IID_ISpVoice, (void**)&voice);
    if (FAILED(hr) || !voice) return false;

    long rate = g_config.sapiRate;
    if (rate < -10) rate = -10;
    if (rate > 10) rate = 10;
    voice->SetRate(rate);

    int vol = g_config.sapiVolume;
    if (vol < 0) vol = 0;
    if (vol > 100) vol = 100;
    voice->SetVolume((USHORT)vol);

    g_sapiVoice = voice;
    g_activeBackend = BACKEND_SAPI;
    _snprintf(g_backendName, sizeof(g_backendName) - 1, "SAPI 5");
    return true;
}

static void DispatchSpeak(const SpeechItem& item) {
    if (item.silenceOnly) {
        switch (g_activeBackend) {
            case BACKEND_TOLK: if (g_tolkSilence) g_tolkSilence(); break;
            case BACKEND_NVDA: if (g_nvdaCancel) g_nvdaCancel(); break;
            case BACKEND_JAWS:
                if (g_jawsDisp && g_jawsStopSpeechId != DISPID_UNKNOWN) {
                    DISPPARAMS dp = {nullptr, nullptr, 0, 0};
                    g_jawsDisp->Invoke(g_jawsStopSpeechId, KOF_IID_NULL, LOCALE_USER_DEFAULT, DISPATCH_METHOD, &dp, nullptr, nullptr, nullptr);
                }
                break;
            case BACKEND_SAPI:
                if (g_sapiVoice) g_sapiVoice->Speak(L"", SPF_ASYNC | SPF_PURGEBEFORESPEAK, nullptr);
                break;
            default: break;
        }
        return;
    }

    switch (g_activeBackend) {
        case BACKEND_TOLK:
            if (g_config.enableBraille && g_tolkOutput) g_tolkOutput(item.text, item.interrupt);
            else if (g_tolkSpeak) g_tolkSpeak(item.text, item.interrupt);
            break;

        case BACKEND_NVDA: {
            double t0 = LogGetElapsedMs();
            if (item.interrupt && g_nvdaCancel) {
                unsigned long rc = g_nvdaCancel();
                if (rc != 0) LogWarn("nvdaController_cancelSpeech returned err=%lu", rc);
            }
            if (g_nvdaSpeak) {
                unsigned long rc = g_nvdaSpeak(item.text);
                if (rc != 0) LogWarn("nvdaController_speakText returned err=%lu", rc);
            }
            if (g_config.enableBraille && g_nvdaBraille) {
                g_nvdaBraille(item.text);
            }
            LogPerfWarning("NVDA dispatch", LogGetElapsedMs() - t0);
            break;
        }

        case BACKEND_JAWS:
            if (g_jawsDisp && g_jawsSayStringId != DISPID_UNKNOWN) {
                VARIANTARG args[2];
                VariantInit(&args[0]);
                VariantInit(&args[1]);
                // COM arguments are in reverse order: arg[1] = text, arg[0] = interrupt
                args[0].vt = VT_BOOL;
                args[0].boolVal = item.interrupt ? VARIANT_TRUE : VARIANT_FALSE;
                args[1].vt = VT_BSTR;
                args[1].bstrVal = SysAllocString(item.text);
                DISPPARAMS dp = {args, nullptr, 2, 0};
                g_jawsDisp->Invoke(g_jawsSayStringId, KOF_IID_NULL, LOCALE_USER_DEFAULT, DISPATCH_METHOD, &dp, nullptr, nullptr, nullptr);
                SysFreeString(args[1].bstrVal);
            }
            break;

        case BACKEND_SAPI:
            if (g_sapiVoice) {
                DWORD flags = SPF_ASYNC | SPF_IS_NOT_XML;
                if (item.interrupt) flags |= SPF_PURGEBEFORESPEAK;
                g_sapiVoice->Speak(item.text, flags, nullptr);
            }
            break;

        default:
            break;
    }
}

static DWORD WINAPI SpeechWorkerProc(LPVOID) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    const char* pref = g_config.backend;
    bool ok = false;
    if (_stricmp(pref, "tolk") == 0) {
        ok = TryInitTolk();
    } else if (_stricmp(pref, "nvda") == 0) {
        ok = TryInitNvda();
    } else if (_stricmp(pref, "jaws") == 0) {
        ok = TryInitJaws();
    } else if (_stricmp(pref, "sapi") == 0) {
        ok = TryInitSapi();
    } else {
        // auto: Tolk -> NVDA -> JAWS -> SAPI
        ok = TryInitTolk() || TryInitNvda() || TryInitJaws() || TryInitSapi();
    }

    if (!ok) {
        g_activeBackend = BACKEND_NONE;
        _snprintf(g_backendName, sizeof(g_backendName) - 1, "ninguno");
        LogInfo("SpeechWorker: No speech backend could be initialized!");
    } else {
        LogInfo("SpeechWorker: Active backend = %s", g_backendName);
    }

    if (g_readyEvent) SetEvent(g_readyEvent);

    while (InterlockedCompareExchange(&g_running, 1, 1) == 1) {
        WaitForSingleObject(g_wakeEvent, 100);
        while (true) {
            SpeechItem item;
            bool hasItem = false;
            EnterCriticalSection(&g_cs);
            if (g_qCount > 0) {
                item = g_queue[g_qHead];
                g_qHead = (g_qHead + 1) % QUEUE_CAP;
                g_qCount--;
                hasItem = true;
            }
            LeaveCriticalSection(&g_cs);

            if (!hasItem) break;
            if (InterlockedCompareExchange(&g_running, 1, 1) != 1) break;
            DispatchSpeak(item);
        }
    }

    if (g_sapiVoice) { g_sapiVoice->Release(); g_sapiVoice = nullptr; }
    if (g_jawsDisp)  { g_jawsDisp->Release(); g_jawsDisp = nullptr; }
    if (g_tolkUnload) g_tolkUnload();
    if (g_tolkMod)   { FreeLibrary(g_tolkMod); g_tolkMod = nullptr; }
    if (g_nvdaMod)   { FreeLibrary(g_nvdaMod); g_nvdaMod = nullptr; }

    CoUninitialize();
    return 0;
}

bool SpeechInit(const wchar_t* gameDir) {
    if (gameDir) {
        wcsncpy(g_gameDir, gameDir, MAX_PATH - 1);
        g_gameDir[MAX_PATH - 1] = 0;
    }
    InitializeCriticalSection(&g_cs);
    g_wakeEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    g_readyEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    InterlockedExchange(&g_running, 1);

    g_workerThread = CreateThread(nullptr, 0, SpeechWorkerProc, nullptr, 0, nullptr);
    if (!g_workerThread) return false;

    WaitForSingleObject(g_readyEvent, 3000);
    return g_activeBackend != BACKEND_NONE;
}

void SpeechShutdown() {
    InterlockedExchange(&g_running, 0);
    if (g_wakeEvent) SetEvent(g_wakeEvent);
    if (g_workerThread) {
        WaitForSingleObject(g_workerThread, 1500);
        CloseHandle(g_workerThread);
        g_workerThread = nullptr;
    }
    if (g_wakeEvent) { CloseHandle(g_wakeEvent); g_wakeEvent = nullptr; }
    if (g_readyEvent) { CloseHandle(g_readyEvent); g_readyEvent = nullptr; }
    DeleteCriticalSection(&g_cs);
}

void SpeechSpeakWide(const wchar_t* wideText, bool interrupt) {
    if (!wideText || !wideText[0]) return;
    if (InterlockedCompareExchange(&g_muted, 0, 0) != 0) return;
    if (InterlockedCompareExchange(&g_running, 1, 1) != 1) return;

    // Trim whitespace / check non-empty
    while (*wideText == L' ' || *wideText == L'\r' || *wideText == L'\n' || *wideText == L'\t') wideText++;
    if (!wideText[0]) return;

    DWORD now = GetTickCount();

    EnterCriticalSection(&g_cs);
    // Debounce identical text within configured window
    if (g_config.debounceMs > 0 && wcscmp(g_lastSpoken, wideText) == 0 && (now - g_lastSpokenTick) < (DWORD)g_config.debounceMs) {
        LeaveCriticalSection(&g_cs);
        LogDebug("SPEECH_DBG", "Debounced duplicate speech (%lums < %dms)",
                 (unsigned long)(now - g_lastSpokenTick), g_config.debounceMs);
        return;
    }
    wcsncpy(g_lastSpoken, wideText, 1023);
    g_lastSpoken[1023] = 0;
    g_lastSpokenTick = now;

    if (interrupt) {
        g_qHead = g_qTail = g_qCount = 0;
    }
    if (g_qCount >= QUEUE_CAP) {
        LogWarn("Speech queue full (%d), dropping oldest entry", QUEUE_CAP);
        g_qHead = (g_qHead + 1) % QUEUE_CAP;
        g_qCount--;
    }

    SpeechItem& slot = g_queue[g_qTail];
    wcsncpy(slot.text, wideText, 1023);
    slot.text[1023] = 0;
    slot.interrupt = interrupt;
    slot.silenceOnly = false;
    g_qTail = (g_qTail + 1) % QUEUE_CAP;
    g_qCount++;
    LeaveCriticalSection(&g_cs);

    if (g_wakeEvent) SetEvent(g_wakeEvent);
}

void SpeechSpeakUtf8(const char* utf8Text, bool interrupt) {
    if (!utf8Text || !utf8Text[0]) return;
    wchar_t wbuf[1024];
    int n = MultiByteToWideChar(CP_UTF8, 0, utf8Text, -1, wbuf, 1024);
    if (n <= 0) {
        // Fallback to system ANSI codepage if non-UTF8
        n = MultiByteToWideChar(CP_ACP, 0, utf8Text, -1, wbuf, 1024);
    }
    if (n > 0) {
        LogEvent("SPEECH", "%s%s", interrupt ? "[INT] " : "[Q] ", utf8Text);
        SpeechSpeakWide(wbuf, interrupt);
    }
}

void SpeechSilence() {
    if (InterlockedCompareExchange(&g_running, 1, 1) != 1) return;
    EnterCriticalSection(&g_cs);
    g_qHead = g_qTail = g_qCount = 0;
    SpeechItem& slot = g_queue[g_qTail];
    slot.text[0] = 0;
    slot.interrupt = true;
    slot.silenceOnly = true;
    g_qTail = (g_qTail + 1) % QUEUE_CAP;
    g_qCount = 1;
    LeaveCriticalSection(&g_cs);
    if (g_wakeEvent) SetEvent(g_wakeEvent);
}

void SpeechRepeatLast() {
    wchar_t copy[1024] = {0};
    EnterCriticalSection(&g_cs);
    wcsncpy(copy, g_lastSpoken, 1023);
    g_lastSpokenTick = 0; // bypass debounce
    LeaveCriticalSection(&g_cs);
    if (copy[0]) {
        SpeechSpeakWide(copy, true);
    }
}

bool SpeechIsMuted() {
    return InterlockedCompareExchange(&g_muted, 0, 0) != 0;
}

void SpeechSetMuted(bool muted) {
    InterlockedExchange(&g_muted, muted ? 1 : 0);
    if (muted) SpeechSilence();
}

const char* SpeechGetBackendName() {
    return g_backendName;
}
