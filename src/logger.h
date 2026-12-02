#pragma once
#include <windows.h>
#include <stdint.h>

// Log verbosity levels (configurable in kof13_a11y.ini [Debug] LogLevel=0..3)
// 0 = ERRORS/WARN/INFO/SPEECH/STORY only
// 1 = Standard (+ GFX_EVT, STATE, UNHANDLED, THROTTLE summaries) [default]
// 2 = Verbose  (+ EXT_IF, PERF, debounce/queue traces)
// 3 = Trace    (+ raw TRANS, full unfiltered diagnostics)
enum LogLevel {
    LOG_LEVEL_MINIMAL  = 0,
    LOG_LEVEL_STANDARD = 1,
    LOG_LEVEL_VERBOSE  = 2,
    LOG_LEVEL_TRACE    = 3
};

void LogInit(const wchar_t* logPath);
void LogShutdown();
void LogShutdownOnProcessExit();
void LogFlush();

// Updates active scene/screen label printed in every log line & records [STATE] transition
void LogSetScene(const char* sceneName);
const char* LogGetScene();

// Core logging primitives (noinline required so MSVC va_start always reads caller stack frame)
__declspec(noinline) void LogInfo(const char* fmt, ...);
__declspec(noinline) void LogWarn(const char* fmt, ...);
__declspec(noinline) void LogError(const char* fmt, ...);
__declspec(noinline) void LogEvent(const char* category, const char* fmt, ...);
__declspec(noinline) void LogDebug(const char* category, const char* fmt, ...);

// Diagnostic helpers
void LogEnvironmentInfo(uintptr_t exeBase, uintptr_t modBase);
void LogThrottleRecord(const char* sourceTag, const char* eventName);
void LogThrottleFlush(bool force = false);
void LogUnhandledEvent(const char* nodeName, const char* eventName, const char* argsSummary);
void LogPerfWarning(const char* opName, double elapsedMs, const char* detail = nullptr);
void LogDumpFlightRecorder(const char* reason);
void LogPrintSessionSummary();

// High-precision monotonic timer helpers (milliseconds)
double LogGetElapsedMs();
