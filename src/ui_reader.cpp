#include "ui_reader.h"
#include "kof_edition.h"
#include "kof_hooks.h"
#include "combat_radar.h"
#include "audio_desc.h"
#include "phase7_screens.h"
#include "command_formatter.h"
#include "speech.h"
#include "logger.h"
#include "config.h"
#include "i18n.h"
#include <windows.h>
#include <stdio.h>
#include <string.h>

// Exact UTF-8 bytes for Scaleform focus markers seen in option_*.lua logs
static const char* const UTF8_FOCUS     = "\xE3\x83\x95\xE3\x82\xA9\xE3\x83\xBC\xE3\x82\xAB\xE3\x82\xB9"; // フォーカス
static const char* const UTF8_NON_FOCUS = "\xE3\x83\x8E\xE3\x83\xB3";                                     // ノン...

// ============================================================================
// Helper argument extractors
// ============================================================================
static bool ArgIsNum(const GFxValue* a, uint32_t n, uint32_t idx) {
    return a && idx < n && ((a[idx].type & 0x1F) == 3);
}
static bool ArgIsBool(const GFxValue* a, uint32_t n, uint32_t idx) {
    return a && idx < n && ((a[idx].type & 0x1F) == 2);
}
static bool ArgIsStr(const GFxValue* a, uint32_t n, uint32_t idx) {
    return a && idx < n && ((a[idx].type & 0x1F) == 4) && KofIsReadablePtr(a[idx].pString, 1);
}
static int ArgInt(const GFxValue* a, uint32_t n, uint32_t idx, int defVal = -1) {
    if (!ArgIsNum(a, n, idx)) return defVal;
    double v = a[idx].nValue;
    return (v >= 0.0) ? (int)(v + 0.5) : (int)(v - 0.5);
}
static bool ArgBool(const GFxValue* a, uint32_t n, uint32_t idx, bool defVal = false) {
    if (!ArgIsBool(a, n, idx)) return defVal;
    return a[idx].bValue;
}
static const char* ArgStr(const GFxValue* a, uint32_t n, uint32_t idx) {
    if (!ArgIsStr(a, n, idx)) return "";
    return a[idx].pString;
}

static void TranslateOrFallback(const char* key, const char* fallback, char* out, size_t outSize) {
    out[0] = '\0';
    if (key && key[0]) {
        const char* tr = KofTranslateKey(key);
        if (tr && tr[0]) {
            KofCleanText(tr, out, outSize);
            if (out[0]) return;
        }
    }
    if (fallback) {
        KofCleanText(fallback, out, outSize);
    }
}

static void ResolveAndFormat(const char* raw, char* out, size_t outSize) {
    char resolved[768];
    KofResolveText(raw, resolved, sizeof(resolved));
    FormatCommandTokens(resolved, out, outSize, g_config.numpadNotation);
}

static bool ContainsNoCase(const char* haystack, const char* needle) {
    if (!haystack || !needle || !needle[0]) return false;
    size_t nlen = strlen(needle);
    for (const char* p = haystack; *p; p++) {
        if (_strnicmp(p, needle, nlen) == 0) return true;
    }
    return false;
}

static void ResolveCharacterName(int avatarId, char* out, size_t outSize) {
    out[0] = '\0';
    if (avatarId == -1) {
        TranslateOrFallback("UZA_EDIT_RANDOM", T(STR_EDIT_RANDOM_FB), out, outSize);
        return;
    }
    if (avatarId == -2) {
        TranslateOrFallback("UZA_TEAM_RANDOM", T(STR_TEAM_RANDOM_FB), out, outSize);
        return;
    }
    if (avatarId < 0) {
        TranslateOrFallback("UZA_EDIT_RANDOM", T(STR_RANDOM), out, outSize);
        return;
    }
    // EX / DLC variants share identical CHARA_NAME_XX with their base fighters; use official DLC keys
    if (avatarId == 0x1E) {
        TranslateOrFallback("DLC_CHARACTER_NAME01", T(STR_CHAR_IORI_EX), out, outSize);
        return;
    }
    if (avatarId == 0x23) {
        TranslateOrFallback("DLC_CHARACTER_NAME02", T(STR_CHAR_KYO_NESTS), out, outSize);
        return;
    }
    if (avatarId == 0x24) {
        TranslateOrFallback("DLC_CHARACTER_NAME03", T(STR_CHAR_MR_KARATE), out, outSize);
        return;
    }
    if (avatarId == 0x1A) {
        strncpy(out, "Dark Ash", outSize - 1);
        out[outSize - 1] = '\0';
        return;
    }
    char key[32];
    _snprintf(key, sizeof(key) - 1, "CHARA_NAME_%02x", avatarId);
    key[sizeof(key) - 1] = '\0';
    const char* tr = KofTranslateKey(key);
    if (tr && tr[0]) {
        KofCleanText(tr, out, outSize);
        if (avatarId == 0x19 && _stricmp(out, "SAIKI") == 0) {
            _snprintf(out, outSize - 1, "%s", T(STR_CHAR_SAIKI_BOSS));
            out[outSize - 1] = '\0';
        }
        if (out[0]) return;
    }
    _snprintf(out, outSize - 1, T(STR_CHAR_NUM_FMT), avatarId);
    out[outSize - 1] = '\0';
}

// Parses hex character ID from Dialogue portrait string like "04_03" (Kyo) or "00_0c" (Athena)
static int ParseDialogueCharId(const char* imgStr) {
    if (!imgStr || !imgStr[0]) return -1;
    const char* u = strchr(imgStr, '_');
    if (!u || !u[1] || !u[2]) return -1;
    auto hexVal = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
        if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
        return -1;
    };
    int hi = hexVal(u[1]);
    int lo = hexVal(u[2]);
    if (hi < 0 || lo < 0) return -1;
    return (hi << 4) | lo;
}

static const char* GetStageFriendlyName(const char* stageCode) {
    if (!stageCode || !stageCode[0]) return T(STR_STAGE_RANDOM_FALLBACK);
    if (_stricmp(stageCode, "random") == 0 || _stricmp(stageCode, "bg00") == 0 || _stricmp(stageCode, "bgFF") == 0) return T(STR_RANDOM);
    if (_stricmp(stageCode, "bg06") == 0) return T(STR_STAGE_06);
    if (_stricmp(stageCode, "bg07") == 0) return T(STR_STAGE_07);
    if (_stricmp(stageCode, "bg08") == 0) return T(STR_STAGE_08);
    if (_stricmp(stageCode, "bg09") == 0) return T(STR_STAGE_09);
    if (_stricmp(stageCode, "bg0A") == 0) return T(STR_STAGE_0A);
    if (_stricmp(stageCode, "bg0B") == 0) return T(STR_STAGE_0B);
    if (_stricmp(stageCode, "bg0C") == 0) return T(STR_STAGE_0C);
    if (_stricmp(stageCode, "bg0D") == 0) return T(STR_STAGE_0D);
    if (_stricmp(stageCode, "bg0E") == 0) return T(STR_STAGE_0E);
    if (_stricmp(stageCode, "bg0F") == 0) return T(STR_STAGE_0F);
    if (_stricmp(stageCode, "bg10") == 0) return T(STR_STAGE_10);
    if (_stricmp(stageCode, "bg11") == 0) return T(STR_STAGE_11);
    if (_stricmp(stageCode, "bg12") == 0) return T(STR_STAGE_12);
    if (_stricmp(stageCode, "bg13") == 0) return T(STR_STAGE_13);
    if (_stricmp(stageCode, "bg14") == 0) return T(STR_STAGE_14);
    if (_stricmp(stageCode, "bg15") == 0) return T(STR_STAGE_15);
    if (_stricmp(stageCode, "bg16") == 0) return T(STR_STAGE_16);
    if (_stricmp(stageCode, "bg17") == 0) return T(STR_STAGE_17);
    if (_stricmp(stageCode, "bg18") == 0) return T(STR_STAGE_18);
    if (_stricmp(stageCode, "bg19") == 0) return T(STR_STAGE_19);
    if (_stricmp(stageCode, "bg1A") == 0) return T(STR_STAGE_1A);
    if (_stricmp(stageCode, "bg1B") == 0) return T(STR_STAGE_1B);
    if (_stricmp(stageCode, "bg1C") == 0) return T(STR_STAGE_1C);
    return stageCode;
}

static const char* GetStageFriendlyNameById(int stageId) {
    if (stageId == 255 || stageId == 0) return T(STR_RANDOM);
    char code[16];
    _snprintf(code, sizeof(code) - 1, "bg%02X", stageId);
    code[sizeof(code) - 1] = '\0';
    return GetStageFriendlyName(code);
}

static const char* GetHandicapName(int idx) {
    switch (idx) {
        case 0: return T(STR_HANDY_0);
        case 1: return T(STR_HANDY_1);
        case 2: return T(STR_HANDY_2);
        case 3: return T(STR_HANDY_3);
        case 4: return T(STR_HANDY_4);
        default: return nullptr;
    }
}

// ============================================================================
// Dynamic Menu Helper
// ============================================================================
struct DynamicMenuItem {
    char title[192];
    char desc[384];
    bool locked;
};

struct DynamicMenuList {
    static const int MAX_ITEMS = 48;
    DynamicMenuItem items[MAX_ITEMS];
    int count;
    int selected;
    bool open;

    void Clear() {
        count = 0;
        selected = -1;
        open = false;
    }

    void Add(const char* title, const char* desc) {
        if (count >= MAX_ITEMS) return;
        strncpy(items[count].title, title ? title : "", sizeof(items[count].title) - 1);
        items[count].title[sizeof(items[count].title) - 1] = '\0';
        strncpy(items[count].desc, desc ? desc : "", sizeof(items[count].desc) - 1);
        items[count].desc[sizeof(items[count].desc) - 1] = '\0';
        items[count].locked = false;
        count++;
    }

    void SpeakSelected(const char* prefix = nullptr, bool interrupt = true) {
        if (selected < 0 || selected >= count) return;
        const DynamicMenuItem& it = items[selected];
        char buf[768];
        buf[0] = '\0';
        size_t pos = 0;

        if (prefix && prefix[0]) {
            pos += _snprintf(buf + pos, sizeof(buf) - pos, "%s. ", prefix);
        }
        pos += _snprintf(buf + pos, sizeof(buf) - pos, "%s", it.title[0] ? it.title : T(STR_OPT_GENERIC));
        if (it.locked) {
            pos += _snprintf(buf + pos, sizeof(buf) - pos, "%s", T(STR_LOCKED_SUFFIX));
        }
        pos += _snprintf(buf + pos, sizeof(buf) - pos, ", ");
        pos += _snprintf(buf + pos, sizeof(buf) - pos, T(STR_POS_OF_FMT), selected + 1, count);
        if (g_config.readDescriptions && it.desc[0]) {
            pos += _snprintf(buf + pos, sizeof(buf) - pos, ". %s", it.desc);
        }
        buf[sizeof(buf) - 1] = '\0';
        SpeechSpeakUtf8(buf, interrupt);
    }
};

// ============================================================================
// State for all Phase 2 & Phase 3 screens
// ============================================================================
static bool g_mainMenuGray[16] = {false};
static bool g_mainMenuOpen = false;
static int  g_mainMenuIdx = 0;
static bool g_mainMenuPendingReannounce = false;
static DWORD g_mainMenuReannounceTick = 0;
static bool g_titleAnnounced = false;
static DWORD g_lastChallengerTick = 0;

// Message box state (overlap_contents.lua)
static bool g_msgBoxOpen = false;
static int  g_msgBoxCursor = -1;
static bool g_msgBoxIsExitConfirm = false;
static char g_lastMsgBoxText[896] = {0};
static char g_errWinBuf[768] = {0};

// Dynamic menus
static DynamicMenuList g_customMenu;
static DynamicMenuList g_overlapMenu;

// Option screens unified tracker (1-based index + value + focus marker)
struct OptionTracker {
    char pendingHeader[96];
    int  lastIdx;
    int  lastVal;
    void Reset(const char* header) {
        if (header) {
            strncpy(pendingHeader, header, sizeof(pendingHeader) - 1);
            pendingHeader[sizeof(pendingHeader) - 1] = '\0';
        } else {
            pendingHeader[0] = '\0';
        }
        lastIdx = -1;
        lastVal = -9999;
    }
};
static OptionTracker g_gameOpt;
static OptionTracker g_soundOpt;
static OptionTracker g_gfxOpt;
static OptionTracker g_sysOpt;

// Button config state (per player: 0=1P, 1=2P)
static const int MAX_BTN_ITEMS = 24;
static char  g_btnDevice[2][96];
static char  g_btnKeys[2][MAX_BTN_ITEMS][64];
static int   g_btnCursor[2] = {-1, -1};
static bool  g_btnWaitingKey[2] = {false, false};
static bool  g_btnJustFinishedInput[2] = {false, false};
static DWORD g_btnLast1PTick = 0;
static int   g_btnLast1PRow = -1;
static DWORD g_btnOpenTick = 0;

// Training / Practice menu state (practice_menu.lua: 2 pages x rows 1..8, plus fixed rows 0, 9..13)
static char  g_trnTitles[2][10][128];
static char  g_trnValues[2][10][128];
static bool  g_trnLocked[2][10];
static bool  g_trnOpen = false;
static bool  g_trnMenuHidden = false;
static DWORD g_trnCloseTick = 0;
static bool  g_trnReturnRoom = false;
static int   g_trnCursor = -1;
static int   g_trnPage = 0;
static char  g_trnPendingPagePrefix[64] = {0};
static DWORD g_trnPendingPageTick = 0;
static bool  g_btnOptOpen = false;
static bool  g_tutorialDialogOpen = false;
static char  g_lastStageBanner[128] = {0};

// Practice ScoreBoard (Attack Data) & Combo Readout state (2+ hits)
static bool  g_inPracticeMode        = false;
static bool  g_trnScoreBoardOpen     = false;
static int   g_trnScoreSlotTotalDmg  = 1; // default verified @0x489C73 (UZA_TOTAL_DAMAGE)
static int   g_trnScoreVals[6]       = {0, 0, 0, 0, 0, 0};
static int   g_p1ComboHits           = 0;
static int   g_p1ComboLastDmg        = 0;
static bool  g_p1ComboActive         = false;
static DWORD g_lastComboSpeakTick    = 0;

// Command list state (command_list.lua: 3 category pages mirroring command_list.gfx)
// Page 0: Throws (0) + Command Moves (1)
// Page 1: Special Moves (2)
// Page 2: Super Special Moves (3) + NEO MAX (4)
struct CmdListEntry {
    char name[160];
    char cmd[256];
    char type[64];
};
static const int MAX_CMD_PER_PAGE = 32;
static CmdListEntry g_cmdPages[3][MAX_CMD_PER_PAGE];
static int  g_cmdPageCount[3]  = {0, 0, 0};
static int  g_cmdPageCursor[3] = {0, 0, 0};
static int  g_cmdPage = 0;
static char g_cmdCharName[64] = {0};
static bool g_cmdOpen = false;
static bool g_cmdIconWindowOpen = false;

// Tutorial / Mission / Trial state
static char  g_activeMissionRaw[512] = {0};
static bool  g_missionActive = false;
static char  g_lastBattleMissionFmt[512] = {0};
static DWORD g_lastBattleMissionTick = 0;
static const int MAX_TRIAL_STEPS = 24;
static char  g_trialSteps[MAX_TRIAL_STEPS][256];
static int   g_trialStepCount = 0;
static int   g_trialCurrentStep = 0;
static int   g_trialLevel = 0;
static bool  g_trialMenuOpen = false;
static int   g_trialMenuCursor = 0;
static bool  g_trialNeedSpeakOnAdd = false;
static bool  g_trialPendingSpeak = false;
static DWORD g_trialPendingTick = 0;

static bool AnyCombatOverlayOpen() {
    return g_trnOpen || g_trnMenuHidden || g_cmdOpen || g_overlapMenu.open ||
           g_customMenu.open || g_tutorialDialogOpen || g_trialMenuOpen ||
           g_msgBoxOpen || g_btnOptOpen;
}

static void SpeakBattleBanner(const char* text, bool interrupt, DWORD dedupMs = 800) {
    if (!text || !text[0]) return;
    static char  s_lastBanner[192] = {0};
    static DWORD s_lastBannerTick  = 0;
    DWORD now = GetTickCount();
    if (strcmp(s_lastBanner, text) == 0 && (now - s_lastBannerTick) < dedupMs) {
        return;
    }
    strncpy(s_lastBanner, text, sizeof(s_lastBanner) - 1);
    s_lastBanner[sizeof(s_lastBanner) - 1] = '\0';
    s_lastBannerTick = now;

    LogEvent("BANNER", "%s (enabled=%d)", text, g_config.battleAnnouncements ? 1 : 0);
    if (!g_config.battleAnnouncements) return;
    SpeechSpeakUtf8(text, interrupt);
}

static void FormatTimeAttackMs(int totalMs, char* out, size_t outSize) {
    if (!out || outSize == 0) return;
    if (totalMs < 0) totalMs = 0;
    int cs   = (totalMs / 10) % 100;
    int secs = (totalMs / 1000) % 60;
    int mins = (totalMs / 60000) % 60;
    int hrs  = (totalMs / 3600000);
    if (hrs > 0) {
        _snprintf(out, outSize - 1, "%d:%02d:%02d.%02d", hrs, mins, secs, cs);
    } else {
        _snprintf(out, outSize - 1, "%d:%02d.%02d", mins, secs, cs);
    }
    out[outSize - 1] = '\0';
}

// Versus / Arcade post-match screen (user_win.lua)
static DynamicMenuList g_uwMenu;
static int  g_uwWins[2]   = {0, 0};
static int  g_uwLosses[2] = {0, 0};
static int  g_uwRate[2]   = {0, 0};
static int  g_uwStreak[2] = {0, 0};
static bool g_uwHasStats  = false;
static bool g_winResultActive    = false;
static bool g_winWinnerSpoken    = false;
static bool g_winScoreSpoken     = false;
static char g_winResultDetail[512] = {0};

// Gallery state (gallery_menu.lua)
static bool  g_galOpen         = false;
static DWORD g_galOpenTick     = 0;
static int   g_galOpenRate     = -1;
static int   g_galArtCount     = 0;
static int   g_galMovieCount   = 0;
static int   g_galPage         = 0;
static char  g_galCurCat[24]   = {0};
static int   g_galCurIdx       = 0;
static char  g_galSoundBank[64] = {0};
static int   g_galSoundRow     = 0;
static int   g_galSoundVal[4]  = {1, 1, 1, 1};
static char  g_galSoundCharCode[16] = {0};
static DWORD g_galSoundRowTick = 0;

// WMV movie subtitle deduplication table (supports simultaneous on-screen captions like story_03)
struct SeenMovieCaption {
    char  path[160];
    DWORD lastSeenTick;
};
static constexpr int    kMaxSeenMovieCaptions = 48;
static SeenMovieCaption g_movieSeen[kMaxSeenMovieCaptions];
static int              g_movieSeenCount = 0;
static char             g_movieLastText[512] = {0};
static DWORD            g_movieLastTick      = 0;

// Story / Dialogue state
static char g_dialogueSideChar[3][96]; // index 1 = left, 2 = right
static char g_dialogueLastSpeaker[96] = {0};
static DynamicMenuList g_storySelectMenu;
static DynamicMenuList g_storyChapterMenu;
static DynamicMenuList g_storyTeamMenu;

// Story visual-novel cutscene state (via Translator::Translate / kofxTranslateMessage)
static const int MAX_STORY_RECENT = 24;
static CRITICAL_SECTION g_storyCs;
static bool g_storyCsInit = false;
static bool g_storyCutsceneActive = false;
static char g_storyLastSpeaker[128] = {0};
static char g_storyLastLineText[768] = {0};
static char g_storyPendingLine[768] = {0};
static DWORD g_storyPendingTick = 0;
static char g_storyRecentKeys[MAX_STORY_RECENT][64];
static int  g_storyRecentWrite = 0;
static int  g_storyRecentCount = 0;

static void EnsureStoryCs() {
    if (!g_storyCsInit) {
        InitializeCriticalSection(&g_storyCs);
        g_storyCsInit = true;
    }
}

static void ResetStoryCutsceneState() {
    EnsureStoryCs();
    EnterCriticalSection(&g_storyCs);
    g_storyLastSpeaker[0] = '\0';
    g_storyLastLineText[0] = '\0';
    g_storyPendingLine[0] = '\0';
    g_storyPendingTick = 0;
    memset(g_storyRecentKeys, 0, sizeof(g_storyRecentKeys));
    g_storyRecentWrite = 0;
    g_storyRecentCount = 0;
    LeaveCriticalSection(&g_storyCs);
}

// Stage & Character & Order select state
static const int MAX_STAGES = 48;
static char g_stageNames[MAX_STAGES][96];
static int  g_stageIds[MAX_STAGES];
static int  g_stageCount = 0;
static int  g_stageCursor = -1;

static char  g_lastCharaNameP1[96] = {0};
static char  g_lastCharaNameP2[96] = {0};
static char  g_p1TeamNames[3][96];
static char  g_p2TeamNames[3][96];
static int   g_p1TeamCount = 0;
static int   g_p2TeamCount = 0;
static int   g_charaLastPid = -1;
static int   g_charaLastSpokenId[2] = {-999, -999};
static bool  g_charaInColorSelect[2] = {false, false};
static DWORD g_charaLastDecideTick[2] = {0, 0};
static int   g_charaLastDecideId[2] = {-999, -999};
static DWORD g_charaLastColorStartTick[2] = {0, 0};
static bool  g_charaIntroPending = false;
static bool  g_charaInputReady[2] = {false, false};
static DWORD g_charaP1ReadyTick = 0;
static DWORD g_charaFinishTick[2] = {0, 0};
static int   g_orderDecidedCount[2] = {0, 0};
static int   g_orderLocalPid = 0;
static DWORD g_orderLastAllTick = 0;
static int   g_orderTeamCount = 0;
static bool  g_orderPromptPending = false;
static char  g_orderPendingPrompt[512] = {0};
static DWORD g_orderStartTick = 0;

void UiReaderReset() {
    EnsureStoryCs();
    memset(g_mainMenuGray, 0, sizeof(g_mainMenuGray));
    g_mainMenuOpen = false;
    g_mainMenuIdx = 0;
    g_mainMenuPendingReannounce = false;
    g_mainMenuReannounceTick = 0;
    g_titleAnnounced = false;
    g_lastChallengerTick = 0;
    g_msgBoxOpen = false;
    g_msgBoxCursor = -1;
    g_msgBoxIsExitConfirm = false;
    g_lastMsgBoxText[0] = '\0';
    g_errWinBuf[0] = '\0';
    g_customMenu.Clear();
    g_overlapMenu.Clear();
    g_gameOpt.Reset(nullptr);
    g_soundOpt.Reset(nullptr);
    g_gfxOpt.Reset(nullptr);
    g_sysOpt.Reset(nullptr);
    memset(g_btnDevice, 0, sizeof(g_btnDevice));
    memset(g_btnKeys, 0, sizeof(g_btnKeys));
    g_btnCursor[0] = -1; g_btnCursor[1] = -1;
    g_btnWaitingKey[0] = false; g_btnWaitingKey[1] = false;
    g_btnJustFinishedInput[0] = false; g_btnJustFinishedInput[1] = false;
    g_btnLast1PTick = 0; g_btnLast1PRow = -1; g_btnOpenTick = 0;
    memset(g_trnTitles, 0, sizeof(g_trnTitles));
    memset(g_trnValues, 0, sizeof(g_trnValues));
    memset(g_trnLocked, 0, sizeof(g_trnLocked));
    g_trnOpen = false; g_trnReturnRoom = false; g_trnCursor = -1; g_trnPage = 0;
    g_trnPendingPagePrefix[0] = '\0'; g_trnPendingPageTick = 0;
    g_inPracticeMode = false;
    g_trnScoreBoardOpen = false;
    g_trnScoreSlotTotalDmg = 1;
    memset(g_trnScoreVals, 0, sizeof(g_trnScoreVals));
    g_p1ComboHits = 0;
    g_p1ComboLastDmg = 0;
    g_p1ComboActive = false;
    g_lastComboSpeakTick = 0;
    memset(g_cmdPageCount, 0, sizeof(g_cmdPageCount));
    memset(g_cmdPageCursor, 0, sizeof(g_cmdPageCursor));
    g_cmdPage = 0; g_cmdCharName[0] = '\0'; g_cmdOpen = false; g_cmdIconWindowOpen = false;
    g_activeMissionRaw[0] = '\0'; g_missionActive = false;
    g_lastBattleMissionFmt[0] = '\0'; g_lastBattleMissionTick = 0;
    g_trialStepCount = 0; g_trialCurrentStep = 0; g_trialLevel = 0;
    g_trialMenuOpen = false; g_trialMenuCursor = 0;
    g_trialNeedSpeakOnAdd = false; g_trialPendingSpeak = false; g_trialPendingTick = 0;
    g_uwMenu.Clear();
    g_uwWins[0] = 0; g_uwWins[1] = 0;
    g_uwLosses[0] = 0; g_uwLosses[1] = 0;
    g_uwRate[0] = 0; g_uwRate[1] = 0;
    g_uwStreak[0] = 0; g_uwStreak[1] = 0;
    g_uwHasStats = false;
    g_winResultActive = false; g_winWinnerSpoken = false; g_winScoreSpoken = false;
    g_winResultDetail[0] = '\0';
    g_galOpen = false; g_galOpenTick = 0; g_galOpenRate = -1;
    g_galArtCount = 0; g_galMovieCount = 0; g_galPage = 0;
    g_galCurCat[0] = '\0'; g_galCurIdx = 0; g_galSoundBank[0] = '\0';
    g_galSoundRow = 0; g_galSoundVal[0] = 1; g_galSoundVal[1] = 1; g_galSoundVal[2] = 1; g_galSoundVal[3] = 1;
    g_galSoundRowTick = 0;
    g_movieSeenCount = 0; g_movieLastText[0] = '\0'; g_movieLastTick = 0;
    Phase7Reset();
    memset(g_dialogueSideChar, 0, sizeof(g_dialogueSideChar));
    g_dialogueLastSpeaker[0] = '\0';
    g_storySelectMenu.Clear();
    g_storyChapterMenu.Clear();
    g_storyTeamMenu.Clear();
    g_storyCutsceneActive = false;
    ResetStoryCutsceneState();
    g_stageCount = 0; g_stageCursor = -1;
    memset(g_stageIds, 0, sizeof(g_stageIds));
    g_lastCharaNameP1[0] = '\0'; g_lastCharaNameP2[0] = '\0';
    memset(g_p1TeamNames, 0, sizeof(g_p1TeamNames));
    memset(g_p2TeamNames, 0, sizeof(g_p2TeamNames));
    g_p1TeamCount = 0; g_p2TeamCount = 0;
    g_charaLastPid = -1;
    g_charaIntroPending = false;
    g_charaInputReady[0] = false; g_charaInputReady[1] = false;
    g_charaP1ReadyTick = 0;
    g_charaFinishTick[0] = 0; g_charaFinishTick[1] = 0;
    g_orderDecidedCount[0] = 0; g_orderDecidedCount[1] = 0;
    g_orderLastAllTick = 0;
    g_orderTeamCount = 0;
    g_orderPromptPending = false;
    g_orderPendingPrompt[0] = '\0';
    g_orderStartTick = 0;
}

// ============================================================================
// Main Menu (main_menu.lua)
// ============================================================================
static void SpeakMainMenuItem(int idx, bool includeHeader) {
    static const char* const TITLE_KEYS_SE[13] = {
        "MAINMENU_01", "MAINMENU_02", "MAINMENU_03", "MAINMENU_04",
        "MAINMENU_05", "MAINMENU_06", "MAINMENU_07", "MAINMENU_08",
        "MAINMENU_09", "MAINMENU_10", "MAINMENU_11", "UZA_OPTION",
        "MAINMENU_13"
    };
    static const char* const DESC_KEYS_SE[13] = {
        "T_MESSAGE01", "T_MESSAGE02", "T_MESSAGE03", "T_MESSAGE04",
        "T_MESSAGE05", "T_MESSAGE06", "T_MESSAGE07", "T_MESSAGE08",
        "T_MESSAGE09", "T_MESSAGE10", "T_MESSAGE11", "T_MESSAGE12",
        "T_MESSAGE13"
    };
    // Global Match main_menu.gfx skips MAINMENU_12 (console DLC Store):
    // idx 11 = MAINMENU_13 (Options), idx 12 = MAINMENU_14 (Exit Game)
    static const char* const TITLE_KEYS_GM[13] = {
        "MAINMENU_01", "MAINMENU_02", "MAINMENU_03", "MAINMENU_04",
        "MAINMENU_05", "MAINMENU_06", "MAINMENU_07", "MAINMENU_08",
        "MAINMENU_09", "MAINMENU_10", "MAINMENU_11", "MAINMENU_13",
        "MAINMENU_14"
    };
    static const char* const DESC_KEYS_GM[13] = {
        "T_MESSAGE01", "T_MESSAGE02", "T_MESSAGE03", "T_MESSAGE04",
        "T_MESSAGE05", "T_MESSAGE06", "T_MESSAGE07", "T_MESSAGE08",
        "T_MESSAGE09", "T_MESSAGE10", "T_MESSAGE11", "T_MESSAGE13",
        "T_MESSAGE14"
    };

    if (idx < 0 || idx >= 13) return;
    const bool isGM = KofIsGlobalMatch();
    const char* titleKey = isGM ? TITLE_KEYS_GM[idx] : TITLE_KEYS_SE[idx];
    const char* descKey  = isGM ? DESC_KEYS_GM[idx]  : DESC_KEYS_SE[idx];

    char title[128], desc[384], msg[640];
    TranslateOrFallback(titleKey, titleKey, title, sizeof(title));
    TranslateOrFallback(descKey, "", desc, sizeof(desc));

    size_t pos = 0;
    msg[0] = '\0';
    if (includeHeader) pos += _snprintf(msg + pos, sizeof(msg) - pos, "%s. ", T(STR_MAIN_MENU));
    pos += _snprintf(msg + pos, sizeof(msg) - pos, "%s", title);
    if (g_mainMenuGray[idx]) pos += _snprintf(msg + pos, sizeof(msg) - pos, "%s", T(STR_UNAVAILABLE_SUFFIX));
    pos += _snprintf(msg + pos, sizeof(msg) - pos, T(STR_MAIN_MENU_POS_FMT), idx + 1);
    if (g_config.readDescriptions && desc[0]) pos += _snprintf(msg + pos, sizeof(msg) - pos, ". %s", desc);
    msg[sizeof(msg) - 1] = '\0';
    SpeechSpeakUtf8(msg, true);
}

static void AnnounceNewChallenger() {
    DWORD now = GetTickCount();
    if (g_lastChallengerTick != 0 && (now - g_lastChallengerTick) < 4000) {
        return;
    }
    g_lastChallengerTick = now;
    g_mainMenuOpen = false;
    g_mainMenuPendingReannounce = false;
    CombatRadarSetBattleActive(false);
    LogSetScene("challenger");

    // Check if GameData already holds a known Arcade Special Challenger (Billy / Saiki / Dark Ash)
    int oppIds[3] = { -1, -1, -1 };
    int oppCnt = 0;
    if (KofReadPlayerTeamCharacters(1, oppIds, &oppCnt) && oppCnt == 1 &&
        (oppIds[0] == 0x1F || oppIds[0] == 0x25 || oppIds[0] == 0x19 || oppIds[0] == 0x1A)) {
        char cname[128] = {0};
        ResolveCharacterName(oppIds[0], cname, sizeof(cname));
        if (cname[0]) {
            char msg[256];
            _snprintf(msg, sizeof(msg) - 1, T(STR_NEW_CHALLENGER_NAMED_FMT), cname);
            msg[sizeof(msg) - 1] = '\0';
            SpeechSpeakUtf8(msg, true);
            return;
        }
    }
    SpeechSpeakUtf8(T(STR_NEW_CHALLENGER), true);
}

static void HandleMainMenu(const char* eventName, const GFxValue* pArgs, uint32_t numArgs) {
    if (strcmp(eventName, "eventOpenMainMenu") == 0) {
        CombatRadarSetReplayMode(false);
        g_mainMenuOpen = true;
        g_mainMenuIdx = ArgInt(pArgs, numArgs, 0, 0);
        g_mainMenuPendingReannounce = false;
        SpeakMainMenuItem(g_mainMenuIdx, true);
    } else if (strcmp(eventName, "eventItemSelect") == 0) {
        g_mainMenuOpen = true;
        int idx = ArgInt(pArgs, numArgs, 0, -1);
        if (idx >= 0) g_mainMenuIdx = idx;
        g_mainMenuPendingReannounce = false;
        SpeakMainMenuItem(idx, false);
    } else if (strcmp(eventName, "eventMainMenuItemGrayOut") == 0) {
        int idx = ArgInt(pArgs, numArgs, 0, -1);
        if (idx >= 0 && idx < 16) g_mainMenuGray[idx] = ArgBool(pArgs, numArgs, 1, false);
    } else if (strcmp(eventName, "eventMenuClose") == 0 || strcmp(eventName, "exitScene") == 0) {
        g_mainMenuOpen = false;
        g_mainMenuPendingReannounce = false;
    }
}

// ============================================================================
// Overlap Contents: Title Press Start, MessageBoxes, Pause Menu, Subtitles
// ============================================================================
static void HandleOverlapContents(const char* eventName, const GFxValue* pArgs, uint32_t numArgs) {
    if (strcmp(eventName, "VisiblePressStartAnimation") == 0) {
        bool vis = ArgBool(pArgs, numArgs, 0, false);
        if (vis && !g_titleAnnounced) {
            g_titleAnnounced = true;
            char press[128], buf[256];
            TranslateOrFallback("UZA_PRESS_START", T(STR_PRESS_START_FB), press, sizeof(press));
            _snprintf(buf, sizeof(buf) - 1, T(STR_TITLE_SCREEN_FMT), press);
            SpeechSpeakUtf8(buf, true);
        } else if (!vis) {
            g_titleAnnounced = false;
        }
        return;
    }

    if (strcmp(eventName, "clearErrorWindowItems") == 0) {
        g_errWinBuf[0] = '\0';
        return;
    }

    if (strcmp(eventName, "pushErrorWindowItems") == 0) {
        const char* rawItem = ArgStr(pArgs, numArgs, 0);
        if (rawItem && rawItem[0]) {
            char resolved[384];
            ResolveAndFormat(rawItem, resolved, sizeof(resolved));
            if (resolved[0]) {
                size_t curLen = strlen(g_errWinBuf);
                if (curLen > 0 && curLen + 2 < sizeof(g_errWinBuf)) {
                    g_errWinBuf[curLen++] = ' ';
                    g_errWinBuf[curLen] = '\0';
                }
                if (curLen + 1 < sizeof(g_errWinBuf)) {
                    _snprintf(g_errWinBuf + curLen, sizeof(g_errWinBuf) - curLen - 1, "%s", resolved);
                    g_errWinBuf[sizeof(g_errWinBuf) - 1] = '\0';
                }
            }
        }
        return;
    }

    if (strcmp(eventName, "ErrMessageBox") == 0 || strcmp(eventName, "MessageBox") == 0 ||
        strcmp(eventName, "openDialog") == 0 || strcmp(eventName, "openNonTitleDialog") == 0) {
        CombatRadarSetPaused(true);
        g_trnCloseTick = 0;
        g_mainMenuPendingReannounce = false;
        const char* rawKey = ArgStr(pArgs, numArgs, 0);
        int boxType = ArgInt(pArgs, numArgs, 1, 0);
        g_msgBoxOpen = true;
        g_msgBoxIsExitConfirm = (rawKey && strstr(rawKey, "WARNING_MESSAGE01_ST") != nullptr);
        if (g_msgBoxCursor < 0) g_msgBoxCursor = (boxType > 0) ? 1 : 0;

        char text[768] = {0};
        if (rawKey && rawKey[0]) {
            ResolveAndFormat(rawKey, text, sizeof(text));
        }
        if (!text[0] && g_errWinBuf[0]) {
            strncpy(text, g_errWinBuf, sizeof(text) - 1);
            text[sizeof(text) - 1] = '\0';
        }
        if (text[0]) {
            bool isReward = (rawKey && strstr(rawKey, "UNLOCK_MESSAGE") != nullptr);
            char body[832];
            if (isReward) {
                _snprintf(body, sizeof(body) - 1, T(STR_REWARD_UNLOCKED_FMT), text);
            } else {
                strncpy(body, text, sizeof(body) - 1);
            }
            body[sizeof(body) - 1] = '\0';

            char out[896];
            if (boxType > 0) {
                char btn[64];
                if (g_msgBoxCursor == 0) TranslateOrFallback("UZA_OK", T(STR_OK_FB), btn, sizeof(btn));
                else                     TranslateOrFallback("UZA_CANCEL", T(STR_CANCEL_FB), btn, sizeof(btn));
                _snprintf(out, sizeof(out) - 1, "%s %s", body, btn);
            } else {
                strncpy(out, body, sizeof(out) - 1);
            }
            out[sizeof(out) - 1] = '\0';
            strncpy(g_lastMsgBoxText, out, sizeof(g_lastMsgBoxText) - 1);
            g_lastMsgBoxText[sizeof(g_lastMsgBoxText) - 1] = '\0';
            SpeechSpeakUtf8(out, true);
        }
        return;
    }

    if (strcmp(eventName, "ErrMessageBox_setText") == 0) {
        const char* rawTxt = ArgStr(pArgs, numArgs, 0);
        if (rawTxt && rawTxt[0]) {
            char resolved[768];
            ResolveAndFormat(rawTxt, resolved, sizeof(resolved));
            if (resolved[0]) {
                // Avoid spamming per-second countdown updates when the leading text is unchanged
                bool samePrefix = (g_lastMsgBoxText[0] != '\0' && strncmp(g_lastMsgBoxText, resolved, 24) == 0);
                strncpy(g_lastMsgBoxText, resolved, sizeof(g_lastMsgBoxText) - 1);
                g_lastMsgBoxText[sizeof(g_lastMsgBoxText) - 1] = '\0';
                if (!samePrefix) {
                    SpeechSpeakUtf8(resolved, true);
                }
            }
        }
        return;
    }

    if (strcmp(eventName, "DecisionMessageBoxCursor") == 0) {
        int idx = ArgInt(pArgs, numArgs, 0, -1);
        if (g_msgBoxIsExitConfirm && idx == 0) {
            g_mainMenuOpen = false;
            g_mainMenuPendingReannounce = false;
            LogInfo("Game exit confirmed by user; flushing session summary.");
            LogShutdownOnProcessExit();
        }
        return;
    }

    if (strcmp(eventName, "SelectMessageBoxCursor") == 0) {
        int idx = ArgInt(pArgs, numArgs, 0, 0);
        if (g_msgBoxOpen && idx != g_msgBoxCursor) {
            g_msgBoxCursor = idx;
            char btn[96];
            if (idx == 0) TranslateOrFallback("UZA_OK", T(STR_OK_FB), btn, sizeof(btn));
            else          TranslateOrFallback("UZA_CANCEL", T(STR_CANCEL_FB), btn, sizeof(btn));
            SpeechSpeakUtf8(btn, true);
        } else {
            g_msgBoxCursor = idx;
        }
        return;
    }

    if (strcmp(eventName, "CloseMessageBox") == 0 || strcmp(eventName, "closeMessageWindow") == 0) {
        bool wasOpen = g_msgBoxOpen;
        g_msgBoxOpen = false;
        g_msgBoxCursor = -1;
        g_msgBoxIsExitConfirm = false;
        g_lastMsgBoxText[0] = '\0';
        g_errWinBuf[0] = '\0';
        if (!AnyCombatOverlayOpen()) {
            CombatRadarSetPaused(false);
        }
        // If a reward/unlock popup closed while returning to Main Menu, schedule a 180ms re-announce
        // so chained unlock popups don't overlap and Main Menu is cleanly spoken once all rewards close!
        if (wasOpen && g_mainMenuOpen) {
            g_mainMenuPendingReannounce = true;
            g_mainMenuReannounceTick = GetTickCount();
        }
        return;
    }

    if (strcmp(eventName, "StartMatchingAnimation") == 0) {
        char txt[256];
        ResolveAndFormat(ArgStr(pArgs, numArgs, 0), txt, sizeof(txt));
        if (txt[0]) {
            SpeechSpeakUtf8(txt, true);
        }
        return;
    }

    if (strcmp(eventName, "eventVisiblePadDisconnectMessage") == 0) {
        if (ArgBool(pArgs, numArgs, 0, false)) {
            char text[512];
            TranslateOrFallback("WARNING_MESSAGE132", T(STR_CTRL_DISCONNECTED_FB), text, sizeof(text));
            SpeechSpeakUtf8(text, true);
        }
        return;
    }

    if (strcmp(eventName, "eventSetSubTitle") == 0) {
        for (uint32_t i = 0; i < numArgs; i++) {
            if (ArgIsStr(pArgs, numArgs, i)) {
                char txt[768];
                ResolveAndFormat(ArgStr(pArgs, numArgs, i), txt, sizeof(txt));
                if (txt[0]) { SpeechSpeakUtf8(txt, false); return; }
            }
        }
        return;
    }

    // Popup / Pause menu in overlap_contents.lua
    if (strcmp(eventName, "AddCustomMenuItem") == 0) {
        if (g_overlapMenu.open) g_overlapMenu.Clear();
        char s0[384] = {0}, s1[384] = {0};
        int strFound = 0;
        bool isLocked = false;
        for (uint32_t i = 0; i < numArgs; i++) {
            if (ArgIsStr(pArgs, numArgs, i)) {
                if (strFound == 0) KofResolveText(pArgs[i].pString, s0, sizeof(s0));
                else if (strFound == 1) KofResolveText(pArgs[i].pString, s1, sizeof(s1));
                strFound++;
            } else if (ArgIsBool(pArgs, numArgs, i)) {
                isLocked = ArgBool(pArgs, numArgs, i, false);
            }
        }
        int addedIdx = g_overlapMenu.count;
        if (s1[0] && strlen(s0) > strlen(s1) + 4) g_overlapMenu.Add(s1, s0);
        else g_overlapMenu.Add(s0, s1);
        if (addedIdx < g_overlapMenu.count) {
            g_overlapMenu.items[addedIdx].locked = isLocked;
        }
        return;
    }

    if (strcmp(eventName, "OpenCustomMenuWindow") == 0 ||
        strcmp(eventName, "OpenCustomMenuWindowFromTeamRegist") == 0) {
        CombatRadarSetPaused(true);
        g_btnOptOpen = false;
        g_trnMenuHidden = false;
        g_overlapMenu.open = true;
        char header[192] = {0};
        int initIdx = 0;
        for (uint32_t i = 0; i < numArgs; i++) {
            if (ArgIsStr(pArgs, numArgs, i) && !header[0]) {
                const char* raw = ArgStr(pArgs, numArgs, i);
                if (strcmp(raw, "WINDOW") != 0 && strcmp(raw, "FADE") != 0 && raw[0] != '\0') {
                    KofResolveText(raw, header, sizeof(header));
                }
            } else if (ArgIsNum(pArgs, numArgs, i)) {
                int v = ArgInt(pArgs, numArgs, i, 0);
                if (v >= 0 && v < g_overlapMenu.count) initIdx = v;
            }
        }
        g_overlapMenu.selected = initIdx;
        if (g_overlapMenu.count > 0) {
            g_overlapMenu.SpeakSelected(header[0] ? header : T(STR_MENU_FB), true);
        } else if (header[0]) {
            SpeechSpeakUtf8(header, true);
        }
        return;
    }

    if (strcmp(eventName, "CloseCustomMenuWindow") == 0) {
        g_overlapMenu.Clear();
        if (!AnyCombatOverlayOpen()) {
            LogSetScene(g_inPracticeMode ? "practice" : "battle");
            CombatRadarSetPaused(false);
        }
        return;
    }

    if (strcmp(eventName, "MoveCustomMenuCursor") == 0 ||
        strcmp(eventName, "eventCustomMenuItemSelect") == 0 ||
        strcmp(eventName, "SelectCustomMenuItem") == 0 ||
        strcmp(eventName, "eventItemSelect") == 0) {
        if (g_overlapMenu.open && g_overlapMenu.count > 0) {
            int idx = ArgInt(pArgs, numArgs, 0, -1);
            if (idx >= 0 && idx < g_overlapMenu.count) {
                g_overlapMenu.selected = idx;
                g_overlapMenu.SpeakSelected(nullptr, true);
            }
        }
    }
}

// ============================================================================
// Dynamic Submenus (custom_menu.lua: Tutorial, Versus, Mission, Online, etc.)
// ============================================================================
static void HandleCustomMenu(const char* eventName, const GFxValue* pArgs, uint32_t numArgs) {
    if (strcmp(eventName, "eventAddCustomMenuItem") == 0) {
        if (g_customMenu.open) g_customMenu.Clear();
        char desc[384] = {0}, title[192] = {0};
        if (ArgIsStr(pArgs, numArgs, 0)) KofResolveText(ArgStr(pArgs, numArgs, 0), desc, sizeof(desc));
        if (ArgIsStr(pArgs, numArgs, 1)) KofResolveText(ArgStr(pArgs, numArgs, 1), title, sizeof(title));
        if (!title[0] && desc[0]) {
            strncpy(title, desc, sizeof(title) - 1);
            desc[0] = '\0';
        }
        g_customMenu.Add(title, desc);
        return;
    }

    if (strcmp(eventName, "eventLockItem") == 0) {
        int idx = ArgInt(pArgs, numArgs, 0, -1);
        if (idx >= 0 && idx < g_customMenu.count) g_customMenu.items[idx].locked = ArgBool(pArgs, numArgs, 1, true);
        return;
    }

    if (strcmp(eventName, "eventCustomMenuItemSelect") == 0) {
        int idx = ArgInt(pArgs, numArgs, 0, -1);
        if (idx >= 0 && idx < g_customMenu.count) {
            g_customMenu.selected = idx;
            g_customMenu.SpeakSelected(nullptr, true);
        }
        return;
    }

    if (strcmp(eventName, "eventCustomMenuOpen") == 0) {
        g_customMenu.open = true;
        if (g_customMenu.selected < 0 && g_customMenu.count > 0) {
            g_customMenu.selected = 0;
            g_customMenu.SpeakSelected(nullptr, true);
        }
        return;
    }

    if (strcmp(eventName, "eventCustomMenuClose") == 0) {
        g_customMenu.Clear();
        if (!AnyCombatOverlayOpen()) {
            CombatRadarSetPaused(false);
        }
    }
}

// ============================================================================
// Options Screens (1-based indexing, focus filter, live values & button config)
// ============================================================================
static bool IsOptionFocusedCall(const GFxValue* pArgs, uint32_t numArgs) {
    bool hasFocusTag = false;
    for (uint32_t i = 0; i < numArgs; i++) {
        if (ArgIsStr(pArgs, numArgs, i)) {
            const char* s = ArgStr(pArgs, numArgs, i);
            if (strstr(s, UTF8_NON_FOCUS) != nullptr) return false;
            if (strstr(s, UTF8_FOCUS) != nullptr) hasFocusTag = true;
        }
    }
    return hasFocusTag || (numArgs < 3);
}

static void SpeakTrackedOption(OptionTracker& trk, int idx1Based, int total,
                               const char* titleKey, int rawVal, const char* formattedVal) {
    bool itemChanged = (idx1Based != trk.lastIdx);
    bool valChanged  = (rawVal != trk.lastVal);
    if (!itemChanged && !valChanged && !trk.pendingHeader[0]) return;

    trk.lastIdx = idx1Based;
    trk.lastVal = rawVal;

    char buf[384];
    buf[0] = '\0';
    size_t pos = 0;

    if (itemChanged || trk.pendingHeader[0]) {
        if (trk.pendingHeader[0]) {
            pos += _snprintf(buf + pos, sizeof(buf) - pos, "%s. ", trk.pendingHeader);
            trk.pendingHeader[0] = '\0';
        }
        char title[128];
        TranslateOrFallback(titleKey, titleKey, title, sizeof(title));
        pos += _snprintf(buf + pos, sizeof(buf) - pos, "%s", title);
        if (formattedVal && formattedVal[0]) {
            pos += _snprintf(buf + pos, sizeof(buf) - pos, ": %s", formattedVal);
        }
        pos += _snprintf(buf + pos, sizeof(buf) - pos, ", ");
        pos += _snprintf(buf + pos, sizeof(buf) - pos, T(STR_POS_OF_FMT), idx1Based, total);
    } else if (formattedVal && formattedVal[0]) {
        pos += _snprintf(buf + pos, sizeof(buf) - pos, "%s", formattedVal);
    }

    buf[sizeof(buf) - 1] = '\0';
    if (buf[0]) SpeechSpeakUtf8(buf, true);
}

static void SpeakOptionMenuEntry(int idx, bool includeHeader) {
    static const char* const KEYS[6] = {
        "UZA_GAME_OPTIONS", "UZA_SYSTEM_OPTIONS", "UZA_GRAPHICS_OPTIONS",
        "UZA_SOUND_OPTIONS", "UZA_BUTTON_CONFIG", "UZA_RANKING"
    };
    static const char* const DESCS[6] = {
        "OP_MESSAGE01", "OP_MESSAGE02", "OP_MESSAGE08",
        "OP_MESSAGE03", "OP_MESSAGE04", "OP_MESSAGE06"
    };
    if (idx < 0 || idx >= 6) return;
    char title[128], desc[384], buf[640];
    TranslateOrFallback(KEYS[idx], KEYS[idx], title, sizeof(title));
    TranslateOrFallback(DESCS[idx], "", desc, sizeof(desc));

    size_t pos = 0;
    buf[0] = '\0';
    if (includeHeader) pos += _snprintf(buf + pos, sizeof(buf) - pos, "%s. ", T(STR_OPTIONS));
    pos += _snprintf(buf + pos, sizeof(buf) - pos, T(STR_OPTIONS_POS_FMT), title, idx + 1);
    if (g_config.readDescriptions && desc[0]) pos += _snprintf(buf + pos, sizeof(buf) - pos, ". %s", desc);
    buf[sizeof(buf) - 1] = '\0';
    SpeechSpeakUtf8(buf, true);
}

static void HandleOptionScreens(const char* nodeName, const char* eventName,
                                const GFxValue* pArgs, uint32_t numArgs) {
    // 1. Options Hub (option_menuoption.lua)
    if (strstr(nodeName, "option_menuoption")) {
        if (strcmp(eventName, "eventOpenGameOptionMenu") == 0) {
            SpeakOptionMenuEntry(ArgInt(pArgs, numArgs, 0, 0), true);
        } else if (strcmp(eventName, "eventItemSelect") == 0) {
            SpeakOptionMenuEntry(ArgInt(pArgs, numArgs, 0, 0), false);
        }
        return;
    }

    // 2. Sound Options (option_soundoption.lua — SE: 1..7, GM: 1..6 without Voice Chat)
    if (strstr(nodeName, "option_soundoption")) {
        static const char* const KEYS_SE[7] = {
            "UZA_BGM_VOLUME", "UZA_AMBIENCE_VOLUME", "UZA_VOICE_VOLUME",
            "UZA_SE_VOLUME", "UZA_VOICE_CHAT_VOLUME", "UZA_BATTLE_BGM_SETTING", "UZA_DEFAULT"
        };
        static const char* const KEYS_GM[6] = {
            "UZA_BGM_VOLUME", "UZA_AMBIENCE_VOLUME", "UZA_VOICE_VOLUME",
            "UZA_SE_VOLUME", "UZA_BATTLE_BGM_SETTING", "UZA_DEFAULT"
        };
        const bool isGM = KofIsGlobalMatch();
        const int total = isGM ? 6 : 7;
        const int bgmSettingIdx = isGM ? 5 : 6;
        const int lastVolIdx    = isGM ? 4 : 5;
        if (strcmp(eventName, "eventOpenMenu") == 0) {
            g_soundOpt.Reset(T(STR_OPT_SOUND));
            return;
        }
        if (strcmp(eventName, "eventItemSelect") == 0) {
            if (!IsOptionFocusedCall(pArgs, numArgs)) return;
            int idx1 = ArgInt(pArgs, numArgs, 0, -1);
            int val  = ArgInt(pArgs, numArgs, 1, -1);
            if (idx1 < 1 || idx1 > total) return;

            char valStr[96] = {0};
            if (idx1 >= 1 && idx1 <= lastVolIdx && val >= 0) {
                int pct = (val <= 20) ? (val * 5) : val;
                _snprintf(valStr, sizeof(valStr) - 1, T(STR_PCT_FMT), pct);
            } else if (idx1 == bgmSettingIdx) {
                TranslateOrFallback(val == 0 ? "UZA_TYPE_A" : "UZA_TYPE_B",
                                    val == 0 ? T(STR_TYPE_A_FB) : T(STR_TYPE_B_FB), valStr, sizeof(valStr));
            }
            const char* key = isGM ? KEYS_GM[idx1 - 1] : KEYS_SE[idx1 - 1];
            SpeakTrackedOption(g_soundOpt, idx1, total, key, val, valStr);
        } else if (strcmp(eventName, "SetDefault") == 0 ||
                   (strcmp(eventName, "eventCursouAction") == 0 && ArgInt(pArgs, numArgs, 0, -1) == total)) {
            SpeechSpeakUtf8(T(STR_DEFAULTS_RESTORED), true);
        }
        return;
    }

    // 3. Game Options (option_gameoption.lua — SE: 1..4, GM: 1..6 with Input Delay Frame & Type)
    if (strstr(nodeName, "option_gameoption")) {
        static const char* const KEYS_SE[4] = { "UZA_CPU_LEVEL", "UZA_ROUND", "UZA_PLAY_TIME", "UZA_DEFAULT" };
        static const char* const KEYS_GM[6] = {
            "UZA_CPU_LEVEL", "UZA_ROUND", "UZA_PLAY_TIME",
            "UZA_INPUT_DELAY_FRAME", "UZA_INPUT_DELAY_TYPE", "UZA_DEFAULT"
        };
        static const char* const CPU_KEYS[5] = { "UZA_VERY_EASY", "UZA_EASY", "UZA_NORMAL", "UZA_HARD", "UZA_VERY_HARD" };
        const bool isGM = KofIsGlobalMatch();
        const int total = isGM ? 6 : 4;
        if (strcmp(eventName, "eventOpenMenu") == 0) {
            g_gameOpt.Reset(T(STR_OPT_GAME));
            if (ArgIsNum(pArgs, numArgs, 0)) {
                int v0 = ArgInt(pArgs, numArgs, 0, 2);
                char valStr[96] = {0};
                if (v0 >= 0 && v0 < 5) TranslateOrFallback(CPU_KEYS[v0], CPU_KEYS[v0], valStr, sizeof(valStr));
                SpeakTrackedOption(g_gameOpt, 1, total, KEYS_SE[0], v0, valStr);
            }
            return;
        }
        if (strcmp(eventName, "eventItemSelect") == 0) {
            if (!IsOptionFocusedCall(pArgs, numArgs)) return;
            int idx1 = ArgInt(pArgs, numArgs, 0, -1);
            int val  = ArgInt(pArgs, numArgs, 1, -1);
            if (idx1 < 1 || idx1 > total) return;

            char valStr[96] = {0};
            if (idx1 == 1 && val >= 0 && val < 5) {
                TranslateOrFallback(CPU_KEYS[val], CPU_KEYS[val], valStr, sizeof(valStr));
            } else if (idx1 == 2 && val >= 0) {
                static const int ROUNDS[3] = { 1, 3, 5 };
                int r = (val < 3) ? ROUNDS[val] : val;
                _snprintf(valStr, sizeof(valStr) - 1, T(STR_ROUNDS_FMT), r);
            } else if (idx1 == 3 && val >= 0) {
                if (val == 0) _snprintf(valStr, sizeof(valStr) - 1, "%s", T(STR_SEC_60));
                else if (val == 1) _snprintf(valStr, sizeof(valStr) - 1, "%s", T(STR_SEC_99));
                else if (val == 2) _snprintf(valStr, sizeof(valStr) - 1, "%s", T(STR_INFINITE));
                else _snprintf(valStr, sizeof(valStr) - 1, "%d", val);
            } else if (isGM && idx1 == 4 && val >= 0) {
                _snprintf(valStr, sizeof(valStr) - 1, "%d", val);
            } else if (isGM && idx1 == 5 && val >= 0) {
                TranslateOrFallback(val == 0 ? "KEY_FIXI_DELAY_INPUT" : "KEY_FLUC_DELAY_INPUT",
                                    val == 0 ? T(STR_FIXED_FB) : T(STR_VARIABLE_FB), valStr, sizeof(valStr));
            }
            const char* key = isGM ? KEYS_GM[idx1 - 1] : KEYS_SE[idx1 - 1];
            SpeakTrackedOption(g_gameOpt, idx1, total, key, val, valStr);
        } else if (strcmp(eventName, "eventCursouAction") == 0 && ArgInt(pArgs, numArgs, 0, -1) == total) {
            SpeechSpeakUtf8(T(STR_DEFAULTS_RESTORED), true);
        }
        return;
    }

    // 4. Graphics Options (option_graphicsoption.lua — SE: 1..5, GM: 1..4 without Frame Rate + 4K resolution!)
    if (strstr(nodeName, "option_graphicsoption")) {
        static const char* const KEYS_SE[5] = {
            "UZA_FRAME_RATE", "UZA_BG_RENDER", "UZA_DISPLAY_MODE", "UZA_RESOLUTION", "UZA_DEFAULT"
        };
        static const char* const KEYS_GM[4] = {
            "UZA_BG_RENDER", "UZA_DISPLAY_MODE", "UZA_RESOLUTION", "UZA_DEFAULT"
        };
        static const char* const RESOLUTIONS[12] = {
            "Auto", "640 x 360", "854 x 480", "960 x 540", "1024 x 576",
            "1280 x 720", "1366 x 768", "1600 x 900", "1920 x 1080", "2048 x 1152", "2560 x 1440", "3840 x 2160"
        };
        const bool isGM = KofIsGlobalMatch();
        const int total = isGM ? 4 : 5;
        if (strcmp(eventName, "eventOpenMenu") == 0) {
            g_gfxOpt.Reset(T(STR_OPT_GFX));
            if (ArgIsNum(pArgs, numArgs, 0)) {
                int v0 = ArgInt(pArgs, numArgs, 0, 0);
                char valStr[96] = {0};
                if (isGM) {
                    TranslateOrFallback(v0 == 0 ? "UZA_STATIC" : "UZA_DYNAMIC",
                                        v0 == 0 ? T(STR_STATIC_FB) : T(STR_DYNAMIC_FB), valStr, sizeof(valStr));
                    SpeakTrackedOption(g_gfxOpt, 1, total, KEYS_GM[0], v0, valStr);
                } else {
                    TranslateOrFallback(v0 == 0 ? "UZA_FIXED" : "UZA_VARIABLE",
                                        v0 == 0 ? T(STR_FIXED_FB) : T(STR_VARIABLE_FB), valStr, sizeof(valStr));
                    SpeakTrackedOption(g_gfxOpt, 1, total, KEYS_SE[0], v0, valStr);
                }
            }
            return;
        }
        if (strcmp(eventName, "eventItemSelect") == 0) {
            if (!IsOptionFocusedCall(pArgs, numArgs)) return;
            int idx1 = ArgInt(pArgs, numArgs, 0, -1);
            int val  = ArgInt(pArgs, numArgs, 1, -1);
            if (idx1 < 1 || idx1 > total) return;

            // Normalize GM's 1..4 indices to canonical SE item kind: 1=FrameRate, 2=BG, 3=Display, 4=Resolution, 5=Default
            int kind = isGM ? (idx1 + 1) : idx1;
            char valStr[96] = {0};
            if (kind == 1 && val >= 0) {
                TranslateOrFallback(val == 0 ? "UZA_FIXED" : "UZA_VARIABLE",
                                    val == 0 ? T(STR_FIXED_FB) : T(STR_VARIABLE_FB), valStr, sizeof(valStr));
            } else if (kind == 2 && val >= 0) {
                TranslateOrFallback(val == 0 ? "UZA_STATIC" : "UZA_DYNAMIC",
                                    val == 0 ? T(STR_STATIC_FB) : T(STR_DYNAMIC_FB), valStr, sizeof(valStr));
            } else if (kind == 3 && val >= 0) {
                static const char* const DM[3] = { "UZA_WINDOWED", "UZA_WINFULLSCREEN", "UZA_FULLSCREEN" };
                if (val < 3) TranslateOrFallback(DM[val], DM[val], valStr, sizeof(valStr));
            } else if (kind == 4 && val >= 0 && val < 12) {
                if (val == 0) TranslateOrFallback("UZA_AUTO", T(STR_AUTO_FB), valStr, sizeof(valStr));
                else strncpy(valStr, RESOLUTIONS[val], sizeof(valStr) - 1);
            }
            const char* key = isGM ? KEYS_GM[idx1 - 1] : KEYS_SE[idx1 - 1];
            SpeakTrackedOption(g_gfxOpt, idx1, total, key, val, valStr);
        } else if (strcmp(eventName, "eventCursouAction") == 0 && ArgInt(pArgs, numArgs, 0, -1) == total) {
            SpeechSpeakUtf8(T(STR_DEFAULTS_RESTORED), true);
        }
        return;
    }

    // 5. System Options (option_systemoption.lua — 3 items on PC)
    if (strstr(nodeName, "option_systemoption")) {
        static const char* const KEYS_PC[3] = { "UZA_LANGUAGE", "VIBRATION", "UZA_DEFAULT" };
        static const StrId LANG_STR_IDS[9] = {
            STR_LANG_JA, STR_LANG_EN, STR_LANG_DE, STR_LANG_IT, STR_LANG_ES,
            STR_LANG_FR, STR_LANG_ZH_CN, STR_LANG_ZH_TW, STR_LANG_KO
        };
        if (strcmp(eventName, "eventOpenMenu") == 0) {
            g_sysOpt.Reset(T(STR_OPT_SYSTEM));
            if (ArgIsNum(pArgs, numArgs, 0)) {
                int langVal = ArgInt(pArgs, numArgs, 0, 4);
                const char* langName = (langVal >= 0 && langVal < 9) ? T(LANG_STR_IDS[langVal]) : "";
                SpeakTrackedOption(g_sysOpt, 1, 3, KEYS_PC[0], langVal, langName);
            }
            return;
        }
        if (strcmp(eventName, "eventItemSelect") == 0) {
            if (!IsOptionFocusedCall(pArgs, numArgs)) return;
            int idx1 = ArgInt(pArgs, numArgs, 0, -1);
            int val  = ArgInt(pArgs, numArgs, 1, -1);
            if (idx1 < 1 || idx1 > 3) return;

            char valStr[96] = {0};
            if (idx1 == 1 && val >= 0 && val < 9) {
                strncpy(valStr, T(LANG_STR_IDS[val]), sizeof(valStr) - 1);
            } else if (idx1 == 2 && val >= 0) {
                TranslateOrFallback(val ? "UZA_ON" : "UZA_OFF",
                                    val ? T(STR_ON_FB) : T(STR_OFF_FB), valStr, sizeof(valStr));
            }
            SpeakTrackedOption(g_sysOpt, idx1, 3, KEYS_PC[idx1 - 1], val, valStr);
        } else if (strcmp(eventName, "eventCursouAction") == 0 && ArgInt(pArgs, numArgs, 0, -1) == 3) {
            SpeechSpeakUtf8(T(STR_DEFAULTS_RESTORED), true);
        }
        return;
    }

    // 6. Button Configuration (option_buttonoption.lua)
    if (strstr(nodeName, "option_buttonoption")) {
        static const StrId BTN_IDS[19] = {
            STR_BTN_0, STR_BTN_1, STR_BTN_2, STR_BTN_3, STR_BTN_4, STR_BTN_5,
            STR_BTN_6, STR_BTN_7, STR_BTN_8, STR_BTN_9, STR_BTN_10, STR_BTN_11,
            STR_BTN_12, STR_BTN_13, STR_BTN_14, STR_BTN_15, STR_BTN_16, STR_BTN_17, STR_BTN_18
        };

        auto FormatKeyName = [](const char* raw) -> const char* {
            if (!raw || !raw[0]) return T(STR_KEY_UNASSIGNED);
            if (strcmp(raw, ",") == 0) return T(STR_KEY_COMMA);
            if (strcmp(raw, ".") == 0) return T(STR_KEY_PERIOD);
            if (strcmp(raw, ";") == 0) return T(STR_KEY_SEMICOLON);
            if (strcmp(raw, ":") == 0) return T(STR_KEY_COLON);
            if (strcmp(raw, "/") == 0) return T(STR_KEY_SLASH);
            if (strcmp(raw, "\\") == 0) return T(STR_KEY_BACKSLASH);
            if (strcmp(raw, "[") == 0) return T(STR_KEY_LBRACKET);
            if (strcmp(raw, "]") == 0) return T(STR_KEY_RBRACKET);
            if (strcmp(raw, "-") == 0) return T(STR_KEY_MINUS);
            if (strcmp(raw, "=") == 0) return T(STR_KEY_EQUALS);
            if (strcmp(raw, "'") == 0) return T(STR_KEY_APOSTROPHE);
            if (strcmp(raw, "`") == 0) return T(STR_KEY_GRAVE);
            if (_stricmp(raw, "Spacebar") == 0 || _stricmp(raw, "Space") == 0) return T(STR_KEY_SPACE);
            if (_stricmp(raw, "Backspace") == 0) return T(STR_KEY_BACKSPACE);
            if (_stricmp(raw, "Up") == 0) return T(STR_KEY_UP);
            if (_stricmp(raw, "Down") == 0) return T(STR_KEY_DOWN);
            if (_stricmp(raw, "Left") == 0) return T(STR_KEY_LEFT);
            if (_stricmp(raw, "Right") == 0) return T(STR_KEY_RIGHT);
            if (_stricmp(raw, "Tab") == 0) return T(STR_KEY_TAB);
            if (_stricmp(raw, "LShift") == 0) return T(STR_KEY_LSHIFT);
            if (_stricmp(raw, "RShift") == 0) return T(STR_KEY_RSHIFT);
            if (_stricmp(raw, "LControl") == 0 || _stricmp(raw, "LCtrl") == 0) return T(STR_KEY_LCTRL);
            if (_stricmp(raw, "RControl") == 0 || _stricmp(raw, "RCtrl") == 0) return T(STR_KEY_RCTRL);
            if (_stricmp(raw, "LAlt") == 0) return T(STR_KEY_LALT);
            if (_stricmp(raw, "RAlt") == 0) return T(STR_KEY_RALT);
            return raw;
        };

        auto FormatDeviceName = [](const char* raw) -> const char* {
            if (!raw || !raw[0]) return T(STR_DEV_KEYBOARD);
            if (_stricmp(raw, "Keyboard") == 0) return T(STR_DEV_KEYBOARD);
            return raw;
        };

        if (strcmp(eventName, "eventOpenButtonOptionMenu") == 0) {
            CombatRadarSetPaused(true);
            g_trnCloseTick = 0;
            g_trnMenuHidden = false;
            g_btnOptOpen = true;
            memset(g_btnDevice, 0, sizeof(g_btnDevice));
            memset(g_btnKeys, 0, sizeof(g_btnKeys));
            g_btnCursor[0] = 0; g_btnCursor[1] = 0;
            g_btnWaitingKey[0] = false; g_btnWaitingKey[1] = false;
            g_btnJustFinishedInput[0] = false; g_btnJustFinishedInput[1] = false;
            g_btnLast1PTick = 0; g_btnLast1PRow = -1;
            g_btnOpenTick = GetTickCount();
            SpeechSpeakUtf8(T(STR_BTN_CFG_INTRO), true);
        } else if (strcmp(eventName, "eventSetDeviceText") == 0) {
            int pNum = ArgInt(pArgs, numArgs, 0, 1);
            int pid = (pNum == 2) ? 1 : 0;
            const char* dev = ArgStr(pArgs, numArgs, 1);
            if (dev[0]) {
                bool changed = strcmp(g_btnDevice[pid], dev) != 0;
                strncpy(g_btnDevice[pid], dev, sizeof(g_btnDevice[0]) - 1);
                if (changed && g_btnCursor[pid] == 0 && (GetTickCount() - g_btnOpenTick) > 250) {
                    char buf[160];
                    _snprintf(buf, sizeof(buf) - 1, T(STR_BTN_DEV_P_FMT), pid + 1, FormatDeviceName(dev));
                    SpeechSpeakUtf8(buf, true);
                }
            }
        } else if (strcmp(eventName, "ShowPleaseEnter") == 0) {
            int pNum = ArgInt(pArgs, numArgs, 0, 1);
            int pid = (pNum == 2) ? 1 : 0;
            bool show = ArgBool(pArgs, numArgs, 1, false);
            if (show) {
                g_btnWaitingKey[pid] = true;
                g_btnJustFinishedInput[pid] = false;
                char prompt[128], buf[192];
                TranslateOrFallback("UZA_PRESS_KEY", T(STR_BTN_PRESS_KEY_FB), prompt, sizeof(prompt));
                _snprintf(buf, sizeof(buf) - 1, T(STR_BTN_PRESS_P_FMT), pid + 1, prompt);
                SpeechSpeakUtf8(buf, true);
            } else {
                if (g_btnWaitingKey[pid]) {
                    g_btnJustFinishedInput[pid] = true;
                }
                g_btnWaitingKey[pid] = false;
            }
        } else if (strcmp(eventName, "eventSetButtonText") == 0) {
            int pid     = ArgInt(pArgs, numArgs, 0, 0);
            int slot    = ArgInt(pArgs, numArgs, 1, -1);
            int subSlot = ArgInt(pArgs, numArgs, 3, 0);
            if (pid >= 0 && pid < 2 && slot >= 0 && slot < MAX_BTN_ITEMS && subSlot == 0) {
                const char* keyStr = ArgStr(pArgs, numArgs, 2);
                bool changed = strcmp(g_btnKeys[pid][slot], keyStr) != 0;
                strncpy(g_btnKeys[pid][slot], keyStr, sizeof(g_btnKeys[0][0]) - 1);
                g_btnKeys[pid][slot][sizeof(g_btnKeys[0][0]) - 1] = '\0';

                if ((GetTickCount() - g_btnOpenTick) > 500 && g_btnCursor[pid] == (slot + 1)) {
                    const char* actName = (slot < 19) ? T(BTN_IDS[slot]) : T(STR_BTN_GENERIC);
                    const char* prettyKey = FormatKeyName(keyStr);
                    char buf[224];
                    if (changed) {
                        g_btnJustFinishedInput[pid] = false;
                        if (keyStr[0]) _snprintf(buf, sizeof(buf) - 1, T(STR_BTN_ASSIGNED_FMT), actName, prettyKey);
                        else           _snprintf(buf, sizeof(buf) - 1, T(STR_BTN_UNASSIGNED_FMT), actName);
                        SpeechSpeakUtf8(buf, true);
                    } else if (g_btnJustFinishedInput[pid]) {
                        g_btnJustFinishedInput[pid] = false;
                        _snprintf(buf, sizeof(buf) - 1, T(STR_BTN_UNCHANGED_FMT), actName, prettyKey);
                        SpeechSpeakUtf8(buf, true);
                    }
                }
            }
        } else if (strcmp(eventName, "eventBuildMappingList") == 0) {
            int pid = ArgInt(pArgs, numArgs, 0, 0);
            if (pid >= 0 && pid < 2 && g_btnJustFinishedInput[pid]) {
                g_btnJustFinishedInput[pid] = false;
                SpeechSpeakUtf8(T(STR_CANCELLED), true);
            }
        } else if (strcmp(eventName, "eventItemSelect") == 0) {
            const char* pTag = ArgStr(pArgs, numArgs, 0);
            int pid = (strcmp(pTag, "2P") == 0) ? 1 : 0;
            int newRow = ArgInt(pArgs, numArgs, 1, -1);
            if (newRow < 0) return;

            DWORD now = GetTickCount();
            if (pid == 0) {
                g_btnLast1PTick = now;
                g_btnLast1PRow = newRow;
            } else {
                if ((now - g_btnLast1PTick) <= 20 && newRow == g_btnLast1PRow) {
                    g_btnCursor[1] = newRow;
                    return;
                }
            }
            g_btnCursor[pid] = newRow;

            char msg[288];
            const char* pPrefix = (pid == 1) ? T(STR_P2_COMMA_PREFIX) : "";
            if (newRow == 0) {
                _snprintf(msg, sizeof(msg) - 1, T(STR_BTN_DEV_FMT), pPrefix,
                          FormatDeviceName(g_btnDevice[pid]));
            } else {
                int slot = newRow - 1;
                const char* actName = (slot >= 0 && slot < 19) ? T(BTN_IDS[slot]) : T(STR_BTN_GENERIC);
                const char* rawKey = (slot >= 0 && slot < MAX_BTN_ITEMS) ? g_btnKeys[pid][slot] : "";
                _snprintf(msg, sizeof(msg) - 1, "%s%s: %s", pPrefix, actName, FormatKeyName(rawKey));
            }
            SpeechSpeakUtf8(msg, true);
        } else if (strcmp(eventName, "eventConfigStart") == 0) {
            char txt[128];
            TranslateOrFallback("UZA_PRESS_KEY", T(STR_BTN_PRESS_KEY_FB), txt, sizeof(txt));
            SpeechSpeakUtf8(txt, true);
        } else if (strcmp(eventName, "eventDefaultAccept") == 0) {
            const char* pTag = ArgStr(pArgs, numArgs, 0);
            if (strcmp(pTag, "2P") == 0) SpeechSpeakUtf8(T(STR_BTN_DEFAULTS_P2), true);
            else                         SpeechSpeakUtf8(T(STR_BTN_DEFAULTS), true);
        }
    }
}

// ============================================================================
// Phase 3: Tutorial, Missions, Command List, Trials, Practice Menu, Story/Dialogue
// ============================================================================
static const char* GetCmdPageTitle(int page) {
    static const StrId kIds[3] = { STR_CMD_PAGE_0, STR_CMD_PAGE_1, STR_CMD_PAGE_2 };
    if (page < 0 || page > 2) page = 0;
    return T(kIds[page]);
}

static void SpeakCommandListEntry(int page, int idx, const char* prefix = nullptr) {
    if (page < 0 || page > 2) return;
    int cnt = g_cmdPageCount[page];
    if (idx < 0 || idx >= cnt) return;
    const CmdListEntry& e = g_cmdPages[page][idx];

    char nameFormatted[192], cmdFormatted[320];
    FormatCommandTokens(e.name, nameFormatted, sizeof(nameFormatted), g_config.numpadNotation);
    FormatCommandTokens(e.cmd, cmdFormatted, sizeof(cmdFormatted), g_config.numpadNotation);

    char buf[896];
    size_t pos = 0;
    buf[0] = '\0';
    if (prefix && prefix[0]) pos += _snprintf(buf + pos, sizeof(buf) - pos, "%s. ", prefix);
    pos += _snprintf(buf + pos, sizeof(buf) - pos, "%s", nameFormatted[0] ? nameFormatted : T(STR_MOVE_GENERIC));
    if (cmdFormatted[0]) pos += _snprintf(buf + pos, sizeof(buf) - pos, ": %s", cmdFormatted);
    if (e.type[0]) pos += _snprintf(buf + pos, sizeof(buf) - pos, ". %s", e.type);
    pos += _snprintf(buf + pos, sizeof(buf) - pos, ", ");
    pos += _snprintf(buf + pos, sizeof(buf) - pos, T(STR_POS_OF_FMT), idx + 1, cnt);
    buf[sizeof(buf) - 1] = '\0';
    SpeechSpeakUtf8(buf, true);
}

static void SpeakCommandListPage(int page, bool includeOpenHeader) {
    if (page < 0 || page > 2) page = 0;
    int cnt = g_cmdPageCount[page];
    int cur = g_cmdPageCursor[page];
    if (cur < 0 || cur >= cnt) cur = 0;

    char hdr[320];
    if (includeOpenHeader && g_cmdCharName[0]) {
        _snprintf(hdr, sizeof(hdr) - 1, T(STR_CMD_HDR_CHAR_FMT),
                  g_cmdCharName, page + 1, GetCmdPageTitle(page), cnt);
    } else if (includeOpenHeader) {
        _snprintf(hdr, sizeof(hdr) - 1, T(STR_CMD_HDR_FMT),
                  page + 1, GetCmdPageTitle(page), cnt);
    } else {
        _snprintf(hdr, sizeof(hdr) - 1, T(STR_CMD_PAGE_HDR_FMT),
                  page + 1, GetCmdPageTitle(page), cnt);
    }
    hdr[sizeof(hdr) - 1] = '\0';

    if (cnt > 0) {
        SpeakCommandListEntry(page, cur, hdr);
    } else {
        char emptyMsg[384];
        _snprintf(emptyMsg, sizeof(emptyMsg) - 1, T(STR_CMD_PAGE_EMPTY_FMT), hdr);
        emptyMsg[sizeof(emptyMsg) - 1] = '\0';
        SpeechSpeakUtf8(emptyMsg, true);
    }
}

static void SpeakCommandIconLegend() {
    SpeechSpeakUtf8(T(STR_CMD_ICON_LEGEND), true);
}

static void HandleCommandList(const char* eventName, const GFxValue* pArgs, uint32_t numArgs) {
    if (strcmp(eventName, "eventCommandListAddItem") == 0) {
        if (g_cmdOpen) {
            memset(g_cmdPageCount, 0, sizeof(g_cmdPageCount));
            memset(g_cmdPageCursor, 0, sizeof(g_cmdPageCursor));
            g_cmdOpen = false;
            g_cmdIconWindowOpen = false;
        }
        static const char* const TYPE_KEYS[5] = {
            "THROW_MOVES", "COMMAND_MOVES", "SPECIAL_MOVES",
            "SUPER_SPECIAL_MOVES", "MAX_SUPER_SPECIAL_MOVES"
        };
        static const StrId TYPE_FB_IDS[5] = {
            STR_CMD_TYPE_0, STR_CMD_TYPE_1, STR_CMD_TYPE_2, STR_CMD_TYPE_3, STR_CMD_TYPE_4
        };

        int t = ArgIsNum(pArgs, numArgs, 0) ? ArgInt(pArgs, numArgs, 0, 2) : 2;
        int page = (t <= 1) ? 0 : (t == 2 ? 1 : 2);

        if (g_cmdPageCount[page] < MAX_CMD_PER_PAGE) {
            CmdListEntry& e = g_cmdPages[page][g_cmdPageCount[page]];
            memset(&e, 0, sizeof(e));

            if (t >= 0 && t < 5) {
                TranslateOrFallback(TYPE_KEYS[t], T(TYPE_FB_IDS[t]), e.type, sizeof(e.type));
            }
            int sIdx = 0;
            for (uint32_t i = 0; i < numArgs; i++) {
                if (ArgIsStr(pArgs, numArgs, i)) {
                    if (sIdx == 0) KofResolveText(ArgStr(pArgs, numArgs, i), e.name, sizeof(e.name));
                    else if (sIdx == 1) KofResolveText(ArgStr(pArgs, numArgs, i), e.cmd, sizeof(e.cmd));
                    else if (sIdx == 2 && !e.type[0]) KofResolveText(ArgStr(pArgs, numArgs, i), e.type, sizeof(e.type));
                    sIdx++;
                }
            }
            g_cmdPageCount[page]++;
        }
    } else if (strcmp(eventName, "eventCommandListOpen") == 0) {
        CombatRadarSetPaused(true);
        g_trnCloseTick = 0;
        g_trnMenuHidden = false;
        LogSetScene("command_list");
        memset(g_cmdPageCursor, 0, sizeof(g_cmdPageCursor));
        g_cmdPage = ArgInt(pArgs, numArgs, 0, 0);
        if (g_cmdPage < 0 || g_cmdPage > 2) g_cmdPage = 0;
        g_cmdOpen = true;
        g_cmdIconWindowOpen = false;
        g_cmdCharName[0] = '\0';
        for (uint32_t i = 0; i < numArgs; i++) {
            if (ArgIsStr(pArgs, numArgs, i)) {
                KofCleanText(ArgStr(pArgs, numArgs, i), g_cmdCharName, sizeof(g_cmdCharName));
                break;
            }
        }
        SpeakCommandListPage(g_cmdPage, true);
    } else if (strcmp(eventName, "eventCommandListClose") == 0) {
        g_cmdOpen = false;
        g_cmdIconWindowOpen = false;
        memset(g_cmdPageCount, 0, sizeof(g_cmdPageCount));
        memset(g_cmdPageCursor, 0, sizeof(g_cmdPageCursor));
        g_cmdPage = 0;
        LogSetScene(g_trnOpen ? "practice_menu" : "battle");
        if (!AnyCombatOverlayOpen()) {
            CombatRadarSetPaused(false);
        }
    } else if (strcmp(eventName, "eventCommandListRollDown") == 0) {
        int cnt = g_cmdPageCount[g_cmdPage];
        if (cnt > 0) {
            if (g_cmdPageCursor[g_cmdPage] + 1 < cnt) {
                g_cmdPageCursor[g_cmdPage]++;
                SpeakCommandListEntry(g_cmdPage, g_cmdPageCursor[g_cmdPage]);
            } else {
                SpeakCommandListEntry(g_cmdPage, g_cmdPageCursor[g_cmdPage], T(STR_CMD_PAGE_END));
            }
        }
    } else if (strcmp(eventName, "eventCommandListRollUp") == 0) {
        int cnt = g_cmdPageCount[g_cmdPage];
        if (cnt > 0) {
            if (g_cmdPageCursor[g_cmdPage] > 0) {
                g_cmdPageCursor[g_cmdPage]--;
                SpeakCommandListEntry(g_cmdPage, g_cmdPageCursor[g_cmdPage]);
            } else {
                SpeakCommandListEntry(g_cmdPage, g_cmdPageCursor[g_cmdPage], T(STR_CMD_PAGE_START));
            }
        }
    } else if (strcmp(eventName, "eventCommandListNextPage") == 0) {
        g_cmdPage = (g_cmdPage + 1) % 3;
        SpeakCommandListPage(g_cmdPage, false);
    } else if (strcmp(eventName, "eventCommandListBackPage") == 0) {
        g_cmdPage = (g_cmdPage + 2) % 3;
        SpeakCommandListPage(g_cmdPage, false);
    } else if (strcmp(eventName, "eventOpenIconWindow") == 0) {
        g_cmdIconWindowOpen = true;
        SpeakCommandIconLegend();
    } else if (strcmp(eventName, "eventCloseIconWindow") == 0) {
        g_cmdIconWindowOpen = false;
        SpeechSpeakUtf8(T(STR_CMD_ICON_CLOSED), true);
    }
}

static void SpeakPracticeRow(int row, const char* prefix = nullptr) {
    char title[160] = {0};
    char val[160]   = {0};
    bool locked = false;

    if (row == 0) {
        TranslateOrFallback("UZA_START", T(STR_TRN_RESUME_FB), title, sizeof(title));
    } else if (row >= 1 && row <= 8) {
        int pg = (g_trnPage >= 0 && g_trnPage < 2) ? g_trnPage : 0;
        strncpy(title, g_trnTitles[pg][row], sizeof(title) - 1);
        strncpy(val, g_trnValues[pg][row], sizeof(val) - 1);
        locked = g_trnLocked[pg][row];
    } else if (row == 9) {
        TranslateOrFallback("UZA_DEFAULT", T(STR_TRN_DEFAULT_FB), title, sizeof(title));
    } else if (row == 10) {
        TranslateOrFallback("UZA_COMMAND_LIST", T(STR_TRN_CMDLIST_FB), title, sizeof(title));
    } else if (row == 11) {
        TranslateOrFallback("UZA_BUTTON_CONFIG", T(STR_TRN_BTNCFG_FB), title, sizeof(title));
    } else if (row == 12) {
        TranslateOrFallback("UZA_CHARACTER_SELECT", T(STR_TRN_CHARSEL_FB), title, sizeof(title));
    } else if (row == 13) {
        if (g_trnReturnRoom) TranslateOrFallback("UZA_RETURN_TO_ROOM", T(STR_TRN_RET_ROOM_FB), title, sizeof(title));
        else                 TranslateOrFallback("UZA_RETURN_TO_MENU", T(STR_TRN_RET_MENU_FB), title, sizeof(title));
    } else {
        _snprintf(title, sizeof(title) - 1, T(STR_OPT_NUM_FMT), row + 1);
    }

    char buf[448];
    size_t pos = 0;
    buf[0] = '\0';
    if (prefix && prefix[0]) pos += _snprintf(buf + pos, sizeof(buf) - pos, "%s. ", prefix);
    pos += _snprintf(buf + pos, sizeof(buf) - pos, "%s", title[0] ? title : T(STR_OPT_GENERIC));
    if (val[0]) pos += _snprintf(buf + pos, sizeof(buf) - pos, ": %s", val);
    if (locked) pos += _snprintf(buf + pos, sizeof(buf) - pos, "%s", T(STR_LOCKED_SUFFIX));
    buf[sizeof(buf) - 1] = '\0';
    SpeechSpeakUtf8(buf, true);
}

static void HandlePracticeMenu(const char* eventName, const GFxValue* pArgs, uint32_t numArgs) {
    if (strcmp(eventName, "eventTrainingMenuSetItemTitle") == 0) {
        int pg  = (numArgs >= 3) ? ArgInt(pArgs, numArgs, 0, 0) : 0;
        int row = (numArgs >= 3) ? ArgInt(pArgs, numArgs, 1, -1) : ArgInt(pArgs, numArgs, 0, -1);
        const char* raw = (numArgs >= 3) ? ArgStr(pArgs, numArgs, 2) : ArgStr(pArgs, numArgs, 1);
        if (pg >= 0 && pg < 2 && row >= 0 && row < 10) {
            KofResolveText(raw, g_trnTitles[pg][row], sizeof(g_trnTitles[0][0]));
        }
    } else if (strcmp(eventName, "eventTrainingMenuSetItemContents") == 0) {
        int pg  = (numArgs >= 3) ? ArgInt(pArgs, numArgs, 0, 0) : 0;
        int row = (numArgs >= 3) ? ArgInt(pArgs, numArgs, 1, -1) : ArgInt(pArgs, numArgs, 0, -1);
        uint32_t valArg = (numArgs >= 3) ? 2 : 1;
        if (pg >= 0 && pg < 2 && row >= 0 && row < 10) {
            char newVal[128] = {0};
            if (ArgIsStr(pArgs, numArgs, valArg)) {
                KofResolveText(ArgStr(pArgs, numArgs, valArg), newVal, sizeof(newVal));
            } else if (ArgIsNum(pArgs, numArgs, valArg)) {
                _snprintf(newVal, sizeof(newVal) - 1, "%.4g", pArgs[valArg].nValue);
            }
            bool changed = strcmp(g_trnValues[pg][row], newVal) != 0;
            strncpy(g_trnValues[pg][row], newVal, sizeof(g_trnValues[0][0]) - 1);
            g_trnValues[pg][row][sizeof(g_trnValues[0][0]) - 1] = '\0';
            if (g_trnOpen && changed && pg == g_trnPage && row == g_trnCursor && newVal[0]) {
                SpeechSpeakUtf8(newVal, true);
            }
        }
    } else if (strcmp(eventName, "eventTrainingMenuItemLock") == 0) {
        int pg  = (numArgs >= 3) ? ArgInt(pArgs, numArgs, 0, 0) : 0;
        int row = (numArgs >= 3) ? ArgInt(pArgs, numArgs, 1, -1) : ArgInt(pArgs, numArgs, 0, -1);
        bool lk = (numArgs >= 3) ? ArgBool(pArgs, numArgs, 2, false) : ArgBool(pArgs, numArgs, 1, false);
        if (pg >= 0 && pg < 2 && row >= 0 && row < 10) {
            g_trnLocked[pg][row] = lk;
        }
    } else if (strcmp(eventName, "eventTrainingMenuOpen") == 0) {
        CombatRadarSetPaused(true);
        LogSetScene("practice_menu");
        g_inPracticeMode = true;
        g_btnOptOpen = false;
        g_trnMenuHidden = false;
        g_trnCloseTick = 0;
        g_trnOpen = true;
        g_trnPage = ArgInt(pArgs, numArgs, 0, 0);
        if (g_trnPage < 0 || g_trnPage > 1) g_trnPage = 0;
        g_trnCursor = ArgInt(pArgs, numArgs, 1, 0);
        const char* retType = ArgStr(pArgs, numArgs, 2);
        g_trnReturnRoom = (strstr(retType, "ROOM") != nullptr);
        SpeakPracticeRow(g_trnCursor, T(STR_PRACTICE_MENU));
    } else if (strcmp(eventName, "eventTrainingMenuClose") == 0 ||
               strcmp(eventName, "eventTrainingMenuCloseRestart") == 0) {
        bool isRestart = (strcmp(eventName, "eventTrainingMenuCloseRestart") == 0);
        g_trnOpen = false;
        g_trnCursor = -1;
        EnsureStoryCs();
        EnterCriticalSection(&g_storyCs);
        g_trnPendingPagePrefix[0] = '\0';
        g_trnPendingPageTick = 0;
        LeaveCriticalSection(&g_storyCs);
        g_trnMenuHidden = false;
        // Arm a 400ms post-close check in UiReaderTick():
        //   - Normal resume clears SceneAdvanceLock (0x7F498C) -> 0 within ~200ms
        //   - Backspace (SELECT) hide leaves SceneAdvanceLock == 1 indefinitely!
        // Meanwhile CombatRadarTick() stays 100% silent whenever SceneAdvanceLock != 0.
        g_trnCloseTick = isRestart ? 0 : GetTickCount();
        LogSetScene("practice");
        if (isRestart) CombatRadarOnNewRound();
        if (!AnyCombatOverlayOpen()) {
            CombatRadarSetPaused(false);
        }
    } else if (strcmp(eventName, "eventItemSelect") == 0 || strcmp(eventName, "eventTrainingMenuSelectItem") == 0) {
        int row = ArgInt(pArgs, numArgs, 0, -1);
        if (row >= 0 && row <= 13) {
            g_trnCursor = row;
            char pendingPrefix[64] = {0};
            EnsureStoryCs();
            EnterCriticalSection(&g_storyCs);
            if (g_trnPendingPagePrefix[0] && (GetTickCount() - g_trnPendingPageTick) <= 120) {
                strncpy(pendingPrefix, g_trnPendingPagePrefix, sizeof(pendingPrefix) - 1);
                pendingPrefix[sizeof(pendingPrefix) - 1] = '\0';
            }
            g_trnPendingPagePrefix[0] = '\0';
            g_trnPendingPageTick = 0;
            LeaveCriticalSection(&g_storyCs);

            SpeakPracticeRow(row, pendingPrefix[0] ? pendingPrefix : nullptr);
        }
    } else if (strcmp(eventName, "eventMovePage") == 0) {
        int p = ArgInt(pArgs, numArgs, 0, g_trnPage);
        if (p < 0 || p > 1) p = (g_trnPage == 0) ? 1 : 0;
        g_trnPage = p;
        EnsureStoryCs();
        EnterCriticalSection(&g_storyCs);
        _snprintf(g_trnPendingPagePrefix, sizeof(g_trnPendingPagePrefix) - 1, T(STR_PAGE_2_FMT), p + 1);
        g_trnPendingPagePrefix[sizeof(g_trnPendingPagePrefix) - 1] = '\0';
        g_trnPendingPageTick = GetTickCount();
        LeaveCriticalSection(&g_storyCs);
    }
}

static void SpeakTrialCombo(const char* prefix, bool interrupt) {
    if (g_trialStepCount <= 0) {
        if (prefix && prefix[0]) SpeechSpeakUtf8(prefix, interrupt);
        return;
    }
    char full[1024];
    size_t pos = 0;
    full[0] = '\0';
    if (prefix && prefix[0]) {
        pos += _snprintf(full + pos, sizeof(full) - pos, T(STR_TRIAL_COMBO_PREFIX_FMT), prefix);
    } else {
        pos += _snprintf(full + pos, sizeof(full) - pos, "%s", T(STR_TRIAL_COMBO_HDR));
    }
    for (int i = 0; i < g_trialStepCount && pos + 16 < sizeof(full); i++) {
        char stepFmt[256];
        FormatCommandTokens(g_trialSteps[i], stepFmt, sizeof(stepFmt), g_config.numpadNotation);
        if (i > 0) pos += _snprintf(full + pos, sizeof(full) - pos, "%s", T(STR_TRIAL_THEN));
        pos += _snprintf(full + pos, sizeof(full) - pos, "%s", stepFmt);
    }
    full[sizeof(full) - 1] = '\0';
    SpeechSpeakUtf8(full, interrupt);
}

static void HandleTutorialMissionAndTrials(const char* nodeName, const char* eventName,
                                           const GFxValue* pArgs, uint32_t numArgs) {
    if (strcmp(eventName, "eventOpenInfomationWindow") == 0) {
        LogSetScene("tutorial");
        g_tutorialDialogOpen = true;
        CombatRadarSetPaused(true);
        return;
    }
    if (strcmp(eventName, "eventCloseInfomationWindow") == 0) {
        g_tutorialDialogOpen = false;
        if (!AnyCombatOverlayOpen()) {
            CombatRadarSetPaused(false);
        }
        return;
    }
    if (strcmp(eventName, "eventPrintMessageForInfomationWindow") == 0) {
        LogSetScene("tutorial");
        g_tutorialDialogOpen = true;
        CombatRadarSetPaused(true);
        for (uint32_t i = 0; i < numArgs; i++) {
            if (ArgIsStr(pArgs, numArgs, i)) {
                char text[768];
                ResolveAndFormat(ArgStr(pArgs, numArgs, i), text, sizeof(text));
                if (text[0]) { SpeechSpeakUtf8(text, false); return; }
            }
        }
        return;
    }

    if (strcmp(eventName, "eventOpenMissionWindow") == 0 || strcmp(eventName, "eventChangeMissionMessage") == 0) {
        for (uint32_t i = 0; i < numArgs; i++) {
            if (ArgIsStr(pArgs, numArgs, i)) {
                const char* raw = ArgStr(pArgs, numArgs, i);
                strncpy(g_activeMissionRaw, raw, sizeof(g_activeMissionRaw) - 1);
                g_activeMissionRaw[sizeof(g_activeMissionRaw) - 1] = '\0';
                g_missionActive = true;

                char fmt[640];
                ResolveAndFormat(raw, fmt, sizeof(fmt));
                if (fmt[0]) {
                    SpeechSpeakUtf8(fmt, true);
                }
                return;
            }
        }
        return;
    }
    if (strcmp(eventName, "eventCloseMissionWindow") == 0 || strcmp(eventName, "eventMissionErase") == 0) {
        g_missionActive = false;
        return;
    }

    if (strcmp(eventName, "eventPlayer1MissionCompleteAnimation") == 0 ||
        strcmp(eventName, "eventPlayer1MissionClearAnimation") == 0 ||
        strcmp(eventName, "eventPrintMissionComplete") == 0) {
        static DWORD lastP1ClearTick = 0;
        DWORD now = GetTickCount();
        if (lastP1ClearTick == 0 || (now - lastP1ClearTick) >= 600) {
            lastP1ClearTick = now;
            SpeechSpeakUtf8(T(STR_MISSION_CLEARED), false);
        }
        return;
    }
    if (strcmp(eventName, "eventPlayer2MissionCompleteAnimation") == 0) {
        static DWORD lastP2ClearTick = 0;
        DWORD now = GetTickCount();
        if (lastP2ClearTick == 0 || (now - lastP2ClearTick) >= 600) {
            lastP2ClearTick = now;
            SpeechSpeakUtf8(T(STR_P2_MISSION_CLEARED), false);
        }
        return;
    }
    if (strcmp(eventName, "eventPlayer1MissionStartAnimation") == 0 ||
        strcmp(eventName, "eventPlayer1MissionNextAnimation") == 0) {
        return;
    }

    if (ContainsNoCase(nodeName, "trial_menu")) {
        LogSetScene("trial_menu");
        if (strcmp(eventName, "eventMenuOpen") == 0) {
            CombatRadarSetPaused(true);
            g_trialMenuOpen = true;
            g_trialLevel = 0;
            g_trialStepCount = 0;
            g_trialNeedSpeakOnAdd = false;
            g_trialPendingSpeak = false;
            int charId = ArgInt(pArgs, numArgs, 0, -1);
            int trialNum = (g_trialMenuCursor >= 0) ? (g_trialMenuCursor + 1) : 1;
            char buf[224];
            if (charId >= 0) {
                char cname[128];
                ResolveCharacterName(charId, cname, sizeof(cname));
                _snprintf(buf, sizeof(buf) - 1, T(STR_TRIAL_MENU_CHAR_FMT), cname, trialNum);
            } else {
                _snprintf(buf, sizeof(buf) - 1, T(STR_TRIAL_MENU_FMT), trialNum);
            }
            buf[sizeof(buf) - 1] = '\0';
            SpeechSpeakUtf8(buf, true);
        } else if (strcmp(eventName, "eventItemSelect") == 0) {
            int idx = ArgInt(pArgs, numArgs, 0, -1);
            if (idx >= 0) {
                g_trialMenuCursor = idx;
                if (g_trialMenuOpen) {
                    char buf[96];
                    _snprintf(buf, sizeof(buf) - 1, T(STR_TRIAL_NUM_FMT), idx + 1);
                    SpeechSpeakUtf8(buf, true);
                }
            }
        } else if (strcmp(eventName, "eventItemDecision") == 0 || strcmp(eventName, "eventMenuClose") == 0) {
            g_trialMenuOpen = false;
            if (!AnyCombatOverlayOpen()) {
                CombatRadarSetPaused(false);
            }
        }
        return;
    }

    if (ContainsNoCase(nodeName, "trial_progress")) {
        LogSetScene("trial");
        if (strcmp(eventName, "eventSetTrialLevel") == 0) {
            g_inPracticeMode = false;
            g_trnScoreBoardOpen = false;
            g_p1ComboActive = false;
            g_p1ComboHits = 0;
            g_p1ComboLastDmg = 0;
            int prevLevel = g_trialLevel;
            g_trialLevel = ArgInt(pArgs, numArgs, 0, 1);
            g_trialCurrentStep = 0;
            // KOF XIII fires eventSetTrialLevel BEFORE ResetTrialList (eventClearTrialEvent + eventAddTrialEvent)
            // when advancing from Trial N to Trial N+1. Wait for new steps when advancing from a previous trial;
            // on the very first trial (prevLevel == 0), also allow speaking if steps were already populated!
            g_trialNeedSpeakOnAdd = true;
            if (prevLevel == 0 && g_trialStepCount > 0) {
                g_trialPendingSpeak = true;
                g_trialPendingTick = GetTickCount();
            } else {
                g_trialPendingSpeak = false;
            }
        } else if (strcmp(eventName, "eventClearTrialEvent") == 0) {
            g_trialStepCount = 0; g_trialCurrentStep = 0;
            g_trialPendingSpeak = false;
        } else if (strcmp(eventName, "eventAddTrialEvent") == 0) {
            if (g_trialStepCount < MAX_TRIAL_STEPS) {
                for (uint32_t i = 0; i < numArgs; i++) {
                    if (ArgIsStr(pArgs, numArgs, i)) {
                        KofResolveText(ArgStr(pArgs, numArgs, i), g_trialSteps[g_trialStepCount], sizeof(g_trialSteps[0]));
                        g_trialStepCount++;
                        if (g_trialNeedSpeakOnAdd) {
                            g_trialPendingSpeak = true;
                            g_trialPendingTick = GetTickCount();
                        }
                        break;
                    }
                }
            }
        } else if (strcmp(eventName, "eventOpenTrialCommandWindow") == 0) {
            g_trialCurrentStep = 0;
            g_trialPendingSpeak = false;
            g_trialNeedSpeakOnAdd = false;
            SpeakTrialCombo(nullptr, true);
        } else if (strcmp(eventName, "eventNextTrialEvent") == 0) {
            g_trialCurrentStep++;
            if (g_trialCurrentStep < g_trialStepCount) {
                char stepFmt[256];
                FormatCommandTokens(g_trialSteps[g_trialCurrentStep], stepFmt, sizeof(stepFmt), g_config.numpadNotation);
                SpeechSpeakUtf8(stepFmt, true);
            }
        } else if (strcmp(eventName, "eventRestartTrialEvent") == 0) {
            g_trialCurrentStep = 0;
        } else if (strcmp(eventName, "eventStartCompleteAnimation") == 0) {
            SpeechSpeakUtf8(T(STR_TRIAL_CLEARED), true);
        }
    }
}

static void HandleStoryAndDialogue(const char* nodeName, const char* eventName,
                                   const GFxValue* pArgs, uint32_t numArgs) {
    if (ContainsNoCase(nodeName, "dialogue")) {
        if (strcmp(eventName, "eventDialogueSceneSetup") == 0) {
            CombatRadarSetBattleActive(false);
            LogSetScene("dialogue");
            memset(g_dialogueSideChar, 0, sizeof(g_dialogueSideChar));
            g_dialogueLastSpeaker[0] = '\0';
        } else if (strcmp(eventName, "eventDialogueSetImage") == 0 ||
                   strcmp(eventName, "eventDialogueWindowToneUp") == 0) {
            // Real signature seen in log: eventDialogueSetImage(side 1..2, "00_03", ...)
            // and eventDialogueWindowToneUp(side 1..2, "04_03", ...)
            int side = ArgInt(pArgs, numArgs, 0, -1);
            const char* img = ArgStr(pArgs, numArgs, 1);
            if (side >= 1 && side <= 2 && img[0]) {
                int cid = ParseDialogueCharId(img);
                if (cid >= 0 && cid <= 0x25) {
                    ResolveCharacterName(cid, g_dialogueSideChar[side], sizeof(g_dialogueSideChar[0]));
                }
            }
        } else if (strcmp(eventName, "eventDialogueRenderingMessage") == 0) {
            // Real signature seen in log: eventDialogueRenderingMessage(side 1..2, "¿No vas a usar...?", 32, false)
            int side = ArgInt(pArgs, numArgs, 0, -1);
            const char* rawText = "";
            for (uint32_t i = 0; i < numArgs; i++) {
                if (ArgIsStr(pArgs, numArgs, i)) { rawText = ArgStr(pArgs, numArgs, i); break; }
            }
            char text[768];
            ResolveAndFormat(rawText, text, sizeof(text));
            if (text[0]) {
                const char* spk = (side >= 1 && side <= 2 && g_dialogueSideChar[side][0]) ? g_dialogueSideChar[side] : "";
                char buf[896];
                if (spk[0] && strcmp(spk, g_dialogueLastSpeaker) != 0) {
                    strncpy(g_dialogueLastSpeaker, spk, sizeof(g_dialogueLastSpeaker) - 1);
                    g_dialogueLastSpeaker[sizeof(g_dialogueLastSpeaker) - 1] = '\0';
                    _snprintf(buf, sizeof(buf) - 1, "%s: %s", spk, text);
                } else {
                    strncpy(buf, text, sizeof(buf) - 1);
                }
                buf[sizeof(buf) - 1] = '\0';
                SpeechSpeakUtf8(buf, true);
            }
        } else if (strcmp(eventName, "eventDialogueSceneEnd") == 0) {
            memset(g_dialogueSideChar, 0, sizeof(g_dialogueSideChar));
            g_dialogueLastSpeaker[0] = '\0';
        }
        return;
    }

    if (ContainsNoCase(nodeName, "story_select")) {
        if (strcmp(eventName, "eventAddItem") == 0) {
            if (g_storySelectMenu.open) g_storySelectMenu.Clear();
            char title[192] = {0};
            char desc[384]  = {0};
            int sIdx = 0;
            for (uint32_t i = 0; i < numArgs; i++) {
                if (ArgIsStr(pArgs, numArgs, i)) {
                    const char* raw = ArgStr(pArgs, numArgs, i);
                    if (sIdx == 0) TranslateOrFallback(raw, raw, title, sizeof(title));
                    else if (sIdx == 1) TranslateOrFallback(raw, raw, desc, sizeof(desc));
                    sIdx++;
                }
            }
            g_storySelectMenu.Add(title, desc);
        } else if (strcmp(eventName, "eventStartSelectScene") == 0) {
            LogSetScene("story_select");
            g_storySelectMenu.open = true;
            g_storySelectMenu.selected = ArgInt(pArgs, numArgs, 0, 0);
            if (g_storySelectMenu.selected < 0 || g_storySelectMenu.selected >= g_storySelectMenu.count) g_storySelectMenu.selected = 0;
            // Real signature seen in log: eventStartSelectScene(0, "The King of Fighters, el festival...")
            if (ArgIsStr(pArgs, numArgs, 1) && g_storySelectMenu.selected < g_storySelectMenu.count) {
                char desc[384];
                KofCleanText(ArgStr(pArgs, numArgs, 1), desc, sizeof(desc));
                if (desc[0]) {
                    strncpy(g_storySelectMenu.items[g_storySelectMenu.selected].desc, desc,
                            sizeof(g_storySelectMenu.items[0].desc) - 1);
                }
            }
            g_storySelectMenu.SpeakSelected(T(STR_CHOOSE_OPTION), true);
        } else if (strcmp(eventName, "eventSelectItem") == 0) {
            int idx = ArgInt(pArgs, numArgs, 0, -1);
            if (idx >= 0 && idx < g_storySelectMenu.count) {
                g_storySelectMenu.selected = idx;
                if (ArgIsStr(pArgs, numArgs, 1)) {
                    char desc[384];
                    KofCleanText(ArgStr(pArgs, numArgs, 1), desc, sizeof(desc));
                    if (desc[0]) {
                        strncpy(g_storySelectMenu.items[idx].desc, desc,
                                sizeof(g_storySelectMenu.items[0].desc) - 1);
                    }
                }
                g_storySelectMenu.SpeakSelected(nullptr, true);
            }
        } else if (strcmp(eventName, "eventExitSelectScene") == 0) {
            g_storySelectMenu.Clear();
        }
        return;
    }

    if (ContainsNoCase(nodeName, "story_chapter_select")) {
        if (strcmp(eventName, "eventAddChapterPanel") == 0) {
            if (g_storyChapterMenu.open) g_storyChapterMenu.Clear();
            const char* chapId = ArgStr(pArgs, numArgs, 0);
            bool isVisible = ArgIsBool(pArgs, numArgs, 1) ? ArgBool(pArgs, numArgs, 1, true) : true;
            bool isNew     = ArgIsBool(pArgs, numArgs, 2) ? ArgBool(pArgs, numArgs, 2, false) : false;

            char title[192] = {0};
            if (!isVisible) {
                strncpy(title, T(STR_CHAPTER_LOCKED), sizeof(title) - 1);
            } else if (chapId[0]) {
                char key[128];
                _snprintf(key, sizeof(key) - 1, "CHAPTER_%s", chapId);
                key[sizeof(key) - 1] = '\0';
                char baseTitle[160] = {0};
                TranslateOrFallback(key, chapId, baseTitle, sizeof(baseTitle));
                if (isNew) {
                    _snprintf(title, sizeof(title) - 1, "%s%s", baseTitle, T(STR_NEW_SUFFIX));
                } else {
                    strncpy(title, baseTitle, sizeof(title) - 1);
                }
            } else {
                _snprintf(title, sizeof(title) - 1, T(STR_CHAPTER_NUM_FMT), g_storyChapterMenu.count + 1);
            }
            title[sizeof(title) - 1] = '\0';
            g_storyChapterMenu.Add(title, "");
        } else if (strcmp(eventName, "eventOpenChapterSelect") == 0) {
            LogSetScene("story_chapters");
            g_storyCutsceneActive = false;
            ResetStoryCutsceneState();
            g_storyChapterMenu.open = true;
            g_storyChapterMenu.selected = ArgInt(pArgs, numArgs, 0, 0);
            if (g_storyChapterMenu.selected < 0 || g_storyChapterMenu.selected >= g_storyChapterMenu.count) g_storyChapterMenu.selected = 0;
            if (g_storyChapterMenu.count > 0) g_storyChapterMenu.SpeakSelected(T(STR_CHAPTER_SELECT), true);
            else SpeechSpeakUtf8(T(STR_CHAPTER_SELECT), true);
        } else if (strcmp(eventName, "eventMoveCursorPosition") == 0) {
            int idx = ArgInt(pArgs, numArgs, 0, -1);
            if (idx >= 0 && idx < g_storyChapterMenu.count) {
                g_storyChapterMenu.selected = idx;
                g_storyChapterMenu.SpeakSelected(nullptr, true);
            } else if (idx >= 0) {
                char buf[64];
                _snprintf(buf, sizeof(buf) - 1, T(STR_CHAPTER_NUM_FMT), idx + 1);
                SpeechSpeakUtf8(buf, true);
            }
        }
        return;
    }

    if (ContainsNoCase(nodeName, "story_team_select")) {
        if (strcmp(eventName, "eventItemSetting") == 0) {
            if (g_storyTeamMenu.open) g_storyTeamMenu.Clear();
            char title[192] = {0};
            for (uint32_t i = 0; i < numArgs; i++) {
                if (ArgIsStr(pArgs, numArgs, i)) { KofResolveText(ArgStr(pArgs, numArgs, i), title, sizeof(title)); break; }
            }
            if (!title[0]) _snprintf(title, sizeof(title) - 1, T(STR_TEAM_NUM_FMT), g_storyTeamMenu.count + 1);
            g_storyTeamMenu.Add(title, "");
        } else if (strcmp(eventName, "eventMenuOpen") == 0) {
            LogSetScene("story_team_select");
            g_storyTeamMenu.open = true;
            g_storyTeamMenu.selected = ArgInt(pArgs, numArgs, 0, 0);
            if (g_storyTeamMenu.count > 0) g_storyTeamMenu.SpeakSelected(T(STR_TEAM_SELECT), true);
            else SpeechSpeakUtf8(T(STR_TEAM_SELECT), true);
        } else if (strcmp(eventName, "eventItemSelect") == 0) {
            int idx = ArgInt(pArgs, numArgs, 0, -1);
            if (idx >= 0 && idx < g_storyTeamMenu.count) {
                g_storyTeamMenu.selected = idx;
                g_storyTeamMenu.SpeakSelected(nullptr, true);
            } else if (idx >= 0) {
                char buf[64];
                _snprintf(buf, sizeof(buf) - 1, T(STR_TEAM_NUM_FMT), idx + 1);
                SpeechSpeakUtf8(buf, true);
            }
        } else if (strcmp(eventName, "eventMenuClose") == 0) {
            g_storyTeamMenu.Clear();
        }
    }
}

// ============================================================================
// Controller, Character, Order, Stage & Continue screens
// ============================================================================
static void HandleControllerSelect(const char* eventName, const GFxValue* pArgs, uint32_t numArgs) {
    if (strcmp(eventName, "eventOpenContorollerSelect") == 0) {
        LogSetScene("controller_select");
        SpeechSpeakUtf8(T(STR_CTRL_SELECT_INTRO), true);
    } else if (strcmp(eventName, "eventChangeSide") == 0) {
        if (ArgBool(pArgs, numArgs, 2, false)) {
            bool isP2 = ArgBool(pArgs, numArgs, 0, false);
            SpeechSpeakUtf8(T(isP2 ? STR_P2 : STR_P1), true);
        }
    } else if (strcmp(eventName, "eventChangeSideCPU") == 0) {
    } else if (strcmp(eventName, "eventChangeCenter") == 0) {
        if (ArgBool(pArgs, numArgs, 2, false)) {
            SpeechSpeakUtf8(T(STR_CTRL_CENTER), true);
        }
    } else if (strcmp(eventName, "eventSelectAccept") == 0) {
        SpeechSpeakUtf8(T(STR_CTRL_CONFIRMED), true);
    }
}

static void HandleCharacterSelect(const char* eventName, const GFxValue* pArgs, uint32_t numArgs) {
    if (strcmp(eventName, "eventStartMemberSelectScene") == 0) {
        LogSetScene("character_select");
        g_inPracticeMode = false;
        g_trnScoreBoardOpen = false;
        g_trialStepCount = 0;
        g_p1ComboActive = false; g_p1ComboHits = 0; g_p1ComboLastDmg = 0;
        g_p1TeamCount = 0; g_p2TeamCount = 0;
        g_lastCharaNameP1[0] = '\0'; g_lastCharaNameP2[0] = '\0';
        memset(g_p1TeamNames, 0, sizeof(g_p1TeamNames));
        memset(g_p2TeamNames, 0, sizeof(g_p2TeamNames));
        g_charaLastPid = -1;
        g_charaLastSpokenId[0] = -999; g_charaLastSpokenId[1] = -999;
        g_charaInColorSelect[0] = false; g_charaInColorSelect[1] = false;
        g_charaLastDecideTick[0] = 0; g_charaLastDecideTick[1] = 0;
        g_charaLastDecideId[0] = -999; g_charaLastDecideId[1] = -999;
        g_charaLastColorStartTick[0] = 0; g_charaLastColorStartTick[1] = 0;
        g_charaIntroPending = true;
        g_charaInputReady[0] = false; g_charaInputReady[1] = false;
        g_charaP1ReadyTick = 0;
        g_charaFinishTick[0] = 0; g_charaFinishTick[1] = 0;
        g_stageCount = 0; g_stageCursor = -1;
        AudioDescCancelStageSelect();
        // Do NOT speak the intro prompt yet: MemberSelectScene locks input for 81 frames
        // and TeamOrganize locks input for another 68 frames (~2.48s total). We announce the
        // prompt together with the starting fighter once AvatarSelectThread unlocks controls.
    } else if (strcmp(eventName, "eventExitMemberSelectScene") == 0) {
        g_charaLastPid = -1;
        g_charaLastSpokenId[0] = -999; g_charaLastSpokenId[1] = -999;
        g_charaInColorSelect[0] = false; g_charaInColorSelect[1] = false;
        g_charaIntroPending = false;
        g_charaInputReady[0] = false; g_charaInputReady[1] = false;
        g_charaP1ReadyTick = 0;
        AudioDescCancelCharSelect();
    } else if (strcmp(eventName, "eventCharacterSelectModeStart") == 0) {
        int pid = ArgInt(pArgs, numArgs, 0, 0);
        int charId = ArgInt(pArgs, numArgs, 1, -1);
        if (pid < 0 || pid > 1) pid = 0;

        char name[128] = {0};
        if (charId >= 0 || charId == -1 || charId == -2) {
            ResolveCharacterName(charId, name, sizeof(name));
            char* dst = (pid == 1) ? g_lastCharaNameP2 : g_lastCharaNameP1;
            strncpy(dst, name, 95);
            dst[95] = '\0';
        }

        // Verified in script/main.lua:
        // - TeamOrganize pre-animation call passes 3 args: (pid, avatarId, bool isMemberMax)
        //   while controls remain locked for 68 frames (~1.13s: YieldFrame 27 + 25 + 16).
        // - AvatarSelectThread passes 2 args: (pid, avatarId) on the exact frame controls unlock!
        bool isPreAnim = (numArgs >= 3 && ArgIsBool(pArgs, numArgs, 2));
        if (isPreAnim) {
            g_charaInputReady[pid] = false;
            return;
        }

        g_charaInColorSelect[pid] = false;
        bool wasReady = g_charaInputReady[pid];
        g_charaInputReady[pid] = true;

        // In Online matches, ignore the remote opponent's cursor/mode transitions so they never interrupt us
        int onlineLocalPid = CombatRadarGetOnlineLocalPid();
        if (onlineLocalPid >= 0 && pid != onlineLocalPid) {
            return;
        }

        if ((!wasReady || pid != g_charaLastPid || charId != g_charaLastSpokenId[pid]) && name[0]) {
            g_charaLastPid = pid;
            g_charaLastSpokenId[pid] = charId;
            DWORD now = GetTickCount();
            char buf[320];
            if (g_charaIntroPending && (pid == 0 || onlineLocalPid == pid)) {
                g_charaIntroPending = false;
                g_charaP1ReadyTick = now;
                char intro[192];
                TranslateOrFallback("CHARACTER_SELECT_MESSAGE_01", T(STR_CHAR_SELECT_FB), intro, sizeof(intro));
                if (pid == 1) {
                    char p2tag[160];
                    _snprintf(p2tag, sizeof(p2tag) - 1, T(STR_P2_COLON_FMT), name);
                    p2tag[sizeof(p2tag) - 1] = '\0';
                    _snprintf(buf, sizeof(buf) - 1, "%s. %s", intro, p2tag);
                } else {
                    _snprintf(buf, sizeof(buf) - 1, "%s. %s", intro, name);
                }
                buf[sizeof(buf) - 1] = '\0';
                SpeechSpeakUtf8(buf, true);
            } else if (pid == 1 && onlineLocalPid < 0) {
                g_charaIntroPending = false;
                bool interrupt = (g_charaP1ReadyTick == 0 || (now - g_charaP1ReadyTick) > 250);
                _snprintf(buf, sizeof(buf) - 1, T(STR_P2_COLON_FMT), name);
                buf[sizeof(buf) - 1] = '\0';
                SpeechSpeakUtf8(buf, interrupt);
            } else {
                g_charaIntroPending = false;
                _snprintf(buf, sizeof(buf) - 1, "%s", name);
                buf[sizeof(buf) - 1] = '\0';
                SpeechSpeakUtf8(buf, true);
            }
            AudioDescOnCharSelectCursor(charId);
        }
    } else if (strcmp(eventName, "eventCharacterCursorMove") == 0) {
        int pid = ArgInt(pArgs, numArgs, 0, 0);
        int charId = ArgInt(pArgs, numArgs, 1, -1);
        if (pid < 0 || pid > 1) pid = 0;

        // Online: ignore remote opponent's scrolling cursor completely
        int onlineLocalPid = CombatRadarGetOnlineLocalPid();
        if (onlineLocalPid >= 0 && pid != onlineLocalPid) {
            return;
        }
        // Ignore rollback/sync cursor echoes while inside Color Select or when staying on the same fighter
        if (g_charaInColorSelect[pid]) return;
        if (charId == g_charaLastSpokenId[pid]) return;

        g_charaInputReady[pid] = true;
        g_charaIntroPending = false;
        g_charaLastPid = pid;
        g_charaLastSpokenId[pid] = charId;

        char name[128];
        ResolveCharacterName(charId, name, sizeof(name));
        if (name[0]) {
            char* dst = (pid == 1) ? g_lastCharaNameP2 : g_lastCharaNameP1;
            strncpy(dst, name, 95);
            dst[95] = '\0';
            char buf[160];
            if (pid == 1 && onlineLocalPid < 0) _snprintf(buf, sizeof(buf) - 1, T(STR_P2_COLON_FMT), name);
            else                                _snprintf(buf, sizeof(buf) - 1, "%s", name);
            buf[sizeof(buf) - 1] = '\0';
            SpeechSpeakUtf8(buf, true);
            AudioDescOnCharSelectCursor(charId);
        } else {
            AudioDescCancelCharSelect();
        }
    } else if (strcmp(eventName, "eventSetSelectCharacterName") == 0 ||
               strcmp(eventName, "eventSettingSelectedCharacterName") == 0) {
        int pid = ArgInt(pArgs, numArgs, 0, 0);
        if (pid < 0 || pid > 1) pid = 0;
        if (ArgIsNum(pArgs, numArgs, 2)) {
            int slot   = ArgInt(pArgs, numArgs, 1, -1);
            int charId = ArgInt(pArgs, numArgs, 2, -1);
            if (charId >= 0) {
                char name[128];
                ResolveCharacterName(charId, name, sizeof(name));
                if (name[0]) {
                    char* dst = (pid == 1) ? g_lastCharaNameP2 : g_lastCharaNameP1;
                    strncpy(dst, name, 95);
                    dst[95] = '\0';
                    if (slot >= 0 && slot < 3) {
                        char* slotDst = (pid == 1) ? g_p2TeamNames[slot] : g_p1TeamNames[slot];
                        strncpy(slotDst, name, 95);
                        slotDst[95] = '\0';
                    }
                }
            }
        } else {
            int onlineLocalPid = CombatRadarGetOnlineLocalPid();
            for (uint32_t i = 0; i < numArgs; i++) {
                if (ArgIsStr(pArgs, numArgs, i)) {
                    char name[128];
                    KofResolveText(ArgStr(pArgs, numArgs, i), name, sizeof(name));
                    if (name[0]) {
                        char* dst = (pid == 1) ? g_lastCharaNameP2 : g_lastCharaNameP1;
                        strncpy(dst, name, 95);
                        dst[95] = '\0';
                        if (onlineLocalPid < 0 || pid == onlineLocalPid) {
                            SpeechSpeakUtf8(name, true);
                        }
                        break;
                    }
                }
            }
        }
    } else if (strcmp(eventName, "eventCharacterCursorDecision") == 0 ||
               strcmp(eventName, "eventPlayer1CursorDecision") == 0 ||
               strcmp(eventName, "eventPlayer2CursorDecision") == 0) {
        bool isP2 = (strcmp(eventName, "eventPlayer2CursorDecision") == 0) || (ArgInt(pArgs, numArgs, 0, 0) == 1);
        int pid = isP2 ? 1 : 0;
        int charId = ArgIsNum(pArgs, numArgs, 1) ? ArgInt(pArgs, numArgs, 1, -1) : -99;
        char resolved[128] = {0};
        if (charId != -99) {
            ResolveCharacterName(charId, resolved, sizeof(resolved));
            if (resolved[0]) {
                char* dst = isP2 ? g_lastCharaNameP2 : g_lastCharaNameP1;
                strncpy(dst, resolved, 95);
                dst[95] = '\0';
            }
        }
        int slot = ArgIsNum(pArgs, numArgs, 2) ? ArgInt(pArgs, numArgs, 2, 0) : (isP2 ? g_p2TeamCount : g_p1TeamCount);
        int& cnt = isP2 ? g_p2TeamCount : g_p1TeamCount;
        cnt = slot + 1;

        int onlineLocalPid = CombatRadarGetOnlineLocalPid();
        if (onlineLocalPid >= 0 && pid != onlineLocalPid) {
            return;
        }
        // Deduplicate GGPO rollback/network triple-fires within 450ms for the same fighter
        DWORD now = GetTickCount();
        if (charId == g_charaLastDecideId[pid] && (now - g_charaLastDecideTick[pid]) < 450) {
            return;
        }
        g_charaLastDecideId[pid]   = charId;
        g_charaLastDecideTick[pid] = now;
        g_charaInColorSelect[pid]  = true;

        const char* nm = resolved[0] ? resolved : (isP2 ? g_lastCharaNameP2 : g_lastCharaNameP1);
        char buf[192];
        if (nm[0]) _snprintf(buf, sizeof(buf) - 1, T(STR_CHAR_SELECTED_FMT), nm);
        else       _snprintf(buf, sizeof(buf) - 1, T(STR_CHAR_NUM_SELECTED_FMT), cnt);
        AudioDescCancelCharSelect();
        SpeechSpeakUtf8(buf, true);
    } else if (strcmp(eventName, "eventColorSelectModeStart") == 0) {
        int pid = ArgInt(pArgs, numArgs, 0, 0);
        if (pid < 0 || pid > 1) pid = 0;
        int onlineLocalPid = CombatRadarGetOnlineLocalPid();
        if (onlineLocalPid >= 0 && pid != onlineLocalPid) return;
        g_charaInColorSelect[pid] = true;
        DWORD now = GetTickCount();
        if ((now - g_charaLastColorStartTick[pid]) < 450) return;
        g_charaLastColorStartTick[pid] = now;
        AudioDescCancelCharSelect();
        SpeechSpeakUtf8(T(STR_COLOR_SELECT), false);
    } else if (strcmp(eventName, "eventColorPanelMove") == 0 ||
               strcmp(eventName, "eventPlayer1ColorPositionChange") == 0 ||
               strcmp(eventName, "eventPlayer2ColorPositionChange") == 0) {
        int pid = (strcmp(eventName, "eventPlayer2ColorPositionChange") == 0) ? 1 :
                  ((strcmp(eventName, "eventPlayer1ColorPositionChange") == 0) ? 0 : (numArgs > 1 ? ArgInt(pArgs, numArgs, 0, 0) : 0));
        if (pid < 0 || pid > 1) pid = 0;
        int onlineLocalPid = CombatRadarGetOnlineLocalPid();
        if (onlineLocalPid >= 0 && pid != onlineLocalPid) return;
        int colIdx = ArgInt(pArgs, numArgs, numArgs > 1 ? 1 : 0, 0);
        char buf[64];
        _snprintf(buf, sizeof(buf) - 1, T(STR_COLOR_NUM_FMT), colIdx + 1);
        SpeechSpeakUtf8(buf, true);
    } else if (strcmp(eventName, "eventColorSelectDecision") == 0 ||
               strcmp(eventName, "eventPlayer1ColorDecision") == 0 ||
               strcmp(eventName, "eventPlayer2ColorDecision") == 0) {
        int pid = (strcmp(eventName, "eventPlayer2ColorDecision") == 0) ? 1 :
                  ((strcmp(eventName, "eventPlayer1ColorDecision") == 0) ? 0 : ArgInt(pArgs, numArgs, 0, 0));
        if (pid < 0 || pid > 1) pid = 0;
        g_charaInColorSelect[pid] = false;
        g_charaLastSpokenId[pid]  = -999; // Allow next slot's starting fighter to announce cleanly
        int onlineLocalPid = CombatRadarGetOnlineLocalPid();
        if (onlineLocalPid >= 0 && pid != onlineLocalPid) return;
        SpeechSpeakUtf8(T(STR_COLOR_CONFIRMED), true);
    } else if (strcmp(eventName, "eventColorSelectCancel") == 0) {
        int pid = ArgInt(pArgs, numArgs, 0, 0);
        if (pid < 0 || pid > 1) pid = 0;
        g_charaInColorSelect[pid] = false;
        g_charaLastSpokenId[pid]  = -999;
        int onlineLocalPid = CombatRadarGetOnlineLocalPid();
        if (onlineLocalPid >= 0 && pid != onlineLocalPid) return;
        const char* nm = (pid == 1) ? g_lastCharaNameP2 : g_lastCharaNameP1;
        char buf[160];
        if (nm[0]) _snprintf(buf, sizeof(buf) - 1, T(STR_CANCELLED_CHAR_FMT), nm);
        else       _snprintf(buf, sizeof(buf) - 1, "%s", T(STR_CANCELLED));
        SpeechSpeakUtf8(buf, true);
    } else if (strcmp(eventName, "eventHandicapModeStart") == 0) {
        int pid = ArgInt(pArgs, numArgs, 0, 0);
        if (pid < 0 || pid > 1) pid = 0;
        int onlineLocalPid = CombatRadarGetOnlineLocalPid();
        if (onlineLocalPid >= 0 && pid != onlineLocalPid) return;
        AudioDescCancelCharSelect();
        int initIdx = ArgInt(pArgs, numArgs, 1, 2);
        const char* hname = GetHandicapName(initIdx);
        char buf[192];
        if (pid == 1 && onlineLocalPid < 0) {
            if (hname) _snprintf(buf, sizeof(buf) - 1, T(STR_HANDY_START_P2_FMT), hname);
            else       _snprintf(buf, sizeof(buf) - 1, "%s", T(STR_HANDY_START_P2_NO_VAL));
        } else {
            if (hname) _snprintf(buf, sizeof(buf) - 1, T(STR_HANDY_START_FMT), hname);
            else       _snprintf(buf, sizeof(buf) - 1, "%s", T(STR_HANDY_START_NO_VAL));
        }
        buf[sizeof(buf) - 1] = '\0';
        SpeechSpeakUtf8(buf, true);
    } else if (strcmp(eventName, "eventHandicapCursorMove") == 0) {
        int pid = numArgs > 1 ? ArgInt(pArgs, numArgs, 0, 0) : 0;
        int onlineLocalPid = CombatRadarGetOnlineLocalPid();
        if (onlineLocalPid >= 0 && pid != onlineLocalPid) return;
        int idx = ArgInt(pArgs, numArgs, numArgs > 1 ? 1 : 0, -1);
        const char* hname = GetHandicapName(idx);
        if (hname) {
            SpeechSpeakUtf8(hname, true);
        } else if (idx >= 0 && idx < 5) {
            char key[32], txt[128];
            _snprintf(key, sizeof(key) - 1, "UZA_HANDY_%d", idx + 1);
            TranslateOrFallback(key, key, txt, sizeof(txt));
            SpeechSpeakUtf8(txt, true);
        }
    } else if (strcmp(eventName, "eventHandicapDecision") == 0) {
        int pid = numArgs > 1 ? ArgInt(pArgs, numArgs, 0, 0) : 0;
        int onlineLocalPid = CombatRadarGetOnlineLocalPid();
        if (onlineLocalPid >= 0 && pid != onlineLocalPid) return;
        int idx = ArgInt(pArgs, numArgs, numArgs > 1 ? 1 : 0, -1);
        const char* hname = GetHandicapName(idx);
        char buf[160];
        if (hname) _snprintf(buf, sizeof(buf) - 1, T(STR_HANDY_CONFIRMED_FMT), hname);
        else       _snprintf(buf, sizeof(buf) - 1, "%s", T(STR_HANDY_CONFIRMED));
        buf[sizeof(buf) - 1] = '\0';
        SpeechSpeakUtf8(buf, true);
    } else if (strcmp(eventName, "eventRegistTeamModeStart") == 0) {
        int pid = numArgs >= 1 ? ArgInt(pArgs, numArgs, 0, 0) : 0;
        int onlineLocalPid = CombatRadarGetOnlineLocalPid();
        if (onlineLocalPid >= 0 && pid != onlineLocalPid) return;
        g_charaIntroPending = false;
        SpeechSpeakUtf8(T(STR_REGIST_TEAM_START), true);
    } else if (strcmp(eventName, "eventRegistTeamCursorMove") == 0) {
        int pid = numArgs > 1 ? ArgInt(pArgs, numArgs, 0, 0) : 0;
        int onlineLocalPid = CombatRadarGetOnlineLocalPid();
        if (onlineLocalPid >= 0 && pid != onlineLocalPid) return;
        int idx = ArgInt(pArgs, numArgs, numArgs > 1 ? 1 : 0, 0);
        char buf[64];
        _snprintf(buf, sizeof(buf) - 1, T(STR_TEAM_NUM_FMT), idx + 1);
        SpeechSpeakUtf8(buf, true);
    } else if (strcmp(eventName, "eventCharacterSelectFinish") == 0) {
        if (numArgs >= 3) {
            int pid = ArgInt(pArgs, numArgs, 0, 0);
            if (pid < 0 || pid > 1) pid = 0;
            DWORD now = GetTickCount();
            if (now - g_charaFinishTick[pid] > 300) {
                g_charaFinishTick[pid] = now;
                SpeechSpeakUtf8(T(pid == 1 ? STR_TEAM_P2_READY : STR_TEAM_READY), false);
            }
        }
    }
}

static void FlushOrderSelectPrompt() {
    if (g_orderPromptPending && g_orderPendingPrompt[0]) {
        g_orderPromptPending = false;
        SpeechSpeakUtf8(g_orderPendingPrompt, true);
        g_orderPendingPrompt[0] = '\0';
    }
}

static void HandleOrderAndStageSelect(const char* nodeName, const char* eventName,
                                      const GFxValue* pArgs, uint32_t numArgs) {
    if (strcmp(eventName, "eventStartOrderSelectScene") == 0) {
        LogSetScene("order_select");
        AudioDescCancelStageSelect();
        g_stageCount = 0; g_stageCursor = -1;
        g_orderDecidedCount[0] = 0;
        g_orderDecidedCount[1] = 0;
        g_orderTeamCount = 0;
        g_orderPromptPending = false;
        g_orderPendingPrompt[0] = '\0';

        // Identify the local player's side (0 = P1/Offline/Online Host, 1 = Online Guest P2!)
        int onlineLocalPid = CombatRadarGetOnlineLocalPid();
        g_orderLocalPid = (onlineLocalPid >= 0) ? onlineLocalPid : 0;
        char (*myTeam)[96] = (g_orderLocalPid == 1) ? g_p2TeamNames : g_p1TeamNames;

        // Read the authoritative local player's roster directly from GameData (works in Story, fixed teams,
        // rematches, Arcade, Versus, and Online as both Host P1 and Guest P2!).
        int teamIds[3] = {-1, -1, -1};
        int teamCnt = 0;
        if (KofReadPlayerTeamCharacters(g_orderLocalPid, teamIds, &teamCnt)) {
            g_orderTeamCount = teamCnt;
            if (teamCnt <= 1) {
                // 1v1 / Practice single-fighter mode: KOF XIII auto-skips order select immediately
                return;
            }
            if (teamCnt == 3) {
                for (int s = 0; s < 3; ++s) {
                    if (teamIds[s] >= 0) {
                        char cname[128];
                        ResolveCharacterName(teamIds[s], cname, sizeof(cname));
                        if (cname[0]) {
                            strncpy(myTeam[s], cname, 95);
                            myTeam[s][95] = '\0';
                        }
                    }
                }
            }
        }

        // Defer speaking until FadeIn(30) + stage preload finish and announce_select_order fires
        // (with a 1500ms fallback in UiReaderTick), so the prompt aligns with unlocked controls.
        char hdr[128];
        TranslateOrFallback("ORDER_SELECT_MESSAGE_01", T(STR_ORDER_HDR_FB), hdr, sizeof(hdr));
        if (myTeam[0][0] && myTeam[1][0] && myTeam[2][0]) {
            _snprintf(g_orderPendingPrompt, sizeof(g_orderPendingPrompt) - 1, T(STR_ORDER_PROMPT_NAMES),
                      hdr, myTeam[0], myTeam[1], myTeam[2]);
        } else {
            _snprintf(g_orderPendingPrompt, sizeof(g_orderPendingPrompt) - 1, T(STR_ORDER_PROMPT_GENERIC), hdr);
        }
        g_orderPendingPrompt[sizeof(g_orderPendingPrompt) - 1] = '\0';
        g_orderPromptPending = true;
        g_orderStartTick = GetTickCount();
    } else if (strcmp(eventName, "eventLoadStageSelect") == 0) {
        g_stageCount = 0;
        g_stageCursor = -1;
        AudioDescCancelStageSelect();
    } else if (strcmp(eventName, "eventOrderDecide") == 0) {
        int pid = ArgInt(pArgs, numArgs, 0, 0);
        if (pid == g_orderLocalPid) {
            g_orderPromptPending = false;
            char (*myTeam)[96] = (g_orderLocalPid == 1) ? g_p2TeamNames : g_p1TeamNames;
            static const char* const ORDER_KEYS[3] = { "UZA_1ST_MEMBER", "UZA_2ND_MEMBER", "UZA_3RD_MEMBER" };
            int slot = g_orderDecidedCount[g_orderLocalPid]++;
            char txt[128];
            if (slot >= 0 && slot < 3) TranslateOrFallback(ORDER_KEYS[slot], T(STR_ORDER_ASSIGNED_FB), txt, sizeof(txt));
            else _snprintf(txt, sizeof(txt) - 1, T(STR_ORDER_CONFIRMED_FMT), slot + 1);
            int pickedIdx = (numArgs >= 2 && ArgIsNum(pArgs, numArgs, 1)) ? ArgInt(pArgs, numArgs, 1, -1) : -1;
            if (pickedIdx >= 0 && pickedIdx < 3 && myTeam[pickedIdx][0]) {
                char named[224];
                _snprintf(named, sizeof(named) - 1, "%s: %s", txt, myTeam[pickedIdx]);
                named[sizeof(named) - 1] = '\0';
                SpeechSpeakUtf8(named, true);
            } else {
                SpeechSpeakUtf8(txt, true);
            }
        }
    } else if (strcmp(eventName, "eventOrderFix") == 0) {
        g_orderPromptPending = false;
        if (g_orderTeamCount == 1) return; // 1v1 Practice/Single skipped order select
        DWORD now = GetTickCount();
        if (now - g_orderLastAllTick > 1000) {
            g_orderLastAllTick = now;
            SpeechSpeakUtf8(T(STR_ORDER_COMPLETE), false);
        }
    } else if (strcmp(eventName, "eventOrderDecideAll") == 0) {
        g_orderPromptPending = false;
        if (g_orderTeamCount == 1) return; // 1v1 Practice/Single skipped order select
        int pid = ArgInt(pArgs, numArgs, 0, 0);
        if (pid == 0) {
            DWORD now = GetTickCount();
            if (now - g_orderLastAllTick > 400) {
                g_orderLastAllTick = now;
                SpeechSpeakUtf8(T(STR_ORDER_COMPLETE), true);
            }
        }
    } else if (strcmp(eventName, "eventAddStageNo") == 0) {
        g_orderPromptPending = false;
        if (g_stageCount < MAX_STAGES) {
            const char* s = ArgStr(pArgs, numArgs, 0);
            int stageId = 255;
            if (s[0]) {
                strncpy(g_stageNames[g_stageCount], GetStageFriendlyName(s), sizeof(g_stageNames[0]) - 1);
                if ((s[0] == 'b' || s[0] == 'B') && (s[1] == 'g' || s[1] == 'G') && s[2]) {
                    int val = 0;
                    for (const char* p = s + 2; *p; ++p) {
                        char c = *p;
                        if (c >= '0' && c <= '9') val = (val << 4) | (c - '0');
                        else if (c >= 'a' && c <= 'f') val = (val << 4) | (c - 'a' + 10);
                        else if (c >= 'A' && c <= 'F') val = (val << 4) | (c - 'A' + 10);
                        else break;
                    }
                    stageId = val;
                }
            } else {
                stageId = ArgInt(pArgs, numArgs, 0, g_stageCount);
                strncpy(g_stageNames[g_stageCount], GetStageFriendlyNameById(stageId), sizeof(g_stageNames[0]) - 1);
            }
            g_stageNames[g_stageCount][sizeof(g_stageNames[0]) - 1] = '\0';
            g_stageIds[g_stageCount] = stageId;
            g_stageCount++;
        }
    } else if (strcmp(eventName, "eventStartStageSelect") == 0 || strcmp(eventName, "eventOpenStageSelect") == 0) {
        LogSetScene("stage_select");
        g_stageCursor = ArgInt(pArgs, numArgs, 0, 0);
        char buf[256];
        if (g_stageCursor >= 0 && g_stageCursor < g_stageCount) {
            _snprintf(buf, sizeof(buf) - 1, T(STR_STAGE_SELECT_FMT),
                      GetStageFriendlyNameById(g_stageIds[g_stageCursor]), g_stageCursor + 1, g_stageCount);
            SpeechSpeakUtf8(buf, true);
            AudioDescOnStageSelectCursor(g_stageIds[g_stageCursor]);
        } else {
            _snprintf(buf, sizeof(buf) - 1, "%s", T(STR_STAGE_SELECT_HDR));
            SpeechSpeakUtf8(buf, true);
            AudioDescCancelStageSelect();
        }
    } else if ((ContainsNoCase(nodeName, "stage_select") || ContainsNoCase(nodeName, "order_select")) &&
               (strcmp(eventName, "eventItemSelect") == 0 || strcmp(eventName, "eventChangeSelectItem") == 0)) {
        int idx = ArgInt(pArgs, numArgs, 0, -1);
        if (idx >= 0) {
            g_stageCursor = idx;
            char buf[256];
            if (idx < g_stageCount) {
                _snprintf(buf, sizeof(buf) - 1, T(STR_STAGE_ITEM_FMT),
                          GetStageFriendlyNameById(g_stageIds[idx]), idx + 1, g_stageCount);
                SpeechSpeakUtf8(buf, true);
                AudioDescOnStageSelectCursor(g_stageIds[idx]);
            } else {
                _snprintf(buf, sizeof(buf) - 1, T(STR_STAGE_NUM_FMT), idx + 1);
                SpeechSpeakUtf8(buf, true);
                AudioDescCancelStageSelect();
            }
        }
    } else if (strcmp(eventName, "eventStageSelectAccept") == 0 || strcmp(eventName, "eventAcceptStage") == 0) {
        AudioDescCancelStageSelect();
        int chosenIdx = ArgIsNum(pArgs, numArgs, 0) ? ArgInt(pArgs, numArgs, 0, -1) : -1;
        int chosenId = -1;
        if (chosenIdx >= 0 && chosenIdx < g_stageCount) {
            chosenId = g_stageIds[chosenIdx];
        } else if (g_stageCursor >= 0 && g_stageCursor < g_stageCount) {
            chosenId = g_stageIds[g_stageCursor];
        }
        char buf[192];
        if (chosenId >= 0) {
            _snprintf(buf, sizeof(buf) - 1, T(STR_STAGE_CONFIRMED_FMT), GetStageFriendlyNameById(chosenId));
        } else {
            _snprintf(buf, sizeof(buf) - 1, "%s", T(STR_STAGE_CONFIRMED));
        }
        buf[sizeof(buf) - 1] = '\0';
        SpeechSpeakUtf8(buf, true);
        g_stageCount = 0;
        g_stageCursor = -1;
    }
}

static void HandleContinue(const char* eventName, const GFxValue* pArgs, uint32_t numArgs) {
    if (strcmp(eventName, "eventStartContinueScene") == 0) {
        LogSetScene("continue");
        SpeechSpeakUtf8(T(STR_CONTINUE_Q), true);
    } else if (strcmp(eventName, "eventCursorPositionChanged") == 0) {
        int idx = ArgInt(pArgs, numArgs, 0, -1);
        if (idx >= 0 && idx < 4) {
            char key[32], txt[256];
            _snprintf(key, sizeof(key) - 1, "CONTINUE_SERVICE_%d", idx + 1);
            TranslateOrFallback(key, key, txt, sizeof(txt));
            SpeechSpeakUtf8(txt, true);
        }
    } else if (strcmp(eventName, "eventContinueDecide") == 0 || strcmp(eventName, "eventContinueServiceDecide") == 0) {
        SpeechSpeakUtf8(T(STR_CONFIRMED), true);
    } else if (strcmp(eventName, "eventStartGameOverScene") == 0) {
        LogSetScene("game_over");
        SpeakBattleBanner(T(STR_GAME_OVER), true);
    }
}

static void HandleUserWin(const char* eventName, const GFxValue* pArgs, uint32_t numArgs) {
    if (strcmp(eventName, "eventBattleResultSceneStart") == 0 ||
        strcmp(eventName, "eventStoryBattleResultSceneStart") == 0) {
        CombatRadarSetBattleActive(false);
        LogSetScene("battle_result");
        g_uwMenu.Clear();
        g_uwHasStats = false;
        g_uwWins[0] = g_uwWins[1] = 0;
        g_uwLosses[0] = g_uwLosses[1] = 0;
        g_uwRate[0] = g_uwRate[1] = 0;
        g_uwStreak[0] = g_uwStreak[1] = 0;
        g_winResultActive = true;
        g_winWinnerSpoken = false;
        g_winScoreSpoken  = false;
        g_winResultDetail[0] = '\0';
    } else if (strcmp(eventName, "eventBattleResultPutMessage") == 0 ||
               strcmp(eventName, "eventBattleResultPutStoryMessage") == 0) {
        for (uint32_t i = 0; i < numArgs; i++) {
            if (ArgIsStr(pArgs, numArgs, i)) {
                char text[768];
                ResolveAndFormat(ArgStr(pArgs, numArgs, i), text, sizeof(text));
                if (text[0]) { SpeechSpeakUtf8(text, false); return; }
            }
        }
    } else if (strcmp(eventName, "eventSetScoreByWinCount") == 0) {
        int pid = ArgInt(pArgs, numArgs, 0, 0);
        if (pid >= 0 && pid < 2) { g_uwWins[pid] = ArgInt(pArgs, numArgs, 1, 0); g_uwHasStats = true; }
    } else if (strcmp(eventName, "eventSetScoreByLoseCount") == 0) {
        int pid = ArgInt(pArgs, numArgs, 0, 0);
        if (pid >= 0 && pid < 2) { g_uwLosses[pid] = ArgInt(pArgs, numArgs, 1, 0); g_uwHasStats = true; }
    } else if (strcmp(eventName, "eventSetScoreByAverageRate") == 0) {
        int pid = ArgInt(pArgs, numArgs, 0, 0);
        if (pid >= 0 && pid < 2) { g_uwRate[pid] = ArgInt(pArgs, numArgs, 1, 0); g_uwHasStats = true; }
    } else if (strcmp(eventName, "eventSetScoreByBeatByCount") == 0) {
        int pid = ArgInt(pArgs, numArgs, 0, 0);
        if (pid >= 0 && pid < 2) { g_uwStreak[pid] = ArgInt(pArgs, numArgs, 1, 0); g_uwHasStats = true; }
    } else if (strcmp(eventName, "eventBattleResultAddVersusMenuItem") == 0) {
        if (g_uwMenu.open) g_uwMenu.Clear();
        char title[192] = {0};
        if (ArgIsStr(pArgs, numArgs, 0)) {
            KofResolveText(ArgStr(pArgs, numArgs, 0), title, sizeof(title));
        }
        if (title[0]) g_uwMenu.Add(title, "");
    } else if (strcmp(eventName, "eventBattleResultVersusMenuStart") == 0) {
        g_uwMenu.open = true;
        g_uwMenu.selected = 0;
        char prefix[256];
        if (g_uwHasStats) {
            _snprintf(prefix, sizeof(prefix) - 1, T(STR_RESULTS_P1_STATS_FMT),
                      g_uwWins[0], T(g_uwWins[0] == 1 ? STR_WIN_SG : STR_WIN_PL),
                      g_uwLosses[0], T(g_uwLosses[0] == 1 ? STR_LOSS_SG : STR_LOSS_PL));
        } else {
            _snprintf(prefix, sizeof(prefix) - 1, "%s", T(STR_RESULTS));
        }
        prefix[sizeof(prefix) - 1] = '\0';
        if (g_uwMenu.count > 0) g_uwMenu.SpeakSelected(prefix, true);
        else SpeechSpeakUtf8(prefix, true);
    } else if (strcmp(eventName, "eventMoveCursor") == 0) {
        int pid = ArgInt(pArgs, numArgs, 0, 0);
        int idx = ArgInt(pArgs, numArgs, 1, -1);
        if (idx >= 0 && idx < g_uwMenu.count) {
            g_uwMenu.selected = idx;
            g_uwMenu.SpeakSelected(pid == 1 ? T(STR_P2) : nullptr, true);
        }
    } else if (strcmp(eventName, "eventDecisionCurosr") == 0 || strcmp(eventName, "eventDecisionCursor") == 0) {
        int idx = ArgInt(pArgs, numArgs, 1, g_uwMenu.selected);
        char buf[256];
        if (idx >= 0 && idx < g_uwMenu.count && g_uwMenu.items[idx].title[0]) {
            _snprintf(buf, sizeof(buf) - 1, T(STR_CONFIRMED_FMT), g_uwMenu.items[idx].title);
        } else {
            _snprintf(buf, sizeof(buf) - 1, "%s", T(STR_CONFIRMED));
        }
        buf[sizeof(buf) - 1] = '\0';
        SpeechSpeakUtf8(buf, true);
    } else if (strcmp(eventName, "eventBattleResultPutTimeAttackScore") == 0) {
        // Verified in user_win.gfx: arg[0]=score(ms), arg[1]=isAnimation(bool), arg[2]=isNewRecord(bool)
        int ms = ArgInt(pArgs, numArgs, 0, 0);
        bool isNewRec = ArgBool(pArgs, numArgs, 2, false);
        char timeStr[64], msg[224];
        FormatTimeAttackMs(ms, timeStr, sizeof(timeStr));
        _snprintf(msg, sizeof(msg) - 1, T(STR_TIME_ATTACK_TIME_FMT), timeStr);
        msg[sizeof(msg) - 1] = '\0';
        if (isNewRec) {
            size_t len = strlen(msg);
            if (len + 4 < sizeof(msg)) {
                _snprintf(msg + len, sizeof(msg) - len - 1, " %s", T(STR_NEW_RECORD));
                msg[sizeof(msg) - 1] = '\0';
            }
        }
        strncpy(g_winResultDetail, msg, sizeof(g_winResultDetail) - 1);
        g_winResultDetail[sizeof(g_winResultDetail) - 1] = '\0';
        SpeechSpeakUtf8(msg, false);
    } else if (strcmp(eventName, "eventBattleResultPutSurvivalScore") == 0) {
        // Verified in user_win.gfx: arg[0]=score(wins), arg[1]=isAnimation(bool), arg[2]=isNewRecord(bool)
        int wins = ArgInt(pArgs, numArgs, 0, 0);
        bool isNewRec = ArgBool(pArgs, numArgs, 2, false);
        char msg[224];
        _snprintf(msg, sizeof(msg) - 1, T(STR_P7_SURV_WINS_FMT), wins);
        msg[sizeof(msg) - 1] = '\0';
        if (isNewRec) {
            size_t len = strlen(msg);
            if (len + 4 < sizeof(msg)) {
                _snprintf(msg + len, sizeof(msg) - len - 1, " %s", T(STR_NEW_RECORD));
                msg[sizeof(msg) - 1] = '\0';
            }
        }
        strncpy(g_winResultDetail, msg, sizeof(g_winResultDetail) - 1);
        g_winResultDetail[sizeof(g_winResultDetail) - 1] = '\0';
        SpeechSpeakUtf8(msg, false);
    } else if (strcmp(eventName, "eventBattleResultSceneExit") == 0) {
        g_uwMenu.Clear();
        g_winResultActive = false;
    }
}

static void SpeakGallerySoundValue(int row, int val, bool includeCategory) {
    char buf[320];
    buf[0] = '\0';
    if (row == 0) {
        if (val < 0) {
            _snprintf(buf, sizeof(buf) - 1, "%s", T(includeCategory ? STR_GAL_MUSIC_CAT_LOCKED : STR_GAL_LOCKED));
        } else {
            char key[32], title[192] = {0};
            if (val >= 1 && val <= 69) {
                _snprintf(key, sizeof(key) - 1, "BGM_TITLE_%02d", val - 1);
                key[sizeof(key) - 1] = '\0';
                TranslateOrFallback(key, "", title, sizeof(title));
            }
            if (includeCategory) {
                if (title[0]) _snprintf(buf, sizeof(buf) - 1, T(STR_GAL_MUSIC_CAT_TITLE_FMT), val, title);
                else          _snprintf(buf, sizeof(buf) - 1, T(STR_GAL_MUSIC_CAT_FMT), val);
            } else {
                if (title[0]) _snprintf(buf, sizeof(buf) - 1, T(STR_GAL_TRACK_TITLE_FMT), val, title);
                else          _snprintf(buf, sizeof(buf) - 1, T(STR_GAL_TRACK_FMT), val);
            }
        }
    } else if (row == 1) {
        // Verified from main.lua @655950 & gallery_menu.gfx @68305:
        // val == -1 displays "?" (locked); slots 1..38 follow Team + Unlockable + DLC + Boss order.
        static const int kGalleryVoiceCharIds[38] = {
            0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09,
            0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F, 0x10, 0x11, 0x12, 0x13,
            0x14, 0x15, 0x16, 0x17, 0x18,
            0x1B, // 26: Mai
            0x1C, // 27: King
            0x1D, // 28: Yuri
            0x20, // 29: K'
            0x21, // 30: Kula
            0x22, // 31: Maxima
            0x1F, // 32: Billy Kane
            0x25, // 33: Saiki (human / unlockable)
            0x1E, // 34: EX Iori (Iori Clásico)
            0x23, // 35: NESTS Kyo
            0x24, // 36: Mr. Karate
            0x19, // 37: Saiki (Boss)
            0x1A  // 38: Dark Ash
        };
        auto ParseHexByte = [](const char* s) -> int {
            if (!s || !s[0] || !s[1] || s[2] != '\0') return -1;
            auto h = [](char c) -> int {
                if (c >= '0' && c <= '9') return c - '0';
                if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
                if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
                return -1;
            };
            int hi = h(s[0]), lo = h(s[1]);
            return (hi >= 0 && lo >= 0) ? ((hi << 4) | lo) : -1;
        };

        char cname[160] = {0};
        if (val < 0) {
            _snprintf(cname, sizeof(cname) - 1, "%s", T(STR_GAL_LOCKED));
            cname[sizeof(cname) - 1] = '\0';
        } else if (g_galSoundCharCode[0] && (strcmp(g_galSoundCharCode, "@@") == 0 || strchr(g_galSoundCharCode, '?') != nullptr)) {
            char numPart[96];
            _snprintf(numPart, sizeof(numPart) - 1, T(STR_CHAR_NUM_FMT), val);
            numPart[sizeof(numPart) - 1] = '\0';
            _snprintf(cname, sizeof(cname) - 1, "%s%s", numPart, T(STR_LOCKED_SUFFIX));
            cname[sizeof(cname) - 1] = '\0';
        } else {
            int cid = ParseHexByte(g_galSoundCharCode);
            if (cid < 0 && val >= 1 && val <= 38) {
                cid = kGalleryVoiceCharIds[val - 1];
            }
            if (cid >= 0) ResolveCharacterName(cid, cname, sizeof(cname));
        }
        if (includeCategory) {
            if (cname[0]) _snprintf(buf, sizeof(buf) - 1, T(STR_GAL_VCHAR_CAT_NAME_FMT), cname);
            else          _snprintf(buf, sizeof(buf) - 1, T(STR_GAL_VCHAR_CAT_NUM_FMT), val);
        } else {
            if (cname[0]) _snprintf(buf, sizeof(buf) - 1, "%s", cname);
            else          _snprintf(buf, sizeof(buf) - 1, T(STR_CHAR_NUM_FMT), val);
        }
    } else if (row == 2) {
        if (val < 0) {
            _snprintf(buf, sizeof(buf) - 1, "%s", T(includeCategory ? STR_GAL_VOICE_CAT_LOCKED : STR_GAL_LOCKED));
        } else if (includeCategory) {
            _snprintf(buf, sizeof(buf) - 1, T(STR_GAL_VOICE_CAT_FMT), val);
        } else {
            _snprintf(buf, sizeof(buf) - 1, T(STR_GAL_VOICE_NUM_FMT), val);
        }
    } else if (row == 3) {
        if (val < 0) {
            _snprintf(buf, sizeof(buf) - 1, "%s", T(STR_GAL_LOCKED));
        } else if (includeCategory) {
            _snprintf(buf, sizeof(buf) - 1, T(STR_GAL_SYSV_CAT_FMT), val);
        } else {
            _snprintf(buf, sizeof(buf) - 1, T(STR_GAL_SYSV_NUM_FMT), val);
        }
    } else {
        _snprintf(buf, sizeof(buf) - 1, T(STR_GAL_SOUND_NUM_FMT), val);
    }
    buf[sizeof(buf) - 1] = '\0';
    if (buf[0]) SpeechSpeakUtf8(buf, true);
}

static void HandleGalleryMenu(const char* eventName, const GFxValue* pArgs, uint32_t numArgs) {
    if (strcmp(eventName, "eventSetBansanOpenRate") == 0) {
        g_galOpenRate = ArgInt(pArgs, numArgs, 0, -1);
    } else if (strcmp(eventName, "SetArtCount") == 0) {
        g_galArtCount = ArgInt(pArgs, numArgs, 0, 0);
    } else if (strcmp(eventName, "SetMovieCount") == 0) {
        g_galMovieCount = ArgInt(pArgs, numArgs, 0, 0);
    } else if (strcmp(eventName, "eventSetSoundBank") == 0) {
        const char* bank = ArgStr(pArgs, numArgs, 0);
        strncpy(g_galSoundBank, bank, sizeof(g_galSoundBank) - 1);
        g_galSoundBank[sizeof(g_galSoundBank) - 1] = '\0';
    } else if (strcmp(eventName, "eventOpenGalleryMenu") == 0) {
        LogSetScene("gallery");
        g_galOpen = true;
        g_galOpenTick = GetTickCount();
        g_galPage = 0;
        strncpy(g_galCurCat, "ART", sizeof(g_galCurCat) - 1);
        g_galCurIdx = 0;
        g_galSoundRow = 0;
        g_galSoundVal[0] = 1; g_galSoundVal[1] = 1; g_galSoundVal[2] = 1; g_galSoundVal[3] = 1;
        strncpy(g_galSoundCharCode, "00", sizeof(g_galSoundCharCode) - 1);
        g_galSoundCharCode[sizeof(g_galSoundCharCode) - 1] = '\0';
        g_galSoundRowTick = 0;
        char buf[192];
        if (g_galOpenRate >= 0) {
            _snprintf(buf, sizeof(buf) - 1, T(STR_GAL_OPEN_RATE_FMT), g_galOpenRate);
        } else {
            _snprintf(buf, sizeof(buf) - 1, "%s", T(STR_GAL_OPEN_FMT));
        }
        buf[sizeof(buf) - 1] = '\0';
        SpeechSpeakUtf8(buf, true);
    } else if (strcmp(eventName, "eventSetVisualItem") == 0) {
        const char* newCat = ArgStr(pArgs, numArgs, 2);
        int newIdx = ArgInt(pArgs, numArgs, 3, -1);
        if (newCat[0]) {
            strncpy(g_galCurCat, newCat, sizeof(g_galCurCat) - 1);
            g_galCurCat[sizeof(g_galCurCat) - 1] = '\0';
        }
        if (newIdx >= 0) g_galCurIdx = newIdx;
    } else if (strcmp(eventName, "eventVisualSetName") == 0) {
        const char* cat = ArgStr(pArgs, numArgs, 0);
        int unlockedIdx = ArgInt(pArgs, numArgs, 1, -1);
        if (cat[0]) {
            strncpy(g_galCurCat, cat, sizeof(g_galCurCat) - 1);
            g_galCurCat[sizeof(g_galCurCat) - 1] = '\0';
        }
        bool isMovie = (_stricmp(g_galCurCat, "MOVIE") == 0);
        const char* label = T(isMovie ? STR_GAL_MOVIE : STR_GAL_ART);
        int total = isMovie ? g_galMovieCount : g_galArtCount;
        int pos1 = (unlockedIdx >= 0 ? unlockedIdx : g_galCurIdx) + 1;

        char buf[320];
        if (unlockedIdx < 0) {
            if (total > 0) _snprintf(buf, sizeof(buf) - 1, T(STR_GAL_ITEM_LOCKED_OF_FMT), label, pos1, total);
            else           _snprintf(buf, sizeof(buf) - 1, T(STR_GAL_ITEM_LOCKED_FMT), label, pos1);
        } else {
            char key[48], name[192];
            _snprintf(key, sizeof(key) - 1, "%s_NAME_%d", isMovie ? "MOVIE" : "ART", unlockedIdx + 1);
            key[sizeof(key) - 1] = '\0';
            TranslateOrFallback(key, "", name, sizeof(name));
            if (name[0]) {
                if (total > 0) _snprintf(buf, sizeof(buf) - 1, T(STR_GAL_ITEM_NAME_OF_FMT), label, pos1, total, name);
                else           _snprintf(buf, sizeof(buf) - 1, T(STR_GAL_ITEM_NAME_FMT), label, pos1, name);
            } else {
                if (total > 0) _snprintf(buf, sizeof(buf) - 1, T(STR_GAL_ITEM_OF_FMT), label, pos1, total);
                else           _snprintf(buf, sizeof(buf) - 1, T(STR_GAL_ITEM_FMT), label, pos1);
            }
        }
        buf[sizeof(buf) - 1] = '\0';
        bool interrupt = (GetTickCount() - g_galOpenTick) > 250;
        SpeechSpeakUtf8(buf, interrupt);
    } else if (strcmp(eventName, "eventPageSelect") == 0) {
        int oldPage = (numArgs >= 2) ? ArgInt(pArgs, numArgs, 0, -1) : -1;
        int newPage = (numArgs >= 2) ? ArgInt(pArgs, numArgs, 1, 0)  : ArgInt(pArgs, numArgs, 0, 0);
        if (newPage < 0 || newPage > 2) newPage = 0;
        if (oldPage == newPage && g_galPage == newPage) return;
        g_galPage = newPage;
        static const StrId TAB_IDS[3] = { STR_GAL_TAB_0, STR_GAL_TAB_1, STR_GAL_TAB_2 };
        char buf[128];
        _snprintf(buf, sizeof(buf) - 1, T(STR_GAL_TAB_OF_FMT), T(TAB_IDS[newPage]), newPage + 1);
        buf[sizeof(buf) - 1] = '\0';
        SpeechSpeakUtf8(buf, true);
    } else if (strcmp(eventName, "eventSoundItemSelect") == 0) {
        int newRow = (numArgs >= 2) ? ArgInt(pArgs, numArgs, 1, 0) : ArgInt(pArgs, numArgs, 0, 0);
        if (newRow < 0 || newRow > 3) newRow = 0;
        g_galSoundRow = newRow;
        g_galSoundRowTick = GetTickCount();
        SpeakGallerySoundValue(newRow, g_galSoundVal[newRow], true);
    } else if (strcmp(eventName, "eventSoundItemForcusSet") == 0) {
        int newRow = ArgInt(pArgs, numArgs, 0, -1);
        if (newRow >= 0 && newRow <= 3) g_galSoundRow = newRow;
    } else if (strcmp(eventName, "eventSoundNoSelect") == 0) {
        int row = ArgInt(pArgs, numArgs, 0, -1);
        int val = ArgInt(pArgs, numArgs, 1, -2);
        if (row >= 0 && row <= 3 && val >= -1) {
            if (row == 1) {
                const char* code = ArgStr(pArgs, numArgs, 2);
                strncpy(g_galSoundCharCode, code ? code : "", sizeof(g_galSoundCharCode) - 1);
                g_galSoundCharCode[sizeof(g_galSoundCharCode) - 1] = '\0';
            }
            bool changed = (g_galSoundVal[row] != val);
            g_galSoundVal[row] = val;
            if (row == g_galSoundRow && changed && (GetTickCount() - g_galSoundRowTick) > 35) {
                SpeakGallerySoundValue(row, val, false);
            }
        }
    } else if (strcmp(eventName, "eventViewStart") == 0) {
        SpeechSpeakUtf8(T(STR_GAL_VIEWING_ART), true);
    } else if (strcmp(eventName, "eventViewEnd") == 0) {
        SpeechSpeakUtf8(T(STR_GAL_VIEW_CLOSED), true);
    }
}

static void HandleRanking(const char* eventName, const GFxValue* pArgs, uint32_t numArgs) {
    (void)pArgs;
    (void)numArgs;
    if (strcmp(eventName, "eventStartRankingScene") == 0) {
        LogSetScene("ranking");
        SpeechSpeakUtf8(T(STR_RANKING), true);
    } else if (strcmp(eventName, "eventApprarScoreRanking") == 0) {
        SpeechSpeakUtf8(T(STR_RANKING_SCORE), true);
    } else if (strcmp(eventName, "eventApprarTimeAttackRanking") == 0) {
        SpeechSpeakUtf8(T(STR_RANKING_TA), true);
    } else if (strcmp(eventName, "eventApprarBattleRanking") == 0) {
        SpeechSpeakUtf8(T(STR_RANKING_BATTLE), true);
    }
}

static bool HandleCommonAndBattleResults(const char* eventName, const GFxValue* pArgs, uint32_t numArgs) {
    if (strcmp(eventName, "eventUnqueEndingStart") == 0 || strcmp(eventName, "eventUniqueEndingStart") == 0) {
        LogSetScene("ending");
        char txt[384];
        TranslateOrFallback("THANK", T(STR_THANK_YOU_FB), txt, sizeof(txt));
        if (txt[0]) SpeechSpeakUtf8(txt, true);
        return true;
    }
    if (strcmp(eventName, "eventCongratulationsSceneStart") == 0) {
        LogSetScene("ending");
        SpeechSpeakUtf8(T(STR_CONGRATS_EXCL), true);
        return true;
    }
    if (strcmp(eventName, "eventBattleResultPutMessage") == 0 ||
        strcmp(eventName, "eventBattleResultPutStoryMessage") == 0 ||
        strcmp(eventName, "eventSetSelectMessage") == 0 ||
        strcmp(eventName, "eventSetSubTitle") == 0) {
        for (uint32_t i = 0; i < numArgs; i++) {
            if (ArgIsStr(pArgs, numArgs, i)) {
                char text[768];
                ResolveAndFormat(ArgStr(pArgs, numArgs, i), text, sizeof(text));
                if (text[0]) { SpeechSpeakUtf8(text, false); return true; }
            }
        }
        return true;
    }

    if (strcmp(eventName, "eventChangeMenuItemTitleText") == 0 ||
        strcmp(eventName, "eventChangeMenuItemSettingText") == 0 ||
        strcmp(eventName, "eventSetRoomName") == 0) {
        char combined[512];
        combined[0] = '\0';
        size_t pos = 0;
        for (uint32_t i = 0; i < numArgs; i++) {
            if (ArgIsStr(pArgs, numArgs, i)) {
                char part[256];
                KofResolveText(ArgStr(pArgs, numArgs, i), part, sizeof(part));
                if (part[0]) {
                    if (pos > 0 && pos + 3 < sizeof(combined)) pos += _snprintf(combined + pos, sizeof(combined) - pos, ": ");
                    pos += _snprintf(combined + pos, sizeof(combined) - pos, "%s", part);
                }
            }
        }
        if (combined[0]) SpeechSpeakUtf8(combined, true);
        return true;
    }

    if (strcmp(eventName, "BattleStart") == 0) {
        g_trnMenuHidden = false;
        g_tutorialDialogOpen = false;
        g_btnOptOpen = false;
        g_p1ComboActive = false;
        g_p1ComboHits = 0;
        g_p1ComboLastDmg = 0;
        LogSetScene("battle");
        CombatRadarSetBattleActive(true);
        CombatRadarOnNewRound();
        return true;
    }

    if (strcmp(eventName, "eventPlayerDataMenuOpen") == 0)   { LogSetScene("player_data"); SpeechSpeakUtf8(T(STR_MENU_PLAYER_DATA), true); return true; }
    if (strcmp(eventName, "eventReplayMenuOpen") == 0)       { LogSetScene("replay"); SpeechSpeakUtf8(T(STR_MENU_REPLAYS), true); return true; }
    if (strcmp(eventName, "eventCustomizeMenuOpen") == 0)    { LogSetScene("customize"); SpeechSpeakUtf8(T(STR_MENU_CUSTOMIZE), true); return true; }
    if (strcmp(eventName, "eventStorySceneStart") == 0)      { LogSetScene("story"); SpeechSpeakUtf8(T(STR_MENU_STORY), true); return true; }
    return false;
}

// Forward declaration for flushing pending story line before "Pulsa para continuar"
static void FlushPendingStoryLine(bool force);

// ============================================================================
// Main Dispatcher Entry Points & F6 Context Reader
// ============================================================================
static bool IsBenignAnimationEvent(const char* nodeName, const char* eventName) {
    return strcmp(eventName, "AddKeyOperationMessage") == 0 ||
           strcmp(eventName, "AppearKeyOparationMessage") == 0 ||
           strcmp(eventName, "DisappearKeyOparationMessage") == 0 ||
           strcmp(eventName, "eventSetStoreInfo") == 0 ||
           strcmp(eventName, "VisibleNowLoadingAnimation") == 0 ||
           strcmp(eventName, "ActiveNowLoadingAnimation") == 0 ||
           strcmp(eventName, "StartMatchingLineAnimation") == 0 ||
           strcmp(eventName, "ChangeBgPatern") == 0 ||
           strcmp(eventName, "AppearBgTitle") == 0 ||
           strcmp(eventName, "DisappearBgTitle") == 0 ||
           strcmp(eventName, "BlackOut") == 0 ||
           strcmp(eventName, "eventAtractiveNextScene") == 0 ||
           strcmp(eventName, "eventCoininsert") == 0 ||
           strcmp(eventName, "eventCreateSoundBank") == 0 ||
           strcmp(eventName, "eventComplateSoundBank") == 0 ||
           strcmp(eventName, "eventDisposeSoundBank") == 0 ||
           strcmp(eventName, "eventLeaveStoryCursorRender") == 0 ||
           strcmp(eventName, "eventEraseStoryCursor") == 0 ||
           strcmp(eventName, "eventBattleGaugeAppear") == 0 ||
           strcmp(eventName, "eventBattleGaugeErase") == 0 ||
           strcmp(eventName, "eventApeearBgmTitle") == 0 ||
           strcmp(eventName, "eventP1SpecialItemVisibleChange") == 0 ||
           strcmp(eventName, "eventP2SpecialItemVisibleChange") == 0 ||
           strcmp(eventName, "eventP1CCLidAnimationChange") == 0 ||
           strcmp(eventName, "eventP2CCLidAnimationChange") == 0 ||
           strcmp(eventName, "eventP1PowerLidAnimationChange") == 0 ||
           strcmp(eventName, "eventP2PowerLidAnimationChange") == 0 ||
           strcmp(eventName, "eventP1CCmodeAnimationChange") == 0 ||
           strcmp(eventName, "eventP2CCmodeAnimationChange") == 0 ||
           strcmp(eventName, "eventBattleResultLeave") == 0 ||
           strcmp(eventName, "eventBattleResultErase") == 0 ||
           strcmp(eventName, "eventEraseCompleteAnimation") == 0 ||
           strcmp(eventName, "eventFnishStart") == 0 ||
           strcmp(eventName, "eventFnishStop") == 0 ||
           strcmp(eventName, "Player2MessageAnimationStart") == 0 ||
           strcmp(eventName, "eventMessageErase") == 0 ||
           strcmp(eventName, "VisibleKeyHistory") == 0 ||
           strcmp(eventName, "ClearKeyHistory") == 0 ||
           strcmp(eventName, "eventSetLeftArrowAnimation") == 0 ||
           strcmp(eventName, "eventSetRightArrowAnimation") == 0 ||
           strcmp(eventName, "eventVisibleControllerSelectWindow") == 0 ||
           strcmp(eventName, "eventStartTimer") == 0 ||
           strcmp(eventName, "eventClearTimer") == 0 ||
           strcmp(eventName, "eventClearTitleText") == 0 ||
           strcmp(eventName, "eventEraseSceneForBorder") == 0 ||
           ContainsNoCase(nodeName, "time.lua");
}

bool UiReaderOnGfxEvent(const char* nodeName, const char* eventName,
                        const GFxValue* pArgs, uint32_t numArgs) {
    if (!nodeName || !eventName) return true;

    if (strcmp(eventName, "eventVisibleStoryCursor") == 0) {
        FlushPendingStoryLine(true);
        SpeechSpeakUtf8(T(STR_PRESS_CONTINUE), false);
        return true;
    }

    if (strcmp(eventName, "eventBattleGaugeAppear") == 0) {
        g_trnCloseTick   = 0;
        g_p1ComboActive  = false;
        g_p1ComboHits    = 0;
        g_p1ComboLastDmg = 0;
        CombatRadarSetBattleActive(true);
        return true;
    }
    if (strcmp(eventName, "eventBattleGaugeErase") == 0) {
        g_trnCloseTick   = 0;
        g_p1ComboActive  = false;
        g_p1ComboHits    = 0;
        g_p1ComboLastDmg = 0;
        CombatRadarSetBattleActive(false);
        return true;
    }

    if (strcmp(eventName, "eventTrainingScoreBoardSetTitle") == 0) {
        bool wasInPractice = g_inPracticeMode;
        g_inPracticeMode = true;
        LogSetScene("practice");
        if (numArgs >= 2 && ArgIsNum(pArgs, numArgs, 0)) {
            int idx = ArgInt(pArgs, numArgs, 0, -1);
            const char* titleKey = ArgStr(pArgs, numArgs, 1);
            if (idx >= 0 && idx < 6 && titleKey[0] && ContainsNoCase(titleKey, "TOTAL_DAMAGE")) {
                g_trnScoreSlotTotalDmg = idx;
            }
        } else {
            for (uint32_t i = 0; i < numArgs && i < 6; ++i) {
                const char* titleKey = ArgStr(pArgs, numArgs, i);
                if (titleKey[0] && ContainsNoCase(titleKey, "TOTAL_DAMAGE")) {
                    g_trnScoreSlotTotalDmg = (int)i;
                }
            }
        }
        if (!wasInPractice) {
            LogEvent("COMBO", "Practice mode active (TrainingScoreBoardSetTitle, totalDmgSlot=%d)", g_trnScoreSlotTotalDmg);
        }
        return true;
    }
    if (strcmp(eventName, "eventTrainingScoreBoardOpen") == 0) {
        g_inPracticeMode    = true;
        g_trnScoreBoardOpen = true;
        LogEvent("COMBO", "TrainingScoreBoard OPEN (totalDmgSlot=%d)", g_trnScoreSlotTotalDmg);
        return true;
    }
    if (strcmp(eventName, "eventTrainingScoreBoardClose") == 0) {
        if (g_trnScoreBoardOpen) {
            LogEvent("COMBO", "TrainingScoreBoard CLOSE");
        }
        g_trnScoreBoardOpen = false;
        g_p1ComboActive     = false;
        g_p1ComboHits       = 0;
        g_p1ComboLastDmg    = 0;
        return true;
    }

    if (strcmp(eventName, "eventBattleResultKO") == 0)       { CombatRadarSetBattleActive(false); SpeakBattleBanner(T(STR_EVT_KO), true); return true; }
    if (strcmp(eventName, "eventBattleResultDoubleKO") == 0) { CombatRadarSetBattleActive(false); SpeakBattleBanner(T(STR_EVT_DOUBLE_KO), true); return true; }
    if (strcmp(eventName, "eventBattleResultTimeUp") == 0)   { CombatRadarSetBattleActive(false); SpeakBattleBanner(T(STR_EVT_TIME_UP), true); return true; }
    if (strcmp(eventName, "eventBattleResultPerfect") == 0)  { SpeakBattleBanner(T(STR_EVT_PERFECT), false); return true; }
    if (strcmp(eventName, "eventBattleResultYouWin") == 0)   { CombatRadarSetBattleActive(false); SpeakBattleBanner(T(STR_EVT_VICTORY), true); return true; }
    if (strcmp(eventName, "eventBattleResultYouLose") == 0)  { CombatRadarSetBattleActive(false); SpeakBattleBanner(T(STR_EVT_DEFEAT), true); return true; }
    if (strcmp(eventName, "eventBattleResult1PWin") == 0)    { CombatRadarSetBattleActive(false); SpeakBattleBanner(T(STR_EVT_P1_WINS), true); return true; }
    if (strcmp(eventName, "eventBattleResult2PWin") == 0)    { CombatRadarSetBattleActive(false); SpeakBattleBanner(T(STR_EVT_P2_WINS), true); return true; }
    if (strcmp(eventName, "eventBattleResultDrawGame") == 0) { CombatRadarSetBattleActive(false); SpeakBattleBanner(T(STR_EVT_DRAW), true); return true; }
    if (strcmp(eventName, "eventStartCompleteAnimation") == 0) { SpeakBattleBanner(T(STR_COMPLETED_EXCL), true); return true; }
    if (strcmp(eventName, "eventBattleGaugeSetStageMessage") == 0) {
        for (uint32_t i = 0; i < numArgs; i++) {
            if (ArgIsStr(pArgs, numArgs, i)) {
                char stageTxt[160];
                KofResolveText(ArgStr(pArgs, numArgs, i), stageTxt, sizeof(stageTxt));
                if (stageTxt[0] && strcmp(stageTxt, g_lastStageBanner) != 0) {
                    strncpy(g_lastStageBanner, stageTxt, sizeof(g_lastStageBanner) - 1);
                    g_lastStageBanner[sizeof(g_lastStageBanner) - 1] = '\0';
                    SpeakBattleBanner(stageTxt, false, 2000);
                }
                break;
            }
        }
        return true;
    }

    if (strcmp(eventName, "AddKeyOperationMessage") == 0 ||
        strcmp(eventName, "AppearKeyOparationMessage") == 0) {
        // Verified in main.lua @406890: pressing Backspace (SELECT) in Practice Menu fires
        // eventTrainingMenuClose -> DisappearKeyOparationMessage ->
        // AddKeyOperationMessage(<BUTTON_SELECT_ICON>, "@KEY_RETURN") -> AppearKeyOparationMessage
        // while keeping the practice simulation frozen. Normal resume NEVER calls either!
        if (g_inPracticeMode && !g_trnOpen && !g_trnMenuHidden &&
            !g_cmdOpen && !g_btnOptOpen && !g_msgBoxOpen && !g_overlapMenu.open &&
            g_trnCloseTick != 0 && (GetTickCount() - g_trnCloseTick) < 1500) {
            bool trigger = (strcmp(eventName, "AppearKeyOparationMessage") == 0);
            if (!trigger) {
                for (uint32_t i = 0; i < numArgs; ++i) {
                    if (ArgIsStr(pArgs, numArgs, i) &&
                        ContainsNoCase(ArgStr(pArgs, numArgs, i), "KEY_RETURN")) {
                        trigger = true;
                        break;
                    }
                }
            }
            if (trigger) {
                g_trnCloseTick = 0;
                g_trnMenuHidden = true;
                CombatRadarSetPaused(true);
                LogSetScene("practice_menu");
                LogEvent("PRACTICE", "Menu hidden via Backspace (%s)", eventName);
                SpeechSpeakUtf8(T(STR_PRACTICE_MENU_HIDDEN), true);
            }
        }
        return true;
    }

    if (strcmp(eventName, "Player1MessageAnimationStart") == 0) {
        // Verified in battle_message.gfx & kofxiii.exe @0x48913D / 0x48DC64:
        //   1=Counter, 2=Guard Crush, 3=Super Cancel, 4=Drive Cancel,
        //   5=Hyper Drive Cancel, 6=Stun, 7=MAX Cancel
        // Spoken ONLY in Practice Mode and Trials (silent during real matches).
        if ((g_inPracticeMode || g_trialStepCount > 0) && !AnyCombatOverlayOpen()) {
            int msgId = ArgInt(pArgs, numArgs, 0, -1);
            StrId cancelId = STR_COUNT;
            if (msgId == 3)      cancelId = STR_CANCEL_SUPER;
            else if (msgId == 4) cancelId = STR_CANCEL_DRIVE;
            else if (msgId == 5) cancelId = STR_CANCEL_HD;
            else if (msgId == 7) cancelId = STR_CANCEL_MAX;
            if (cancelId != STR_COUNT) {
                static DWORD s_lastCancelTick = 0;
                static int   s_lastCancelId   = -1;
                DWORD now = GetTickCount();
                if (msgId != s_lastCancelId || (now - s_lastCancelTick) >= 250) {
                    s_lastCancelId   = msgId;
                    s_lastCancelTick = now;
                    LogEvent("CANCEL", "Practice/Trial cancel id=%d => %s", msgId, T(cancelId));
                    SpeechSpeakUtf8(T(cancelId), false);
                }
            }
        }
        return true;
    }

    if (IsBenignAnimationEvent(nodeName, eventName)) {
        return true;
    }

    if (ContainsNoCase(nodeName, "bg_base")) {
        if (strcmp(eventName, "StoryViewFadeIn") == 0) {
            CombatRadarSetBattleActive(false);
            LogSetScene("story_cutscene");
            g_storyCutsceneActive = true;
            ResetStoryCutsceneState();
        } else if (strcmp(eventName, "StoryViewFadeOut") == 0) {
            g_storyCutsceneActive = false;
            ResetStoryCutsceneState();
            SpeechSilence();
        }
        return true;
    }

    if (ContainsNoCase(nodeName, "main_menu")) {
        if (strcmp(eventName, "eventOpenMainMenu") == 0) {
            CombatRadarSetBattleActive(false);
            LogSetScene("main_menu");
            g_storyCutsceneActive = false;
            g_galOpen = false;
            g_winResultActive = false;
            g_inPracticeMode = false;
            g_trnOpen = false;
            g_trnMenuHidden = false;
            g_trnCloseTick = 0;
            g_trnScoreBoardOpen = false;
            g_btnOptOpen = false;
            g_tutorialDialogOpen = false;
            g_trialMenuOpen = false;
            g_lastStageBanner[0] = '\0';
            g_p1ComboActive = false;
            g_p1ComboHits = 0;
            g_p1ComboLastDmg = 0;
            g_trialStepCount = 0;
            ResetStoryCutsceneState();
            Phase7ClearContext();
        }
        HandleMainMenu(eventName, pArgs, numArgs);
        return true;
    } else if (ContainsNoCase(nodeName, "overlap_contents")) {
        if (strcmp(eventName, "VisiblePressStartAnimation") == 0 && ArgBool(pArgs, numArgs, 0, false)) {
            LogSetScene("title");
        } else if (strcmp(eventName, "OpenCustomMenuWindow") == 0) {
            LogSetScene("pause_menu");
        }
        HandleOverlapContents(eventName, pArgs, numArgs);
        return true;
    } else if (ContainsNoCase(nodeName, "custom_menu")) {
        if (strcmp(eventName, "eventCustomMenuOpen") == 0) {
            CombatRadarSetPaused(true);
            LogSetScene("custom_menu");
        } else if (strcmp(eventName, "eventCustomMenuClose") == 0) {
            CombatRadarOnNewRound();
        }
        HandleCustomMenu(eventName, pArgs, numArgs);
        return true;
    } else if (ContainsNoCase(nodeName, "option_")) {
        g_mainMenuOpen = false; g_mainMenuPendingReannounce = false;
        if (ContainsNoCase(nodeName, "option_buttonoption")) LogSetScene("button_config");
        else LogSetScene("options");
        HandleOptionScreens(nodeName, eventName, pArgs, numArgs);
        return true;
    } else if (ContainsNoCase(nodeName, "command_list")) {
        HandleCommandList(eventName, pArgs, numArgs);
        return true;
    } else if (ContainsNoCase(nodeName, "practice_menu")) {
        HandlePracticeMenu(eventName, pArgs, numArgs);
        return true;
    } else if (ContainsNoCase(nodeName, "tutorial") || ContainsNoCase(nodeName, "battle_mission") || ContainsNoCase(nodeName, "trial_")) {
        g_mainMenuOpen = false; g_mainMenuPendingReannounce = false;
        HandleTutorialMissionAndTrials(nodeName, eventName, pArgs, numArgs);
        return true;
    } else if (ContainsNoCase(nodeName, "dialogue") || ContainsNoCase(nodeName, "story_")) {
        g_mainMenuOpen = false; g_mainMenuPendingReannounce = false;
        HandleStoryAndDialogue(nodeName, eventName, pArgs, numArgs);
        return true;
    } else if (ContainsNoCase(nodeName, "controller_select")) {
        g_mainMenuOpen = false; g_mainMenuPendingReannounce = false;
        HandleControllerSelect(eventName, pArgs, numArgs);
        return true;
    } else if (Phase7OnGfxEvent(nodeName, eventName, pArgs, numArgs)) {
        g_mainMenuOpen = false; g_mainMenuPendingReannounce = false;
        CombatRadarSetBattleActive(false);
        return true;
    } else if (ContainsNoCase(nodeName, "character_select")) {
        g_mainMenuOpen = false; g_mainMenuPendingReannounce = false;
        CombatRadarSetBattleActive(false);
        g_lastStageBanner[0] = '\0';
        HandleCharacterSelect(eventName, pArgs, numArgs);
        return true;
    } else if (ContainsNoCase(nodeName, "order_select") || ContainsNoCase(nodeName, "stage_select")) {
        g_mainMenuOpen = false; g_mainMenuPendingReannounce = false;
        CombatRadarSetBattleActive(false);
        HandleOrderAndStageSelect(nodeName, eventName, pArgs, numArgs);
        return true;
    } else if (ContainsNoCase(nodeName, "user_win") || ContainsNoCase(nodeName, "user_lose")) {
        HandleUserWin(eventName, pArgs, numArgs);
        return true;
    } else if (ContainsNoCase(nodeName, "gallery_menu")) {
        g_mainMenuOpen = false; g_mainMenuPendingReannounce = false;
        CombatRadarSetBattleActive(false);
        HandleGalleryMenu(eventName, pArgs, numArgs);
        return true;
    } else if (ContainsNoCase(nodeName, "ranking")) {
        g_mainMenuOpen = false; g_mainMenuPendingReannounce = false;
        CombatRadarSetBattleActive(false);
        HandleRanking(eventName, pArgs, numArgs);
        return true;
    } else if (ContainsNoCase(nodeName, "intrusion")) {
        AnnounceNewChallenger();
        return true;
    } else if (ContainsNoCase(nodeName, "continue") || ContainsNoCase(nodeName, "gameover")) {
        CombatRadarSetBattleActive(false);
        HandleContinue(eventName, pArgs, numArgs);
        return true;
    } else {
        return HandleCommonAndBattleResults(eventName, pArgs, numArgs);
    }
}

void UiReaderOnExternalInterface(const char* methodName,
                                 const GFxValue* pArgs, uint32_t argCount) {
    if (!methodName) return;

    if (strcmp(methodName, "kofxSoundPostEvent") == 0 && argCount >= 1) {
        const char* snd = ArgStr(pArgs, argCount, 0);
        if (snd && snd[0]) {
            if (strcmp(snd, "battle_pause_off") == 0) {
                g_trnMenuHidden = false;
                g_btnOptOpen = false;
                if (!AnyCombatOverlayOpen()) {
                    CombatRadarSetPaused(false);
                }
                return;
            }
            if (strncmp(snd, "announce_round_", 15) == 0 && snd[15] >= '1' && snd[15] <= '9') {
                int rnum = snd[15] - '0';
                char buf[64];
                _snprintf(buf, sizeof(buf) - 1, T(STR_ROUND_NUM_FMT), rnum);
                buf[sizeof(buf) - 1] = '\0';
                SpeakBattleBanner(buf, true, 1500);
                return;
            }
            if (strcmp(snd, "announce_final_round") == 0) {
                SpeakBattleBanner(T(STR_ROUND_FINAL), true, 1500);
                return;
            }
            if (strcmp(snd, "announce_extra_round") == 0) {
                SpeakBattleBanner(T(STR_ROUND_EXTRA), true, 1500);
                return;
            }
            if (strcmp(snd, "announce_select_order") == 0) {
                FlushOrderSelectPrompt();
                return;
            }
            if (strcmp(snd, "announce_hcnc") == 0 || strcmp(snd, "se_online_challenger") == 0) {
                AnnounceNewChallenger();
                return;
            }
        }
        return;
    }

    if (strcmp(methodName, "kofxPlayBGM") == 0 && argCount >= 1) {
        const char* bgm = ArgStr(pArgs, argCount, 0);
        if (bgm && strcmp(bgm, "new_challenger") == 0) {
            AnnounceNewChallenger();
        }
        return;
    }

    if (strcmp(methodName, "exGetBattleWinnerPlayerId") == 0) {
        if (g_winResultActive && !g_winWinnerSpoken) {
            g_winWinnerSpoken = true;
            KofBattleResultData res;
            if (KofReadBattleResult(&res)) {
                char buf[96];
                _snprintf(buf, sizeof(buf) - 1, T(STR_WINNER_PLAYER_FMT), res.winnerPlayerId + 1);
                buf[sizeof(buf) - 1] = '\0';
                SpeechSpeakUtf8(buf, true);
            }
        }
        return;
    }

    if (strcmp(methodName, "exGetBattleScoreTotalPoint") == 0) {
        if (g_winResultActive && !g_winScoreSpoken) {
            g_winScoreSpoken = true;
            KofBattleResultData res;
            if (KofReadBattleResult(&res)) {
                LogEvent("RESULT", "Winner=P%d Rank=%s Total=%d (Life=%d Time=%d Perf=%d Streak=%d Combo=%d)",
                         res.winnerPlayerId + 1, res.rank, res.totalScore,
                         res.lifeBonus, res.timeBonus, res.perfectBonus, res.successiveBonus, res.maxComboBonus);

                _snprintf(g_winResultDetail, sizeof(g_winResultDetail) - 1, T(STR_SCORE_DETAIL_FMT),
                          res.winnerPlayerId + 1, res.rank, res.totalScore,
                          res.lifeBonus, res.timeBonus, res.perfectBonus, res.successiveBonus, res.maxComboBonus);
                g_winResultDetail[sizeof(g_winResultDetail) - 1] = '\0';

                char msg[448];
                size_t pos = 0;
                msg[0] = '\0';
                pos += _snprintf(msg + pos, sizeof(msg) - pos, T(STR_SCORE_RANK_TOTAL_FMT),
                                 res.rank, res.totalScore);
                if (res.lifeBonus > 0)       pos += _snprintf(msg + pos, sizeof(msg) - pos, T(STR_SCORE_LIFE_FMT), res.lifeBonus);
                if (res.timeBonus > 0)       pos += _snprintf(msg + pos, sizeof(msg) - pos, T(STR_SCORE_TIME_FMT), res.timeBonus);
                if (res.perfectBonus > 0)    pos += _snprintf(msg + pos, sizeof(msg) - pos, T(STR_SCORE_PERFECT_FMT), res.perfectBonus);
                if (res.successiveBonus > 0) pos += _snprintf(msg + pos, sizeof(msg) - pos, T(STR_SCORE_STREAK_FMT), res.successiveBonus);
                if (res.maxComboBonus > 0)   pos += _snprintf(msg + pos, sizeof(msg) - pos, T(STR_SCORE_MAXCOMBO_FMT), res.maxComboBonus);
                msg[sizeof(msg) - 1] = '\0';
                SpeechSpeakUtf8(msg, false);
            }
        }
        return;
    }

    if (strcmp(methodName, "exSetUICurrentAvatar") == 0 && argCount >= 2) {
        int pid = ArgInt(pArgs, argCount, 0, 0);
        if (pid < 0 || pid > 1) pid = 0;
        int avatarId = ArgInt(pArgs, argCount, 1, -1);
        // Online: ignore remote player's random-edit roulette & cursor updates completely
        int onlineLocalPid = CombatRadarGetOnlineLocalPid();
        if (onlineLocalPid >= 0 && pid != onlineLocalPid) return;
        if (g_charaInColorSelect[pid]) return;
        char name[128];
        ResolveCharacterName(avatarId, name, sizeof(name));
        if (name[0]) {
            char* prev = (pid == 1) ? g_lastCharaNameP2 : g_lastCharaNameP1;
            if (strcmp(prev, name) != 0 && avatarId != g_charaLastSpokenId[pid]) {
                strncpy(prev, name, 95);
                prev[95] = '\0';
                if (g_charaInputReady[pid]) {
                    g_charaLastSpokenId[pid] = avatarId;
                    char buf[160];
                    if (pid == 1 && onlineLocalPid < 0) _snprintf(buf, sizeof(buf) - 1, T(STR_P2_COLON_FMT), name);
                    else                                _snprintf(buf, sizeof(buf) - 1, "%s", name);
                    buf[sizeof(buf) - 1] = '\0';
                    SpeechSpeakUtf8(buf, true);
                }
            }
        }
    }
}

static bool IsStorySpeakerKey(const char* k) {
    return strncmp(k, "STORY_NAME_", 11) == 0;
}

static bool IsStoryDialogueKey(const char* k) {
    size_t len = strlen(k);
    if (len < 6 || len > 48) return false;
    char last = k[len - 1];
    if (last < '0' || last > '9') return false;

    if (k[0] == 'p' && k[1] == '0' && k[2] == '0' && k[3] >= '1' && k[3] <= '9' && k[4] == '_') return true;
    if (k[0] == 'c' && k[1] == '0' && k[2] >= '0' && k[2] <= '9' && k[3] >= '0' && k[3] <= '9' && k[4] == '_') return true;
    if (strncmp(k, "ed_bad_", 7) == 0) return true;
    if (strncmp(k, "story_ed_", 9) == 0) return true;
    return false;
}

static bool StoryKeySeenRecentlyLocked(const char* k) {
    for (int i = 0; i < g_storyRecentCount; i++) {
        if (strcmp(g_storyRecentKeys[i], k) == 0) return true;
    }
    return false;
}

static void RecordStoryKeyLocked(const char* k) {
    strncpy(g_storyRecentKeys[g_storyRecentWrite], k, sizeof(g_storyRecentKeys[0]) - 1);
    g_storyRecentKeys[g_storyRecentWrite][sizeof(g_storyRecentKeys[0]) - 1] = '\0';
    g_storyRecentWrite = (g_storyRecentWrite + 1) % MAX_STORY_RECENT;
    if (g_storyRecentCount < MAX_STORY_RECENT) g_storyRecentCount++;
}

// Flushes a pending narration line if no STORY_NAME_XX arrived within 40ms (or when forced)
static void FlushPendingStoryLine(bool force) {
    EnsureStoryCs();
    char toSpeak[768] = {0};

    EnterCriticalSection(&g_storyCs);
    if (g_storyPendingLine[0]) {
        DWORD elapsed = GetTickCount() - g_storyPendingTick;
        if (force || elapsed >= 40) {
            strncpy(toSpeak, g_storyPendingLine, sizeof(toSpeak) - 1);
            toSpeak[sizeof(toSpeak) - 1] = '\0';
            g_storyPendingLine[0] = '\0';
            g_storyPendingTick = 0;
            // Narration has no speaker, so clear lastSpeaker so the next character is announced
            g_storyLastSpeaker[0] = '\0';
        }
    }
    LeaveCriticalSection(&g_storyCs);

    if (toSpeak[0]) {
        SpeechSpeakUtf8(toSpeak, false);
    }
}

static void FlushPendingPracticePage() {
    EnsureStoryCs();
    char prefix[64] = {0};
    int cur = -1;
    EnterCriticalSection(&g_storyCs);
    if (g_trnPendingPagePrefix[0] && (GetTickCount() - g_trnPendingPageTick) >= 75) {
        strncpy(prefix, g_trnPendingPagePrefix, sizeof(prefix) - 1);
        prefix[sizeof(prefix) - 1] = '\0';
        g_trnPendingPagePrefix[0] = '\0';
        g_trnPendingPageTick = 0;
        cur = g_trnCursor;
    }
    LeaveCriticalSection(&g_storyCs);

    if (prefix[0]) {
        if (g_trnOpen && cur >= 0 && cur <= 13) {
            SpeakPracticeRow(cur, prefix);
        } else {
            SpeechSpeakUtf8(prefix, true);
        }
    }
}

void UiReaderTick() {
    FlushPendingStoryLine(false);
    FlushPendingPracticePage();

    // Safety fallback for Order Select prompt if announce_select_order didn't fire
    if (g_orderPromptPending && (GetTickCount() - g_orderStartTick) >= 1500) {
        FlushOrderSelectPrompt();
    }

    // Announce newly loaded Trial combo once all eventAddTrialEvent steps settle (90ms)
    if (g_trialPendingSpeak && g_trialStepCount > 0 && (GetTickCount() - g_trialPendingTick) >= 90) {
        g_trialPendingSpeak = false;
        g_trialNeedSpeakOnAdd = false;
        char hdr[96];
        _snprintf(hdr, sizeof(hdr) - 1, T(STR_TRIAL_LEVEL_FMT), g_trialLevel > 0 ? g_trialLevel : 1);
        hdr[sizeof(hdr) - 1] = '\0';
        SpeakTrialCombo(hdr, true);
    }

    // Re-announce Main Menu once all unlock/reward popups have been dismissed
    if (g_mainMenuPendingReannounce && (GetTickCount() - g_mainMenuReannounceTick) >= 180) {
        g_mainMenuPendingReannounce = false;
        if (g_mainMenuOpen && !g_msgBoxOpen && !g_overlapMenu.open) {
            SpeakMainMenuItem(g_mainMenuIdx, true);
        }
    }

    // Deferred Practice Menu Backspace-hide detector:
    // If Practice Menu closed >= 400ms ago and KOF XIII's native SceneAdvanceLock (0x7F498C)
    // is STILL locked (1), the user hid the menu with Backspace (SELECT).
    if (g_trnCloseTick != 0 && (GetTickCount() - g_trnCloseTick) >= 400) {
        g_trnCloseTick = 0;
        if (g_inPracticeMode && !g_trnOpen && !g_trnMenuHidden &&
            !g_cmdOpen && !g_btnOptOpen && !g_msgBoxOpen && !g_overlapMenu.open &&
            CombatRadarIsSceneAdvanceLocked()) {
            g_trnMenuHidden = true;
            CombatRadarSetPaused(true);
            LogSetScene("practice_menu");
            LogEvent("PRACTICE", "Menu hidden via Backspace (SceneAdvanceLock=1 @+400ms)");
            SpeechSpeakUtf8(T(STR_PRACTICE_MENU_HIDDEN), true);
        }
    }

    Phase7Tick();
}

void UiReaderOnHighFreqGfxEvent(const char* eventName,
                                const GFxValue* pArgs, uint32_t numArgs) {
    if (!eventName) return;

    if (strcmp(eventName, "eventTrainingScoreBoardSetScore") == 0) {
        int idx = ArgInt(pArgs, numArgs, 0, -1);
        int val = ArgInt(pArgs, numArgs, 1, 0);
        if (idx >= 0 && idx < 6) {
            g_trnScoreVals[idx] = val;
            if (idx == g_trnScoreSlotTotalDmg && val > 0) {
                g_p1ComboLastDmg = val;
            }
        }
        return;
    }

    if (strcmp(eventName, "ChangePlayer1ComboAnimation") == 0) {
        // Verified @0x489E63-0x489EA6 in kofxiii.exe:
        //   arg[0] = style string ("combo" or "CCcombo")
        //   arg[1] = combo hit count (number)
        int count = (numArgs >= 2 && ArgIsNum(pArgs, numArgs, 1))
                        ? ArgInt(pArgs, numArgs, 1, 0)
                        : ArgInt(pArgs, numArgs, 0, 0);
        if (count >= 2) {
            g_p1ComboHits   = count;
            g_p1ComboActive = true;
            if (g_trnScoreSlotTotalDmg >= 0 && g_trnScoreSlotTotalDmg < 6 &&
                g_trnScoreVals[g_trnScoreSlotTotalDmg] > 0) {
                g_p1ComboLastDmg = g_trnScoreVals[g_trnScoreSlotTotalDmg];
            }
        }
        return;
    }

    if (strcmp(eventName, "Player1ComboFinish") == 0) {
        if (!g_p1ComboActive || g_p1ComboHits < 2) {
            g_p1ComboActive  = false;
            g_p1ComboHits    = 0;
            g_p1ComboLastDmg = 0;
            return;
        }

        int hits = g_p1ComboHits;
        int dmg  = (g_trnScoreSlotTotalDmg >= 0 && g_trnScoreSlotTotalDmg < 6)
                       ? g_trnScoreVals[g_trnScoreSlotTotalDmg]
                       : 0;
        if (dmg <= 0) dmg = g_p1ComboLastDmg;

        g_p1ComboActive  = false;
        g_p1ComboHits    = 0;
        g_p1ComboLastDmg = 0;

        // Suppress if a menu/overlay is open (e.g., reset triggered by opening Practice/Pause menu)
        if (g_trnOpen || g_cmdOpen || g_overlapMenu.open || g_trialMenuOpen) {
            return;
        }

        DWORD now = GetTickCount();
        if (g_lastComboSpeakTick != 0 && (now - g_lastComboSpeakTick) < 180) {
            return;
        }

        // Strict fidelity to the original game's visible HUD:
        //   - Practice Mode with Attack Data panel ON (DISPLAY != OFF): hits + total combo damage
        //   - Practice Mode with Attack Data panel OFF (default): hits only (combo counter is still on screen)
        //   - Trial Mode (no numeric damage HUD on screen): hits only, non-interrupting
        //   - Normal matches: silent (do not clutter live combat)
        if (g_trnScoreBoardOpen) {
            g_lastComboSpeakTick = now;
            char buf[128];
            if (dmg > 0) {
                _snprintf(buf, sizeof(buf) - 1, T(STR_COMBO_HITS_DMG_FMT), hits, dmg);
                LogEvent("COMBO", "Practice: %d hits, %d damage", hits, dmg);
            } else {
                _snprintf(buf, sizeof(buf) - 1, T(STR_COMBO_HITS_FMT), hits);
                LogEvent("COMBO", "Practice: %d hits", hits);
            }
            buf[sizeof(buf) - 1] = '\0';
            SpeechSpeakUtf8(buf, true);
        } else if (g_inPracticeMode) {
            g_lastComboSpeakTick = now;
            char buf[96];
            _snprintf(buf, sizeof(buf) - 1, T(STR_COMBO_HITS_FMT), hits);
            buf[sizeof(buf) - 1] = '\0';
            LogEvent("COMBO", "Practice (Attack Data OFF): %d hits", hits);
            SpeechSpeakUtf8(buf, true);
        } else if (g_trialStepCount > 0) {
            g_lastComboSpeakTick = now;
            char buf[96];
            _snprintf(buf, sizeof(buf) - 1, T(STR_COMBO_HITS_FMT), hits);
            buf[sizeof(buf) - 1] = '\0';
            LogEvent("COMBO", "Trial: %d hits", hits);
            SpeechSpeakUtf8(buf, false);
        }
        return;
    }
}

void UiReaderOnExternalInterfaceResult(const char* methodName,
                                       const GFxValue* pArgs, uint32_t argCount,
                                       const GFxValue* pRetVal, const char* retStrUtf8) {
    if (methodName && strcmp(methodName, "exGetPlayerSelectCharacter") == 0 && argCount >= 2 && pRetVal) {
        int pid  = ArgInt(pArgs, argCount, 0, -1);
        int slot = ArgInt(pArgs, argCount, 1, -1);
        uint32_t rt = pRetVal->type & 0x1F;
        if ((pid == 0 || pid == 1) && slot >= 0 && slot < 3 && rt == 3) {
            int cid = (int)(pRetVal->nValue >= 0 ? (pRetVal->nValue + 0.5) : (pRetVal->nValue - 0.5));
            if (cid >= 0 && cid <= 0x25) {
                char cname[128];
                ResolveCharacterName(cid, cname, sizeof(cname));
                if (cname[0]) {
                    char* dst = (pid == 1) ? g_p2TeamNames[slot] : g_p1TeamNames[slot];
                    strncpy(dst, cname, sizeof(g_p1TeamNames[0]) - 1);
                    dst[sizeof(g_p1TeamNames[0]) - 1] = '\0';
                }
            }
        }
    }
    Phase7OnExternalInterfaceResult(methodName, pArgs, argCount, pRetVal, retStrUtf8);
}

void UiReaderResetMovieCaptions() {
    EnsureStoryCs();
    EnterCriticalSection(&g_storyCs);
    g_movieSeenCount = 0;
    g_movieLastText[0] = '\0';
    g_movieLastTick = 0;
    LeaveCriticalSection(&g_storyCs);
}

void UiReaderOnMovieCaption(const char* fullPath, const char* captionUtf8) {
    if (!fullPath || !fullPath[0] || !captionUtf8 || !captionUtf8[0]) return;

    char clean[512];
    KofCleanText(captionUtf8, clean, sizeof(clean));
    if (!clean[0]) return;

    EnsureStoryCs();
    bool shouldSpeak = false;
    bool movieActive = AudioDescIsMovieActive();
    DWORD now = GetTickCount();
    EnterCriticalSection(&g_storyCs);

    // Search seen table for this exact caption key (handles simultaneous tracks in story_03)
    int foundIdx = -1;
    for (int i = 0; i < g_movieSeenCount; ++i) {
        if (strcmp(g_movieSeen[i].path, fullPath) == 0) {
            foundIdx = i;
            break;
        }
    }

    if (foundIdx >= 0) {
        // While a movie is open, each unique MES_XX path plays only once (table resets on MovieOpen/Close).
        // If movie tracking is inactive (fallback), allow re-speak after >2.5s gap.
        if (!movieActive && (now - g_movieSeen[foundIdx].lastSeenTick) > 2500) {
            shouldSpeak = true;
        }
        g_movieSeen[foundIdx].lastSeenTick = now;
    } else {
        int slot = g_movieSeenCount;
        if (slot >= kMaxSeenMovieCaptions) {
            // Evict oldest entry
            slot = 0;
            DWORD oldest = g_movieSeen[0].lastSeenTick;
            for (int i = 1; i < kMaxSeenMovieCaptions; ++i) {
                if (g_movieSeen[i].lastSeenTick < oldest) {
                    oldest = g_movieSeen[i].lastSeenTick;
                    slot = i;
                }
            }
        } else {
            g_movieSeenCount++;
        }
        strncpy(g_movieSeen[slot].path, fullPath, sizeof(g_movieSeen[slot].path) - 1);
        g_movieSeen[slot].path[sizeof(g_movieSeen[slot].path) - 1] = '\0';
        g_movieSeen[slot].lastSeenTick = now;
        shouldSpeak = true;
    }
    if (shouldSpeak) {
        strncpy(g_movieLastText, clean, sizeof(g_movieLastText) - 1);
        g_movieLastText[sizeof(g_movieLastText) - 1] = '\0';
        g_movieLastTick = now;
    }
    LeaveCriticalSection(&g_storyCs);

    if (shouldSpeak) {
        LogSetScene("movie");
        // Trim common "Translator.trans_table.MOVIE.Contents." prefix for concise logs
        const char* shortPath = strstr(fullPath, "Contents.");
        shortPath = shortPath ? (shortPath + 9) : fullPath;
        LogEvent("MOVIE", "%s => \"%s\"", shortPath, clean);
        SpeechSpeakUtf8(clean, !AudioDescShouldQueueSubtitles());
    }
}

void UiReaderOnBattleMissionText(const char* formattedMissionUtf8) {
    if (!formattedMissionUtf8 || !formattedMissionUtf8[0]) return;

    char cleaned[512], fmt[512];
    KofCleanText(formattedMissionUtf8, cleaned, sizeof(cleaned));
    FormatCommandTokens(cleaned, fmt, sizeof(fmt), g_config.numpadNotation);
    if (!fmt[0]) return;

    DWORD now = GetTickCount();
    if (strcmp(g_lastBattleMissionFmt, fmt) == 0 && (now - g_lastBattleMissionTick) < 4000) {
        return;
    }
    strncpy(g_lastBattleMissionFmt, fmt, sizeof(g_lastBattleMissionFmt) - 1);
    g_lastBattleMissionFmt[sizeof(g_lastBattleMissionFmt) - 1] = '\0';
    g_lastBattleMissionTick = now;

    strncpy(g_activeMissionRaw, cleaned, sizeof(g_activeMissionRaw) - 1);
    g_activeMissionRaw[sizeof(g_activeMissionRaw) - 1] = '\0';
    g_missionActive = true;

    LogEvent("MISSION", "active => \"%s\"", fmt);
    SpeechSpeakUtf8(fmt, false);
}

void UiReaderOnTranslation(const char* key, const char* translatedUtf8) {
    if (!key || !key[0] || !translatedUtf8 || !translatedUtf8[0]) return;
    const char* k = (key[0] == '@') ? (key + 1) : key;
    if (!k[0]) return;

    // Note: MISSION_02..10 templates are preloaded at round start with raw %d placeholders.
    // Real formatted active missions are captured cleanly by UiReaderOnBattleMissionText (0x00051B00).

    if (IsStorySpeakerKey(k)) {
        char speaker[128];
        KofCleanText(translatedUtf8, speaker, sizeof(speaker));
        if (!speaker[0]) return;
        LogEvent("STORY", "speaker %s => \"%s\"", k, speaker);

        EnsureStoryCs();
        char combined[920] = {0};
        EnterCriticalSection(&g_storyCs);
        bool speakerChanged = (strcmp(speaker, g_storyLastSpeaker) != 0);
        if (speakerChanged) {
            strncpy(g_storyLastSpeaker, speaker, sizeof(g_storyLastSpeaker) - 1);
            g_storyLastSpeaker[sizeof(g_storyLastSpeaker) - 1] = '\0';
        }
        if (g_storyPendingLine[0]) {
            // Pair speaker BEFORE pending line: "Adelheid: Rose, aquí estás."
            if (speakerChanged) {
                _snprintf(combined, sizeof(combined) - 1, "%s %s", speaker, g_storyPendingLine);
            } else {
                strncpy(combined, g_storyPendingLine, sizeof(combined) - 1);
            }
            combined[sizeof(combined) - 1] = '\0';
            g_storyPendingLine[0] = '\0';
            g_storyPendingTick = 0;
        }
        LeaveCriticalSection(&g_storyCs);

        if (combined[0]) {
            SpeechSpeakUtf8(combined, false);
        }
        return;
    }

    if (IsStoryDialogueKey(k)) {
        EnsureStoryCs();
        char clean[768];
        KofCleanText(translatedUtf8, clean, sizeof(clean));
        if (!clean[0]) return;

        char prevPending[768] = {0};
        bool shouldQueue = false;

        EnterCriticalSection(&g_storyCs);
        if (!StoryKeySeenRecentlyLocked(k)) {
            RecordStoryKeyLocked(k);
            if (strcmp(clean, g_storyLastLineText) != 0) {
                // If an earlier line was still pending (e.g. multi-line narration block), flush it first
                if (g_storyPendingLine[0]) {
                    strncpy(prevPending, g_storyPendingLine, sizeof(prevPending) - 1);
                    prevPending[sizeof(prevPending) - 1] = '\0';
                }
                strncpy(g_storyLastLineText, clean, sizeof(g_storyLastLineText) - 1);
                g_storyLastLineText[sizeof(g_storyLastLineText) - 1] = '\0';
                strncpy(g_storyPendingLine, clean, sizeof(g_storyPendingLine) - 1);
                g_storyPendingLine[sizeof(g_storyPendingLine) - 1] = '\0';
                g_storyPendingTick = GetTickCount();
                shouldQueue = true;
            }
        }
        LeaveCriticalSection(&g_storyCs);

        if (shouldQueue) {
            LogEvent("STORY", "line %s => \"%s\"", k, clean);
        }
        if (prevPending[0]) {
            SpeechSpeakUtf8(prevPending, false);
        }
    }
}

void UiReaderSpeakCurrentContext() {
    if (g_cmdOpen) {
        if (g_cmdIconWindowOpen) {
            SpeakCommandIconLegend();
            return;
        }
        int cnt = g_cmdPageCount[g_cmdPage];
        if (cnt > 0) {
            SpeechSilence();
            char hdr[160];
            _snprintf(hdr, sizeof(hdr) - 1, T(STR_CMD_PAGE_HDR_FMT),
                      g_cmdPage + 1, GetCmdPageTitle(g_cmdPage), cnt);
            hdr[sizeof(hdr) - 1] = '\0';
            SpeechSpeakUtf8(hdr, false);
            for (int i = 0; i < cnt; i++) {
                char nameFmt[192], cmdFmt[256], line[512];
                FormatCommandTokens(g_cmdPages[g_cmdPage][i].name, nameFmt, sizeof(nameFmt), g_config.numpadNotation);
                FormatCommandTokens(g_cmdPages[g_cmdPage][i].cmd, cmdFmt, sizeof(cmdFmt), g_config.numpadNotation);
                _snprintf(line, sizeof(line) - 1, "%d. %s: %s", i + 1, nameFmt, cmdFmt);
                line[sizeof(line) - 1] = '\0';
                SpeechSpeakUtf8(line, false);
            }
            return;
        }
    }
    if (g_trialStepCount > 0) {
        char hdr[64];
        _snprintf(hdr, sizeof(hdr) - 1, T(STR_TRIAL_LEVEL_FMT), g_trialLevel > 0 ? g_trialLevel : 1);
        hdr[sizeof(hdr) - 1] = '\0';
        SpeakTrialCombo(hdr, true);
        return;
    }
    if (g_missionActive && g_activeMissionRaw[0]) {
        char fmt[640], buf[768];
        ResolveAndFormat(g_activeMissionRaw, fmt, sizeof(fmt));
        _snprintf(buf, sizeof(buf) - 1, T(STR_MISSION_CUR_FMT), fmt);
        SpeechSpeakUtf8(buf, true);
        return;
    }
    if (g_msgBoxOpen && g_lastMsgBoxText[0]) {
        SpeechSpeakUtf8(g_lastMsgBoxText, true);
        return;
    }
    if (g_winResultActive && g_winResultDetail[0]) {
        SpeechSpeakUtf8(g_winResultDetail, true);
        return;
    }
    if (g_movieLastText[0] && (GetTickCount() - g_movieLastTick) < 15000) {
        SpeechSpeakUtf8(g_movieLastText, true);
        return;
    }
    if (g_galOpen) {
        static const StrId TAB_IDS[3] = { STR_GAL_TAB_0, STR_GAL_TAB_1, STR_GAL_TAB_2 };
        const char* tab = (g_galPage >= 0 && g_galPage < 3) ? T(TAB_IDS[g_galPage]) : T(STR_GAL_TAB_0);
        char buf[192];
        if (g_galOpenRate >= 0) {
            _snprintf(buf, sizeof(buf) - 1, T(STR_GAL_CTX_RATE_FMT), tab, g_galOpenRate);
        } else {
            _snprintf(buf, sizeof(buf) - 1, T(STR_GAL_CTX_FMT), tab);
        }
        buf[sizeof(buf) - 1] = '\0';
        SpeechSpeakUtf8(buf, true);
        return;
    }
    if (g_storyCutsceneActive && g_storyLastLineText[0]) {
        char buf[960];
        if (g_storyLastSpeaker[0]) {
            _snprintf(buf, sizeof(buf) - 1, "%s %s", g_storyLastSpeaker, g_storyLastLineText);
        } else {
            strncpy(buf, g_storyLastLineText, sizeof(buf) - 1);
        }
        buf[sizeof(buf) - 1] = '\0';
        SpeechSpeakUtf8(buf, true);
        return;
    }
    if (Phase7SpeakCurrentContext()) {
        return;
    }
    if (g_stageCursor >= 0 && g_stageCursor < g_stageCount) {
        char buf[256];
        _snprintf(buf, sizeof(buf) - 1, T(STR_STAGE_ITEM_FMT),
                  GetStageFriendlyNameById(g_stageIds[g_stageCursor]), g_stageCursor + 1, g_stageCount);
        buf[sizeof(buf) - 1] = '\0';
        SpeechSpeakUtf8(buf, true);
        AudioDescSpeakCurrentStageNow();
        return;
    }
    if (g_charaLastPid >= 0) {
        const char* curName = (g_charaLastPid == 1) ? g_lastCharaNameP2 : g_lastCharaNameP1;
        if (curName[0]) {
            SpeechSpeakUtf8(curName, true);
            AudioDescSpeakCurrentCharacterNow();
            return;
        }
    }
    SpeechRepeatLast();
}
