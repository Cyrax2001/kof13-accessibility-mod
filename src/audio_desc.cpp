#include "audio_desc.h"
#include "i18n.h"
#include "speech.h"
#include "config.h"
#include "logger.h"
#include "ui_reader.h"
#include <stdint.h>
#include <string.h>
#include <stdio.h>

namespace {

static CRITICAL_SECTION g_adCs;
static bool             g_adCsInit = false;

// Character Select cursor-settle state
static int   g_csPendingCharId  = -1;
static int   g_csLastCharId     = -1;
static bool  g_csPendingSpoken  = true;
static DWORD g_csCursorSetMs    = 0;
static constexpr DWORD kCharSelectDelayMs = 360;

// Stage Select cursor-settle state
static int   g_stPendingStageId = -1;
static int   g_stLastStageId    = -1;
static bool  g_stPendingSpoken  = true;
static DWORD g_stCursorSetMs    = 0;
static constexpr DWORD kStageSelectDelayMs = 360;

// Active WMV Movie playback state
static void*                g_activePlayer    = nullptr;
static const MovieAdScript* g_activeScript    = nullptr;
static char                 g_activeMovieName[64] = {0};
static bool                 g_movieOpen       = false;
static bool                 g_moviePlaying    = false;
static DWORD                g_movieOpenMs     = 0;
static DWORD                g_movieStartMs    = 0;
static DWORD                g_lastCueSpokenMs = 0;
static int                  g_nextCueIndex    = 0;

static const MovieAdScript* FindScriptForMovie(const char* rawName) {
    if (!rawName || !rawName[0]) return nullptr;
    const char* base = rawName;
    const char* slash = strrchr(base, '/');
    if (slash && slash[1]) base = slash + 1;
    const char* bslash = strrchr(base, '\\');
    if (bslash && bslash[1]) base = bslash + 1;

    char clean[64];
    strncpy(clean, base, sizeof(clean) - 1);
    clean[sizeof(clean) - 1] = '\0';
    char* dot = strrchr(clean, '.');
    if (dot) *dot = '\0';

    return AudioDescFindMovieScript(clean);
}

} // namespace

void AudioDescInit() {
    if (!g_adCsInit) {
        InitializeCriticalSection(&g_adCs);
        g_adCsInit = true;
    }
    EnterCriticalSection(&g_adCs);
    g_csPendingCharId  = -1;
    g_csLastCharId     = -1;
    g_csPendingSpoken  = true;
    g_csCursorSetMs    = 0;
    g_stPendingStageId = -1;
    g_stLastStageId    = -1;
    g_stPendingSpoken  = true;
    g_stCursorSetMs    = 0;
    g_activePlayer     = nullptr;
    g_activeScript     = nullptr;
    g_activeMovieName[0] = '\0';
    g_movieOpen        = false;
    g_moviePlaying     = false;
    g_movieOpenMs      = 0;
    g_movieStartMs     = 0;
    g_lastCueSpokenMs  = 0;
    g_nextCueIndex     = 0;
    LeaveCriticalSection(&g_adCs);
}

void AudioDescShutdown() {
    if (g_adCsInit) {
        DeleteCriticalSection(&g_adCs);
        g_adCsInit = false;
    }
}

const char* AudioDescGetCharacterText(int charId) {
    return I18nCharAd(charId);
}

void AudioDescOnCharSelectCursor(int charId) {
    if (!g_adCsInit) return;
    EnterCriticalSection(&g_adCs);
    g_csLastCharId     = charId;
    g_stPendingStageId = -1;
    g_stPendingSpoken  = true;
    if (charId >= 0 && charId < kCharAdCount && g_config.audioDescEnabled && g_config.audioDescCharacters) {
        g_csPendingCharId = charId;
        g_csPendingSpoken = false;
        g_csCursorSetMs   = GetTickCount();
    } else {
        g_csPendingCharId = -1;
        g_csPendingSpoken = true;
    }
    LeaveCriticalSection(&g_adCs);
}

void AudioDescCancelCharSelect() {
    if (!g_adCsInit) return;
    EnterCriticalSection(&g_adCs);
    g_csPendingCharId = -1;
    g_csPendingSpoken = true;
    LeaveCriticalSection(&g_adCs);
}

bool AudioDescSpeakCurrentCharacterNow() {
    if (!g_adCsInit) return false;
    int cid = -1;
    EnterCriticalSection(&g_adCs);
    cid = g_csLastCharId;
    g_csPendingSpoken = true;
    LeaveCriticalSection(&g_adCs);

    const char* desc = AudioDescGetCharacterText(cid);
    if (!desc || !desc[0]) return false;
    SpeechSpeakUtf8(desc, false);
    return true;
}

const char* AudioDescGetStageText(int stageId) {
    if (stageId < 6 || stageId > 28) return nullptr;
    return I18nStageAd(stageId - 6);
}

void AudioDescOnStageSelectCursor(int stageId) {
    if (!g_adCsInit) return;
    EnterCriticalSection(&g_adCs);
    g_stLastStageId   = stageId;
    g_csPendingCharId = -1;
    g_csPendingSpoken = true;
    if (stageId >= 6 && stageId <= 28 && g_config.audioDescEnabled && g_config.audioDescStages) {
        g_stPendingStageId = stageId;
        g_stPendingSpoken  = false;
        g_stCursorSetMs    = GetTickCount();
    } else {
        g_stPendingStageId = -1;
        g_stPendingSpoken  = true;
    }
    LeaveCriticalSection(&g_adCs);
}

void AudioDescCancelStageSelect() {
    if (!g_adCsInit) return;
    EnterCriticalSection(&g_adCs);
    g_stPendingStageId = -1;
    g_stPendingSpoken  = true;
    LeaveCriticalSection(&g_adCs);
}

bool AudioDescSpeakCurrentStageNow() {
    if (!g_adCsInit) return false;
    int sid = -1;
    EnterCriticalSection(&g_adCs);
    sid = g_stLastStageId;
    g_stPendingSpoken = true;
    LeaveCriticalSection(&g_adCs);

    const char* desc = AudioDescGetStageText(sid);
    if (!desc || !desc[0]) return false;
    SpeechSpeakUtf8(desc, false);
    return true;
}

void AudioDescOnMovieOpen(void* pPlayer, const char* movieName) {
    if (!g_adCsInit) return;
    const char* safeName = (movieName && movieName[0]) ? movieName : "(unknown)";
    const MovieAdScript* script = FindScriptForMovie(safeName);

    EnterCriticalSection(&g_adCs);
    g_activePlayer    = pPlayer;
    g_activeScript    = script;
    strncpy(g_activeMovieName, safeName, sizeof(g_activeMovieName) - 1);
    g_activeMovieName[sizeof(g_activeMovieName) - 1] = '\0';
    g_movieOpen       = true;
    g_moviePlaying    = false;
    g_movieOpenMs     = GetTickCount();
    g_movieStartMs    = g_movieOpenMs;
    g_lastCueSpokenMs = 0;
    g_nextCueIndex    = 0;
    LeaveCriticalSection(&g_adCs);

    UiReaderResetMovieCaptions();

    LogEvent("AD", "Movie OPEN: \"%s\" player=0x%08X script=%s (%d cues)",
             safeName, (unsigned)(uintptr_t)pPlayer,
             script ? script->movieName : "NONE",
             script ? script->cueCount : 0);
}

void AudioDescOnMoviePlay(void* pPlayer) {
    if (!g_adCsInit) return;
    bool started = false;
    char nameCopy[64] = {0};
    int immediateCueId = -1;

    EnterCriticalSection(&g_adCs);
    if (g_movieOpen && (!g_activePlayer || g_activePlayer == pPlayer)) {
        if (!g_moviePlaying) {
            g_moviePlaying = true;
            g_movieStartMs = GetTickCount();
            started = true;
            strncpy(nameCopy, g_activeMovieName, sizeof(nameCopy) - 1);
            if (g_config.audioDescEnabled && g_config.audioDescMovies &&
                g_activeScript && g_nextCueIndex < g_activeScript->cueCount &&
                g_activeScript->cues[g_nextCueIndex].timeMs == 0) {
                immediateCueId = g_activeScript->cues[g_nextCueIndex].cueId;
                g_nextCueIndex++;
                g_lastCueSpokenMs = g_movieStartMs;
            }
        }
    }
    LeaveCriticalSection(&g_adCs);

    if (started) {
        LogEvent("AD", "Movie PLAY: \"%s\" player=0x%08X", nameCopy, (unsigned)(uintptr_t)pPlayer);
        if (immediateCueId >= 0) {
            const char* cueTxt = I18nMovieCue(immediateCueId);
            if (cueTxt && cueTxt[0]) {
                LogEvent("AD", "Movie CUE #0 @0ms");
                SpeechSpeakUtf8(cueTxt, false);
            }
        }
    }
}

void AudioDescOnMovieClose(void* pPlayer) {
    if (!g_adCsInit) return;
    bool wasActive = false;
    bool shouldSilence = false;
    char nameCopy[64] = {0};
    DWORD now = GetTickCount();

    EnterCriticalSection(&g_adCs);
    if (g_movieOpen && (!g_activePlayer || !pPlayer || g_activePlayer == pPlayer)) {
        wasActive = true;
        strncpy(nameCopy, g_activeMovieName, sizeof(nameCopy) - 1);
        if (g_activeScript && g_lastCueSpokenMs != 0 && (now - g_lastCueSpokenMs) < 12000) {
            shouldSilence = true;
        }
        g_activePlayer       = nullptr;
        g_activeScript       = nullptr;
        g_activeMovieName[0] = '\0';
        g_movieOpen          = false;
        g_moviePlaying       = false;
        g_nextCueIndex       = 0;
    }
    LeaveCriticalSection(&g_adCs);

    if (wasActive) {
        UiReaderResetMovieCaptions();
        LogEvent("AD", "Movie CLOSE: \"%s\" player=0x%08X", nameCopy, (unsigned)(uintptr_t)pPlayer);
        if (shouldSilence) {
            SpeechSilence();
        }
    }
}

bool AudioDescIsMovieActive() {
    if (!g_adCsInit) return false;
    EnterCriticalSection(&g_adCs);
    bool active = g_movieOpen;
    LeaveCriticalSection(&g_adCs);
    return active;
}

bool AudioDescShouldQueueSubtitles() {
    if (!g_adCsInit) return false;
    if (!g_config.audioDescEnabled || !g_config.audioDescMovies) return false;
    EnterCriticalSection(&g_adCs);
    bool shouldQueue = (g_movieOpen && g_activeScript != nullptr);
    LeaveCriticalSection(&g_adCs);
    return shouldQueue;
}

void AudioDescTick() {
    if (!g_adCsInit) return;
    if (!g_config.audioDescEnabled) return;

    DWORD now = GetTickCount();

    // 1. Character Select cursor-settle description
    if (g_config.audioDescCharacters) {
        int spokenId = -1;

        EnterCriticalSection(&g_adCs);
        if (!g_csPendingSpoken && g_csPendingCharId >= 0 && g_csPendingCharId < kCharAdCount) {
            if ((now - g_csCursorSetMs) >= kCharSelectDelayMs) {
                spokenId = g_csPendingCharId;
                g_csPendingSpoken = true;
            }
        }
        LeaveCriticalSection(&g_adCs);

        if (spokenId >= 0) {
            const char* charDescToSpeak = I18nCharAd(spokenId);
            if (charDescToSpeak && charDescToSpeak[0]) {
                LogEvent("AD", "CharSelect desc id=0x%02X", spokenId);
                SpeechSpeakUtf8(charDescToSpeak, false);
            }
        }
    }

    // 1b. Stage Select cursor-settle description
    if (g_config.audioDescStages) {
        int spokenStageId = -1;

        EnterCriticalSection(&g_adCs);
        if (!g_stPendingSpoken && g_stPendingStageId >= 6 && g_stPendingStageId <= 28) {
            if ((now - g_stCursorSetMs) >= kStageSelectDelayMs) {
                spokenStageId = g_stPendingStageId;
                g_stPendingSpoken = true;
            }
        }
        LeaveCriticalSection(&g_adCs);

        if (spokenStageId >= 6 && spokenStageId <= 28) {
            const char* stageDescToSpeak = I18nStageAd(spokenStageId - 6);
            if (stageDescToSpeak && stageDescToSpeak[0]) {
                LogEvent("AD", "StageSelect desc id=0x%02X", spokenStageId);
                SpeechSpeakUtf8(stageDescToSpeak, false);
            }
        }
    }

    // 2. Active WMV Movie timed audio description cues
    if (g_config.audioDescMovies) {
        int cueFlatId = -1;
        int cueIdx = -1;
        uint32_t cueTimeMs = 0;

        EnterCriticalSection(&g_adCs);
        if (g_movieOpen && g_activeScript) {
            if (!g_moviePlaying && (now - g_movieOpenMs) >= 250) {
                g_moviePlaying = true;
                g_movieStartMs = g_movieOpenMs + 250;
            }
            if (g_moviePlaying && g_nextCueIndex < g_activeScript->cueCount) {
                DWORD elapsed = now - g_movieStartMs;
                const MovieAdCue& cue = g_activeScript->cues[g_nextCueIndex];
                if (elapsed >= cue.timeMs) {
                    cueFlatId         = cue.cueId;
                    cueIdx            = g_nextCueIndex;
                    cueTimeMs         = cue.timeMs;
                    g_nextCueIndex++;
                    g_lastCueSpokenMs = now;
                }
            }
        }
        LeaveCriticalSection(&g_adCs);

        if (cueFlatId >= 0) {
            const char* cueToSpeak = I18nMovieCue(cueFlatId);
            if (cueToSpeak && cueToSpeak[0]) {
                LogEvent("AD", "Movie CUE #%d @%ums", cueIdx, (unsigned)cueTimeMs);
                SpeechSpeakUtf8(cueToSpeak, false);
            }
        }
    }
}
