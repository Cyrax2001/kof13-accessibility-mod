#pragma once
#include <windows.h>
#include <stdint.h>

// ============================================================================
// Audio Description Engine (38 Characters + 23 Stages + 21 Pre-rendered WMVs)
// Localized across all 9 KOF XIII languages via i18n.
// ============================================================================
struct MovieAdCue {
    uint32_t timeMs; // playback position in milliseconds
    int      cueId;  // flat index (0..152) into LocalePack::movieCues
};

struct MovieAdScript {
    const char*       movieName; // normalized lowercase stem, e.g. "opening", "story_00", "ed_00"
    const MovieAdCue* cues;
    int               cueCount;
};

void AudioDescInit();
void AudioDescShutdown();
void AudioDescTick();

// Movie script lookup (defined in audio_desc_movies.cpp — covers all 21 WMV videos)
const MovieAdScript* AudioDescFindMovieScript(const char* cleanStem);

// Character Select portrait descriptions (0x00 .. 0x25)
const char* AudioDescGetCharacterText(int charId);
void AudioDescOnCharSelectCursor(int charId);
void AudioDescCancelCharSelect();
bool AudioDescSpeakCurrentCharacterNow();

// Stage Select illustration descriptions (0x06 .. 0x1C)
const char* AudioDescGetStageText(int stageId);
void AudioDescOnStageSelectCursor(int stageId);
void AudioDescCancelStageSelect();
bool AudioDescSpeakCurrentStageNow();

// Pre-rendered WMV Movie playback lifecycle (called from WmvPlayer hooks)
void AudioDescOnMovieOpen(void* pPlayer, const char* movieName);
void AudioDescOnMoviePlay(void* pPlayer);
void AudioDescOnMovieClose(void* pPlayer);
bool AudioDescIsMovieActive();
bool AudioDescShouldQueueSubtitles();
