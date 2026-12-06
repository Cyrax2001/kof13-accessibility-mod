#pragma once
#include <stdint.h>

// Scaleform GFx 3.x Value (verified 16-byte stride at 0x00538471)
#pragma pack(push, 8)
struct GFxValue {
    uint32_t type; // 0=Undef, 1=Null, 2=Bool, 3=Number(double), 4=String(utf8), 5=StringW
    uint32_t pad;
    union {
        double         nValue;
        bool           bValue;
        const char*    pString;
        const wchar_t* pStringW;
        uintptr_t      rawPtr;
    };
};
#pragma pack(pop)
static_assert(sizeof(GFxValue) == 16, "GFxValue must be 16 bytes");

void UiReaderReset();

// Called once per real destination GfxNode (after GFxMovieView::IsAvailable check)
// Returns true if the event was recognized/handled (false triggers deduplicated [UNHANDLED] log)
bool UiReaderOnGfxEvent(const char* nodeName, const char* eventName,
                        const GFxValue* pArgs, uint32_t numArgs);

// Lightweight non-logged callback for selected high-frequency HUD events (Practice ScoreBoard & Combo)
void UiReaderOnHighFreqGfxEvent(const char* eventName,
                                const GFxValue* pArgs, uint32_t numArgs);

// Called from ExternalInterfaceHandler::Callback for relevant Flash->Lua calls
void UiReaderOnExternalInterface(const char* methodName,
                                 const GFxValue* pArgs, uint32_t argCount);
// Called right after ExternalInterfaceHandler::Callback finishes with the captured return value (Phase 7)
void UiReaderOnExternalInterfaceResult(const char* methodName,
                                       const GFxValue* pArgs, uint32_t argCount,
                                       const GFxValue* pRetVal, const char* retStrUtf8);

// Called from Translator::Translate for game-initiated localization lookups (e.g., Story cutscenes)
void UiReaderOnTranslation(const char* key, const char* translatedUtf8);

// Called from Translator::TranslateMovieCaption (0x000A5D40) for pre-rendered WMV cutscene subtitles
void UiReaderOnMovieCaption(const char* fullPath, const char* captionUtf8);
void UiReaderResetMovieCaptions();

// Called from BuildActiveMissionText (0x00051B00) when the game formats the real active Arcade/Story mission
void UiReaderOnBattleMissionText(const char* formattedMissionUtf8);

// Periodic ~25ms tick from background thread (flushes timed story speaker+line combiner)
void UiReaderTick();

// Called on hotkey F6: reads current active mission/trial/command-list/menu context
void UiReaderSpeakCurrentContext();
