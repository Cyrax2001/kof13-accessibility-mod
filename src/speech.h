#pragma once
#include <windows.h>

enum SpeechBackendType {
    BACKEND_NONE = 0,
    BACKEND_TOLK,
    BACKEND_NVDA,
    BACKEND_JAWS,
    BACKEND_SAPI
};

bool SpeechInit(const wchar_t* gameDir);
void SpeechShutdown();

// Speak UTF-8 text via active screen reader / speech backend.
void SpeechSpeakUtf8(const char* utf8Text, bool interrupt = true);
void SpeechSpeakWide(const wchar_t* wideText, bool interrupt = true);
void SpeechSilence();
void SpeechRepeatLast();

bool SpeechIsMuted();
void SpeechSetMuted(bool muted);
const char* SpeechGetBackendName();
