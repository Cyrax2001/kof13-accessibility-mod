#include "logger.h"
#include "config.h"
#include <stdio.h>
#include <stdarg.h>
#include <string.h>

static HANDLE g_logFile = INVALID_HANDLE_VALUE;
static CRITICAL_SECTION g_logCs;
static bool g_logCsInit = false;

// High-precision monotonic clock
static LARGE_INTEGER g_qpcFreq = {};
static LARGE_INTEGER g_qpcStart = {};
static DWORD g_tickStart = 0;

// Active UI scene/screen name
static char g_currentScene[64] = "boot";

// Flight recorder ring buffer (last 64 key events for crash / error post-mortem)
static const int FLIGHT_REC_CAP = 64;
static char g_flightRec[FLIGHT_REC_CAP][256];
static int  g_flightHead = 0;
static int  g_flightCount = 0;

// High-frequency spam throttle tracker
struct ThrottleSlot {
    char     tag[64];
    uint32_t windowCount;
    uint32_t totalCount;
};
static const int MAX_THROTTLE_SLOTS = 48;
static ThrottleSlot g_throttle[MAX_THROTTLE_SLOTS];
static int   g_throttleCount = 0;
static DWORD g_lastThrottleFlushTick = 0;

// Unhandled event deduplication tracker
struct UnhandledSlot {
    char     sig[128];
    uint32_t count;
};
static const int MAX_UNHANDLED_SLOTS = 96;
static UnhandledSlot g_unhandled[MAX_UNHANDLED_SLOTS];
static int g_unhandledCount = 0;

// Session telemetry counters
static volatile LONG g_statTotalLines  = 0;
static volatile LONG g_statGfxEvents   = 0;
static volatile LONG g_statExtCalls    = 0;
static volatile LONG g_statSpeeches    = 0;
static volatile LONG g_statStoryLines  = 0;
static volatile LONG g_statWarnings    = 0;
static volatile LONG g_statErrors      = 0;

// Previous Windows unhandled exception filter
static LPTOP_LEVEL_EXCEPTION_FILTER g_prevCrashFilter = nullptr;
static volatile LONG g_inCrashHandler = 0;
static volatile LONG g_exitSummaryPrinted = 0;

double LogGetElapsedMs() {
    if (g_qpcFreq.QuadPart > 0) {
        LARGE_INTEGER now;
        QueryPerformanceCounter(&now);
        return (double)(now.QuadPart - g_qpcStart.QuadPart) * 1000.0 / (double)g_qpcFreq.QuadPart;
    }
    return (double)(GetTickCount() - g_tickStart);
}

static void RecordFlightEntryLocked(const char* prefix, const char* msg) {
    DWORD dt = (DWORD)LogGetElapsedMs();
    _snprintf(g_flightRec[g_flightHead], sizeof(g_flightRec[0]) - 1,
              "+%08lums [T:%04X S:%s] [%s] %.180s",
              (unsigned long)dt, (unsigned)(GetCurrentThreadId() & 0xFFFF),
              g_currentScene, prefix, msg);
    g_flightRec[g_flightHead][sizeof(g_flightRec[0]) - 1] = '\0';
    g_flightHead = (g_flightHead + 1) % FLIGHT_REC_CAP;
    if (g_flightCount < FLIGHT_REC_CAP) g_flightCount++;
}

static void WriteRawBytesLocked(const char* data, DWORD len) {
    if (g_logFile != INVALID_HANDLE_VALUE && len > 0) {
        DWORD written = 0;
        WriteFile(g_logFile, data, len, &written, nullptr);
    }
}

static void WriteLineLocked(const char* prefix, const char* msg, bool recordFlight, bool forceFlush) {
    if (recordFlight) {
        RecordFlightEntryLocked(prefix, msg);
    }
    if (!g_config.enableLog || g_logFile == INVALID_HANDLE_VALUE) return;

    SYSTEMTIME st;
    GetLocalTime(&st);
    unsigned long dt = (unsigned long)LogGetElapsedMs();
    unsigned int tid = (unsigned int)(GetCurrentThreadId() & 0xFFFF);

    char line[2304];
    int n = _snprintf(line, sizeof(line) - 3,
                      "[%02u:%02u:%02u.%03u | +%08lums | T:%04X | S:%s] [%s] %s\r\n",
                      (unsigned)st.wHour, (unsigned)st.wMinute, (unsigned)st.wSecond, (unsigned)st.wMilliseconds,
                      dt, tid, g_currentScene, prefix, msg);
    if (n < 0 || n >= (int)(sizeof(line) - 3)) {
        n = (int)sizeof(line) - 3;
        line[n++] = '\r';
        line[n++] = '\n';
        line[n] = '\0';
    }
    WriteRawBytesLocked(line, (DWORD)n);
    InterlockedIncrement(&g_statTotalLines);

    if (forceFlush) {
        FlushFileBuffers(g_logFile);
    }
}

static void WriteLine(const char* prefix, const char* msg, bool recordFlight = false, bool forceFlush = false) {
    if (!g_logCsInit) return;
    EnterCriticalSection(&g_logCs);
    WriteLineLocked(prefix, msg, recordFlight, forceFlush);
    LeaveCriticalSection(&g_logCs);
}

// ============================================================================
// Crash / Unhandled Exception Handler (x86 registers, module+RVA, stack, flight recorder)
// ============================================================================
static void DescribeAddress(uintptr_t addr, char* out, size_t outSize) {
    HMODULE hMod = nullptr;
    if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           (LPCWSTR)addr, &hMod) && hMod) {
        wchar_t wPath[MAX_PATH] = {0};
        if (GetModuleFileNameW(hMod, wPath, MAX_PATH) > 0) {
            const wchar_t* baseName = wcsrchr(wPath, L'\\');
            baseName = baseName ? (baseName + 1) : wPath;
            char nameUtf8[128] = {0};
            WideCharToMultiByte(CP_UTF8, 0, baseName, -1, nameUtf8, sizeof(nameUtf8) - 1, nullptr, nullptr);
            uintptr_t rva = addr - (uintptr_t)hMod;
            _snprintf(out, outSize - 1, "%s+0x%08X", nameUtf8, (unsigned)rva);
            out[outSize - 1] = '\0';
            return;
        }
    }
    _snprintf(out, outSize - 1, "0x%08X (unknown)", (unsigned)addr);
    out[outSize - 1] = '\0';
}

static const char* ExceptionCodeName(DWORD code) {
    switch (code) {
        case EXCEPTION_ACCESS_VIOLATION:         return "ACCESS_VIOLATION";
        case EXCEPTION_ARRAY_BOUNDS_EXCEEDED:    return "ARRAY_BOUNDS_EXCEEDED";
        case EXCEPTION_DATATYPE_MISALIGNMENT:    return "DATATYPE_MISALIGNMENT";
        case EXCEPTION_FLT_DIVIDE_BY_ZERO:       return "FLT_DIVIDE_BY_ZERO";
        case EXCEPTION_ILLEGAL_INSTRUCTION:      return "ILLEGAL_INSTRUCTION";
        case EXCEPTION_IN_PAGE_ERROR:            return "IN_PAGE_ERROR";
        case EXCEPTION_INT_DIVIDE_BY_ZERO:       return "INT_DIVIDE_BY_ZERO";
        case EXCEPTION_PRIV_INSTRUCTION:         return "PRIV_INSTRUCTION";
        case EXCEPTION_STACK_OVERFLOW:           return "STACK_OVERFLOW";
        default:                                 return "UNKNOWN_EXCEPTION";
    }
}

static LONG WINAPI CrashExceptionFilter(EXCEPTION_POINTERS* ep) {
    if (InterlockedCompareExchange(&g_inCrashHandler, 1, 0) != 0) {
        return g_prevCrashFilter ? g_prevCrashFilter(ep) : EXCEPTION_CONTINUE_SEARCH;
    }

    if (g_logCsInit && ep && ep->ExceptionRecord && ep->ContextRecord) {
        EnterCriticalSection(&g_logCs);
        const EXCEPTION_RECORD* er = ep->ExceptionRecord;
        const CONTEXT* ctx = ep->ContextRecord;

        char loc[192];
        DescribeAddress((uintptr_t)er->ExceptionAddress, loc, sizeof(loc));

        WriteLineLocked("CRASH", "================================================================", false, false);
        char buf[512];
        _snprintf(buf, sizeof(buf) - 1, "FATAL EXCEPTION 0x%08X (%s) at 0x%08X [%s]",
                  (unsigned)er->ExceptionCode, ExceptionCodeName(er->ExceptionCode),
                  (unsigned)(uintptr_t)er->ExceptionAddress, loc);
        WriteLineLocked("CRASH", buf, false, false);

        if (er->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && er->NumberParameters >= 2) {
            const char* op = (er->ExceptionInformation[0] == 0) ? "READ" :
                             (er->ExceptionInformation[0] == 1) ? "WRITE" : "EXEC";
            _snprintf(buf, sizeof(buf) - 1, "Access violation detail: %s at address 0x%08X",
                      op, (unsigned)er->ExceptionInformation[1]);
            WriteLineLocked("CRASH", buf, false, false);
        }

        _snprintf(buf, sizeof(buf) - 1,
                  "Regs: EAX=0x%08X EBX=0x%08X ECX=0x%08X EDX=0x%08X",
                  (unsigned)ctx->Eax, (unsigned)ctx->Ebx, (unsigned)ctx->Ecx, (unsigned)ctx->Edx);
        WriteLineLocked("CRASH", buf, false, false);

        _snprintf(buf, sizeof(buf) - 1,
                  "Regs: ESI=0x%08X EDI=0x%08X EBP=0x%08X ESP=0x%08X EIP=0x%08X EFLAGS=0x%08X",
                  (unsigned)ctx->Esi, (unsigned)ctx->Edi, (unsigned)ctx->Ebp,
                  (unsigned)ctx->Esp, (unsigned)ctx->Eip, (unsigned)ctx->EFlags);
        WriteLineLocked("CRASH", buf, false, false);

        // Dump top 16 stack dwords + symbol resolution for plausible return addresses
        if (ctx->Esp >= 0x10000 && !IsBadReadPtr((const void*)ctx->Esp, 64)) {
            const uint32_t* sp = (const uint32_t*)ctx->Esp;
            WriteLineLocked("CRASH", "Stack dump (top 16 dwords):", false, false);
            for (int i = 0; i < 16; i++) {
                char sym[160] = {0};
                if (sp[i] >= 0x00400000) DescribeAddress((uintptr_t)sp[i], sym, sizeof(sym));
                _snprintf(buf, sizeof(buf) - 1, "  [ESP+0x%02X] = 0x%08X  %s",
                          i * 4, (unsigned)sp[i], sym);
                WriteLineLocked("CRASH", buf, false, false);
            }
        }

        // Dump black-box flight recorder
        WriteLineLocked("CRASH", "--- Flight Recorder (last events before crash) ---", false, false);
        int start = (g_flightCount < FLIGHT_REC_CAP) ? 0 : g_flightHead;
        for (int i = 0; i < g_flightCount; i++) {
            int idx = (start + i) % FLIGHT_REC_CAP;
            WriteLineLocked("CRASH", g_flightRec[idx], false, false);
        }
        WriteLineLocked("CRASH", "================================================================", false, true);
        LeaveCriticalSection(&g_logCs);
    }

    return g_prevCrashFilter ? g_prevCrashFilter(ep) : EXCEPTION_CONTINUE_SEARCH;
}

// ============================================================================
// Public Lifecycle & Diagnostic API
// ============================================================================
void LogInit(const wchar_t* logPath) {
    if (!g_logCsInit) {
        InitializeCriticalSection(&g_logCs);
        g_logCsInit = true;
    }
    QueryPerformanceFrequency(&g_qpcFreq);
    QueryPerformanceCounter(&g_qpcStart);
    g_tickStart = GetTickCount();
    g_lastThrottleFlushTick = g_tickStart;

    g_flightHead = 0;
    g_flightCount = 0;
    g_throttleCount = 0;
    g_unhandledCount = 0;
    InterlockedExchange(&g_exitSummaryPrinted, 0);
    strcpy(g_currentScene, "boot");

    if (!g_config.enableLog) return;

    EnterCriticalSection(&g_logCs);
    if (g_logFile != INVALID_HANDLE_VALUE) {
        CloseHandle(g_logFile);
        g_logFile = INVALID_HANDLE_VALUE;
    }

    // Rotate previous session log to kof13_a11y.prev.log so no session is accidentally lost
    if (logPath && GetFileAttributesW(logPath) != INVALID_FILE_ATTRIBUTES) {
        wchar_t prevPath[MAX_PATH] = {0};
        wcsncpy(prevPath, logPath, MAX_PATH - 12);
        wchar_t* dot = wcsrchr(prevPath, L'.');
        if (dot) wcscpy(dot, L".prev.log");
        else wcscat(prevPath, L".prev.log");
        MoveFileExW(logPath, prevPath, MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED);
    }

    g_logFile = CreateFileW(logPath, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                            nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (g_logFile != INVALID_HANDLE_VALUE) {
        const unsigned char bom[3] = {0xEF, 0xBB, 0xBF};
        WriteRawBytesLocked((const char*)bom, 3);
    }
    LeaveCriticalSection(&g_logCs);

    g_prevCrashFilter = SetUnhandledExceptionFilter(CrashExceptionFilter);
}

void LogShutdown() {
    if (!g_logCsInit) return;
    if (InterlockedCompareExchange(&g_exitSummaryPrinted, 1, 0) == 0) {
        LogThrottleFlush(true);
        LogPrintSessionSummary();
    }
    if (g_prevCrashFilter) {
        SetUnhandledExceptionFilter(g_prevCrashFilter);
        g_prevCrashFilter = nullptr;
    }
    EnterCriticalSection(&g_logCs);
    if (g_logFile != INVALID_HANDLE_VALUE) {
        FlushFileBuffers(g_logFile);
        CloseHandle(g_logFile);
        g_logFile = INVALID_HANDLE_VALUE;
    }
    LeaveCriticalSection(&g_logCs);
}

// Lock-safe summary flush for ExitProcess / DLL_PROCESS_DETACH (lpvReserved != NULL)
// or right when the user confirms "Exit Game" before the process terminates.
void LogShutdownOnProcessExit() {
    if (!g_logCsInit || !g_config.enableLog || g_logFile == INVALID_HANDLE_VALUE) return;
    if (InterlockedCompareExchange(&g_exitSummaryPrinted, 1, 0) != 0) return;
    if (!TryEnterCriticalSection(&g_logCs)) return;
    LeaveCriticalSection(&g_logCs);
    LogThrottleFlush(true);
    LogPrintSessionSummary();
    if (TryEnterCriticalSection(&g_logCs)) {
        if (g_logFile != INVALID_HANDLE_VALUE) {
            FlushFileBuffers(g_logFile);
        }
        LeaveCriticalSection(&g_logCs);
    }
}

void LogFlush() {
    if (!g_logCsInit) return;
    LogThrottleFlush(false);
    EnterCriticalSection(&g_logCs);
    if (g_logFile != INVALID_HANDLE_VALUE) {
        FlushFileBuffers(g_logFile);
    }
    LeaveCriticalSection(&g_logCs);
}

void LogSetScene(const char* sceneName) {
    if (!sceneName || !sceneName[0] || !g_logCsInit) return;
    EnterCriticalSection(&g_logCs);
    if (strcmp(g_currentScene, sceneName) != 0) {
        char msg[192];
        _snprintf(msg, sizeof(msg) - 1, "Scene transition: %s -> %s", g_currentScene, sceneName);
        msg[sizeof(msg) - 1] = '\0';
        strncpy(g_currentScene, sceneName, sizeof(g_currentScene) - 1);
        g_currentScene[sizeof(g_currentScene) - 1] = '\0';
        WriteLineLocked("STATE", msg, true, false);
    }
    LeaveCriticalSection(&g_logCs);
}

const char* LogGetScene() {
    return g_currentScene;
}

void LogEnvironmentInfo(uintptr_t exeBase, uintptr_t modBase) {
    SYSTEMTIME st;
    GetLocalTime(&st);
    LogInfo("Session started: %04u-%02u-%02u %02u:%02u:%02u | PID=%lu | MainTID=0x%04X",
            (unsigned)st.wYear, (unsigned)st.wMonth, (unsigned)st.wDay,
            (unsigned)st.wHour, (unsigned)st.wMinute, (unsigned)st.wSecond,
            (unsigned long)GetCurrentProcessId(), (unsigned)(GetCurrentThreadId() & 0xFFFF));
    LogInfo("Modules: kofxiii.exe=0x%08X | dinput8.dll(mod)=0x%08X", (unsigned)exeBase, (unsigned)modBase);
    LogInfo("Config: LogLevel=%d | ExtIF=%d | Trans=%d | Braille=%d | Descs=%d | Numpad=%d | Debounce=%dms | Backend=%s",
            g_config.logLevel,
            g_config.logExternalInterface ? 1 : 0,
            g_config.logTranslations ? 1 : 0,
            g_config.enableBraille ? 1 : 0,
            g_config.readDescriptions ? 1 : 0,
            g_config.numpadNotation ? 1 : 0,
            g_config.debounceMs,
            g_config.backend);
}

__declspec(noinline) void LogInfo(const char* fmt, ...) {
    if (!g_config.enableLog) return;
    char buf[1800];
    va_list ap;
    va_start(ap, fmt);
    _vsnprintf(buf, sizeof(buf) - 1, fmt, ap);
    buf[sizeof(buf) - 1] = '\0';
    va_end(ap);
    WriteLine("INFO", buf, true, false);
}

__declspec(noinline) void LogWarn(const char* fmt, ...) {
    InterlockedIncrement(&g_statWarnings);
    char buf[1800];
    va_list ap;
    va_start(ap, fmt);
    _vsnprintf(buf, sizeof(buf) - 1, fmt, ap);
    buf[sizeof(buf) - 1] = '\0';
    va_end(ap);
    WriteLine("WARN", buf, true, true);
}

__declspec(noinline) void LogError(const char* fmt, ...) {
    InterlockedIncrement(&g_statErrors);
    char buf[1800];
    va_list ap;
    va_start(ap, fmt);
    _vsnprintf(buf, sizeof(buf) - 1, fmt, ap);
    buf[sizeof(buf) - 1] = '\0';
    va_end(ap);
    WriteLine("ERROR", buf, true, true);
}

__declspec(noinline) void LogEvent(const char* category, const char* fmt, ...) {
    if (!category) return;
    if (strcmp(category, "GFX_EVT") == 0) {
        InterlockedIncrement(&g_statGfxEvents);
        if (g_config.logLevel < LOG_LEVEL_STANDARD) return;
    } else if (strcmp(category, "EXT_IF") == 0) {
        InterlockedIncrement(&g_statExtCalls);
        if (g_config.logLevel < LOG_LEVEL_VERBOSE && !g_config.logExternalInterface) return;
    } else if (strcmp(category, "SPEECH") == 0) {
        InterlockedIncrement(&g_statSpeeches);
    } else if (strcmp(category, "STORY") == 0) {
        InterlockedIncrement(&g_statStoryLines);
    }

    if (!g_config.enableLog) return;
    char buf[1800];
    va_list ap;
    va_start(ap, fmt);
    _vsnprintf(buf, sizeof(buf) - 1, fmt, ap);
    buf[sizeof(buf) - 1] = '\0';
    va_end(ap);

    bool record = (strcmp(category, "GFX_EVT") == 0 ||
                   strcmp(category, "SPEECH") == 0 ||
                   strcmp(category, "STORY") == 0 ||
                   strcmp(category, "STATE") == 0);
    WriteLine(category, buf, record, false);
}

__declspec(noinline) void LogDebug(const char* category, const char* fmt, ...) {
    if (!g_config.enableLog || g_config.logLevel < LOG_LEVEL_VERBOSE) return;
    char buf[1800];
    va_list ap;
    va_start(ap, fmt);
    _vsnprintf(buf, sizeof(buf) - 1, fmt, ap);
    buf[sizeof(buf) - 1] = '\0';
    va_end(ap);
    WriteLine(category ? category : "DEBUG", buf, false, false);
}

void LogThrottleRecord(const char* sourceTag, const char* eventName) {
    if (!g_logCsInit || !eventName || !eventName[0]) return;
    char key[64];
    if (sourceTag && sourceTag[0]) _snprintf(key, sizeof(key) - 1, "%s:%s", sourceTag, eventName);
    else                           strncpy(key, eventName, sizeof(key) - 1);
    key[sizeof(key) - 1] = '\0';

    EnterCriticalSection(&g_logCs);
    for (int i = 0; i < g_throttleCount; i++) {
        if (strcmp(g_throttle[i].tag, key) == 0) {
            g_throttle[i].windowCount++;
            g_throttle[i].totalCount++;
            LeaveCriticalSection(&g_logCs);
            return;
        }
    }
    if (g_throttleCount < MAX_THROTTLE_SLOTS) {
        strncpy(g_throttle[g_throttleCount].tag, key, sizeof(g_throttle[0].tag) - 1);
        g_throttle[g_throttleCount].tag[sizeof(g_throttle[0].tag) - 1] = '\0';
        g_throttle[g_throttleCount].windowCount = 1;
        g_throttle[g_throttleCount].totalCount = 1;
        g_throttleCount++;
    }
    LeaveCriticalSection(&g_logCs);
}

void LogThrottleFlush(bool force) {
    if (!g_logCsInit || !g_config.enableLog) return;
    DWORD now = GetTickCount();
    EnterCriticalSection(&g_logCs);
    if (!force && (now - g_lastThrottleFlushTick) < 15000) {
        LeaveCriticalSection(&g_logCs);
        return;
    }
    g_lastThrottleFlushTick = now;

    char summary[1600];
    summary[0] = '\0';
    size_t pos = 0;
    int active = 0;
    for (int i = 0; i < g_throttleCount && pos + 80 < sizeof(summary); i++) {
        if (g_throttle[i].windowCount > 0) {
            if (active > 0) pos += _snprintf(summary + pos, sizeof(summary) - pos, ", ");
            pos += _snprintf(summary + pos, sizeof(summary) - pos, "%s=%u",
                             g_throttle[i].tag, (unsigned)g_throttle[i].windowCount);
            g_throttle[i].windowCount = 0;
            active++;
        }
    }
    if (active > 0) {
        char line[1700];
        _snprintf(line, sizeof(line) - 1, "Suppressed high-frequency events: %s", summary);
        line[sizeof(line) - 1] = '\0';
        WriteLineLocked("THROTTLE", line, false, false);
    }
    LeaveCriticalSection(&g_logCs);
}

void LogUnhandledEvent(const char* nodeName, const char* eventName, const char* argsSummary) {
    if (!g_logCsInit || !nodeName || !eventName || g_config.logLevel < LOG_LEVEL_STANDARD) return;
    char sig[128];
    _snprintf(sig, sizeof(sig) - 1, "%s::%s", nodeName, eventName);
    sig[sizeof(sig) - 1] = '\0';

    EnterCriticalSection(&g_logCs);
    int found = -1;
    for (int i = 0; i < g_unhandledCount; i++) {
        if (strcmp(g_unhandled[i].sig, sig) == 0) {
            found = i;
            g_unhandled[i].count++;
            break;
        }
    }
    if (found < 0 && g_unhandledCount < MAX_UNHANDLED_SLOTS) {
        found = g_unhandledCount++;
        strncpy(g_unhandled[found].sig, sig, sizeof(g_unhandled[0].sig) - 1);
        g_unhandled[found].sig[sizeof(g_unhandled[0].sig) - 1] = '\0';
        g_unhandled[found].count = 1;
    }

    // Log first 3 occurrences in full detail so new/missing events stand out without flooding
    if (found >= 0 && g_unhandled[found].count <= 3) {
        char buf[1200];
        _snprintf(buf, sizeof(buf) - 1, "[%s] %s(%s) [seen #%u]",
                  nodeName, eventName, argsSummary ? argsSummary : "", (unsigned)g_unhandled[found].count);
        buf[sizeof(buf) - 1] = '\0';
        WriteLineLocked("UNHANDLED", buf, false, false);
    }
    LeaveCriticalSection(&g_logCs);
}

void LogPerfWarning(const char* opName, double elapsedMs, const char* detail) {
    if (!g_config.enableLog || elapsedMs < 25.0) return;
    char buf[512];
    if (detail && detail[0]) {
        _snprintf(buf, sizeof(buf) - 1, "Slow %s: %.2f ms (%s)", opName, elapsedMs, detail);
    } else {
        _snprintf(buf, sizeof(buf) - 1, "Slow %s: %.2f ms", opName, elapsedMs);
    }
    buf[sizeof(buf) - 1] = '\0';
    WriteLine("PERF", buf, false, false);
}

void LogDumpFlightRecorder(const char* reason) {
    if (!g_logCsInit || !g_config.enableLog) return;
    EnterCriticalSection(&g_logCs);
    char hdr[256];
    _snprintf(hdr, sizeof(hdr) - 1, "=== Flight Recorder Snapshot (%s, %d entries) ===",
              reason ? reason : "manual", g_flightCount);
    WriteLineLocked("DIAG", hdr, false, false);
    int start = (g_flightCount < FLIGHT_REC_CAP) ? 0 : g_flightHead;
    for (int i = 0; i < g_flightCount; i++) {
        int idx = (start + i) % FLIGHT_REC_CAP;
        WriteLineLocked("DIAG", g_flightRec[idx], false, false);
    }
    WriteLineLocked("DIAG", "=== End Flight Recorder ===", false, true);
    LeaveCriticalSection(&g_logCs);
}

void LogPrintSessionSummary() {
    if (!g_logCsInit || !g_config.enableLog) return;
    EnterCriticalSection(&g_logCs);
    char buf[1024];
    WriteLineLocked("SUMMARY", "==================== SESSION DIAGNOSTIC SUMMARY ====================", false, false);
    _snprintf(buf, sizeof(buf) - 1,
              "Uptime=%.1fs | Lines=%ld | GfxEvents=%ld | ExtCalls=%ld | Speeches=%ld | StoryLines=%ld | Warnings=%ld | Errors=%ld",
              LogGetElapsedMs() / 1000.0,
              (long)g_statTotalLines, (long)g_statGfxEvents, (long)g_statExtCalls,
              (long)g_statSpeeches, (long)g_statStoryLines, (long)g_statWarnings, (long)g_statErrors);
    WriteLineLocked("SUMMARY", buf, false, false);

    if (g_throttleCount > 0) {
        char tbuf[1500];
        tbuf[0] = '\0';
        size_t pos = 0;
        for (int i = 0; i < g_throttleCount && pos + 80 < sizeof(tbuf); i++) {
            if (i > 0) pos += _snprintf(tbuf + pos, sizeof(tbuf) - pos, ", ");
            pos += _snprintf(tbuf + pos, sizeof(tbuf) - pos, "%s=%u", g_throttle[i].tag, (unsigned)g_throttle[i].totalCount);
        }
        _snprintf(buf, sizeof(buf) - 1, "Total suppressed spam: %s", tbuf);
        WriteLineLocked("SUMMARY", buf, false, false);
    }

    if (g_unhandledCount > 0) {
        _snprintf(buf, sizeof(buf) - 1, "Distinct unhandled (node::event) signatures seen: %d", g_unhandledCount);
        WriteLineLocked("SUMMARY", buf, false, false);
        int limit = (g_unhandledCount < 30) ? g_unhandledCount : 30;
        for (int i = 0; i < limit; i++) {
            _snprintf(buf, sizeof(buf) - 1, "  unhandled: %s (%ux)", g_unhandled[i].sig, (unsigned)g_unhandled[i].count);
            WriteLineLocked("SUMMARY", buf, false, false);
        }
    }
    WriteLineLocked("SUMMARY", "====================================================================", false, true);
    LeaveCriticalSection(&g_logCs);
}
