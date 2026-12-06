#include "kof_hooks.h"
#include "ui_reader.h"
#include "combat_radar.h"
#include "audio_desc.h"
#include "hook.h"
#include "speech.h"
#include "logger.h"
#include "config.h"
#include "i18n.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>

// ============================================================================
// Exact KOF XIII Steam Edition (2013-12-03 x86) RVAs & layouts (ASLR-safe)
// ============================================================================
static const uintptr_t RVA_GFXNODE_INVOKE_EVENT     = 0x000EA1F0;
static const uintptr_t RVA_EXT_INTERFACE_CALLBACK   = 0x00138270;
static const uintptr_t RVA_TRANSLATOR_TRANSLATE     = 0x000A5770;
static const uintptr_t RVA_TRANSLATOR_MOVIE_CAPTION = 0x000A5D40;
static const uintptr_t RVA_BUILD_MISSION_TEXT       = 0x00051B00;
static const uintptr_t RVA_AVATAR_POST_COMBAT_EVENT = 0x0000D080;
static const uintptr_t RVA_MISSILE_ON_RECT_UPDATE   = 0x00085E10;
static const uintptr_t RVA_WMV_PLAYER_OPEN          = 0x00120940;
static const uintptr_t RVA_WMV_PLAYER_PLAY          = 0x00121030;
static const uintptr_t RVA_WMV_PLAYER_CLOSE         = 0x00120E60;
static const uintptr_t RVA_GFX_SET_EXT_RETVAL       = 0x00265610;
static const uintptr_t RVA_TRANSLATOR_SINGLETON     = 0x00431C88;
static const uintptr_t RVA_BATTLE_RESULT_MGR        = 0x00431DD0;
static const uintptr_t RVA_BATTLE_RESULT_INIT_FLAG  = 0x00432074;
static const uintptr_t RVA_GET_WINNER_PLAYER_ID     = 0x00020310;

static uintptr_t g_exeBase = 0x00400000;

// Expected prologues (instruction-boundary exact & relocation-independent)
static const uint8_t SIG_GFXNODE_INVOKE[5] = { 0x55, 0x8B, 0xEC, 0x6A, 0xFF };
static const uint8_t SIG_EXT_INTERFACE[6]  = { 0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF8 };
static const uint8_t SIG_TRANSLATOR[5]     = { 0x55, 0x8B, 0xEC, 0x6A, 0xFF };
static const uint8_t SIG_MOVIE_CAPTION[5]  = { 0x55, 0x8B, 0xEC, 0x51, 0x53 };
static const uint8_t SIG_MISSION_TEXT[5]   = { 0x55, 0x8B, 0xEC, 0x6A, 0xFF };
static const uint8_t SIG_AVATAR_POST_EVT[6]= { 0x55, 0x8B, 0xEC, 0x8B, 0x41, 0x08 };
static const uint8_t SIG_MISSILE_UPDATE[6] = { 0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF8 };
static const uint8_t SIG_WMV_OPEN[5]       = { 0x55, 0x8B, 0xEC, 0x6A, 0xFF };
static const uint8_t SIG_WMV_PLAY[5]       = { 0x8B, 0x41, 0x10, 0x8B, 0x08 };
static const uint8_t SIG_WMV_CLOSE[5]      = { 0x55, 0x8B, 0xEC, 0x6A, 0xFF };
static const uint8_t SIG_GFX_SET_EXT_RETVAL[10] = { 0x8B, 0x54, 0x24, 0x04, 0x8D, 0x81, 0xE4, 0x09, 0x00, 0x00 };

// MSVC 2008/2010 std::string SSO layout (verified in GfxNode ctor at 0x004E978F)
struct MsvcString {
    union {
        char  buf[16];
        char* ptr;
    };
    uint32_t size;
    uint32_t capacity;

    const char* c_str_safe() const {
        if (size == 0 || size > 512) return "";
        const char* p = (capacity >= 16) ? ptr : buf;
        if ((uintptr_t)p < 0x10000) return "";
        return p;
    }
};

static InlineHook g_hookGfxInvoke;
static InlineHook g_hookExtInterface;
static InlineHook g_hookTranslator;
static InlineHook g_hookMovieCaption;
static InlineHook g_hookMissionText;
static InlineHook g_hookAvatarPostEvent;
static InlineHook g_hookMissileUpdate;
static InlineHook g_hookWmvOpen;
static InlineHook g_hookWmvPlay;
static InlineHook g_hookWmvClose;
static InlineHook g_hookSetExtRetVal;

// Captured ExternalInterface return value (populated by Hook_SetExternalInterfaceRetVal on UI thread)
static bool     g_hasExtRetVal = false;
static GFxValue g_lastExtRetVal = {0};
static char     g_lastExtRetStr[256] = {0};

// Using __fastcall with dummy EDX matches MSVC __thiscall (ECX + stack args + callee ret N)
typedef void (__fastcall *GfxNodeInvokeOriginalFn)(void* thisNode, void* edxDummy,
                                                   const char* eventName, const GFxValue* pArgs, uint32_t numArgs);
typedef void (__fastcall *ExtInterfaceOriginalFn)(void* thisHandler, void* edxDummy,
                                                  void* pMovie, const char* methodName, const GFxValue* pArgs, uint32_t argCount);
typedef const char* (__fastcall *TranslatorOriginalFn)(const char* key, void* edxDummy, void* translatorSingleton);
typedef const char* (__stdcall *MovieCaptionOriginalFn)(void* translatorSingleton, const char* fullPath);
typedef MsvcString* (__cdecl *BuildMissionTextOriginalFn)(MsvcString* outStr);
// GFxMovieView::IsAvailable(const char* pPath) -> vtable + 0x28 (verified at 0x004EA355)
typedef bool (__fastcall *GfxMovieIsAvailableFn)(void* thisMovie, void* edxDummy, const char* path);

static volatile LONG g_inInternalTranslate = 0;

bool KofIsReadablePtr(const void* p, size_t len) {
    if ((uintptr_t)p < 0x10000) return false;
    return !IsBadReadPtr(p, len);
}

bool KofReadBattleResult(KofBattleResultData* out) {
    if (!out) return false;
    memset(out, 0, sizeof(*out));
    if (!g_exeBase) return false;

    const uint8_t* initFlag = (const uint8_t*)(g_exeBase + RVA_BATTLE_RESULT_INIT_FLAG);
    const uint8_t* mgrBase  = (const uint8_t*)(g_exeBase + RVA_BATTLE_RESULT_MGR);
    if (!KofIsReadablePtr(initFlag, 1) || ((*initFlag) & 1) == 0) return false;
    if (!KofIsReadablePtr(mgrBase, 0x208)) return false;

    typedef int (__fastcall *GetWinnerFn)(void* thisMgr, void* edxDummy);
    GetWinnerFn getWinner = (GetWinnerFn)(g_exeBase + RVA_GET_WINNER_PLAYER_ID);
    if (!KofIsReadablePtr((const void*)getWinner, 4)) return false;

    int winner = getWinner((void*)mgrBase, nullptr);
    if (winner < 0 || winner > 1) winner = 0;
    out->winnerPlayerId = winner;

    const uint8_t* blk = mgrBase + (size_t)winner * 0x104;
    if (!KofIsReadablePtr(blk + 0xC0, 20)) return false;

    auto clampScore = [](int v) -> int {
        if (v < 0) return 0;
        if (v > 99999999) return 99999999;
        return v;
    };

    out->lifeBonus       = clampScore(*(const int32_t*)(blk + 0xC0));
    out->timeBonus       = clampScore(*(const int32_t*)(blk + 0xC4));
    out->perfectBonus    = clampScore(*(const int32_t*)(blk + 0xC8));
    out->successiveBonus = clampScore(*(const int32_t*)(blk + 0xCC));
    out->maxComboBonus   = clampScore(*(const int32_t*)(blk + 0xD0));

    int64_t sum = (int64_t)out->lifeBonus + out->timeBonus + out->perfectBonus +
                  out->successiveBonus + out->maxComboBonus;
    out->totalScore = (sum > 99999999) ? 99999999 : (sum < 0 ? 0 : (int)sum);

    // Exact thresholds verified in kofxiii.exe @ 0x0041FDB0
    const char* rk = "C";
    if      (out->totalScore > 400000) rk = "SS";
    else if (out->totalScore > 300000) rk = "S";
    else if (out->totalScore > 200000) rk = "A";
    else if (out->totalScore > 100000) rk = "B";
    strncpy(out->rank, rk, sizeof(out->rank) - 1);
    out->rank[sizeof(out->rank) - 1] = '\0';
    return true;
}

static const char* SafeReadGfxNodeName(void* gfxNode) {
    if (!KofIsReadablePtr(gfxNode, 0x90)) return "?";
    const MsvcString* s1 = (const MsvcString*)((const uint8_t*)gfxNode + 0x38);
    const char* n1 = s1->c_str_safe();
    if (n1 && n1[0] && KofIsReadablePtr(n1, 1)) return n1;
    const MsvcString* s2 = (const MsvcString*)((const uint8_t*)gfxNode + 0x5C);
    const char* n2 = s2->c_str_safe();
    if (n2 && n2[0] && KofIsReadablePtr(n2, 1)) return n2;
    return "?";
}

// Checks whether this specific GfxNode's GFxMovieView actually defines _root.<eventName>
// Eliminates 100% of multi-node broadcast duplicates!
static bool GfxNodeHasEvent(void* gfxNode, const char* eventName) {
    if (!KofIsReadablePtr(gfxNode, 0x90) || !eventName || !eventName[0]) return false;
    void* movie = *(void**)((const uint8_t*)gfxNode + 0x88);
    if (!KofIsReadablePtr(movie, 4)) return false;
    void** vtable = *(void***)movie;
    if (!KofIsReadablePtr(vtable, 0x30)) return false;
    GfxMovieIsAvailableFn isAvail = (GfxMovieIsAvailableFn)vtable[0x28 / 4];
    if (!KofIsReadablePtr((const void*)isAvail, 4)) return false;

    char fullPath[256];
    _snprintf(fullPath, sizeof(fullPath) - 1, "_root.%s", eventName);
    fullPath[sizeof(fullPath) - 1] = '\0';
    return isAvail(movie, nullptr, fullPath);
}

const char* KofTranslateKey(const char* key) {
    if (!key || !key[0]) return nullptr;
    uintptr_t singletonAddr = g_exeBase + RVA_TRANSLATOR_SINGLETON;
    const uint8_t* singleton = (const uint8_t*)singletonAddr;
    if (!KofIsReadablePtr(singleton, 8) || singleton[4] == 0) return nullptr;

    const char* cleanKey = (key[0] == '@') ? (key + 1) : key;
    if (!cleanKey[0]) return nullptr;

    InterlockedIncrement(&g_inInternalTranslate);
    const char* res = nullptr;
    if (g_hookTranslator.installed && g_hookTranslator.trampoline) {
        TranslatorOriginalFn orig = (TranslatorOriginalFn)g_hookTranslator.trampoline;
        res = orig(cleanKey, nullptr, (void*)singletonAddr);
    } else {
        TranslatorOriginalFn orig = (TranslatorOriginalFn)(g_exeBase + RVA_TRANSLATOR_TRANSLATE);
        res = orig(cleanKey, nullptr, (void*)singletonAddr);
    }
    InterlockedDecrement(&g_inInternalTranslate);

    if (res && KofIsReadablePtr(res, 1) && res[0] != '\0') {
        return res;
    }
    return nullptr;
}

static bool LooksLikeTranslationKey(const char* s) {
    if (!s || !s[0]) return false;
    if (s[0] == '@') return true;
    // Matches identifiers like WARNING_MESSAGE28, UZA_OK, CHARA_NAME_0a, MAINMENU_01
    bool hasUpper = false;
    bool hasUnderscore = false;
    size_t len = 0;
    for (size_t i = 0; s[i] != '\0'; i++) {
        unsigned char c = (unsigned char)s[i];
        len++;
        if (len > 48) return false;
        if (c >= 'A' && c <= 'Z') { hasUpper = true; continue; }
        if (c == '_') { hasUnderscore = true; continue; }
        if (c >= '0' && c <= '9') continue;
        if (c >= 'a' && c <= 'f') continue; // hex suffix like CHARA_NAME_0a
        return false;
    }
    return hasUpper && hasUnderscore && len >= 4;
}

void KofCleanText(const char* in, char* out, size_t outSize) {
    if (!out || outSize == 0) return;
    out[0] = '\0';
    if (!in) return;

    size_t j = 0;
    bool inTag = false;
    bool lastWasSpace = true;

    for (size_t i = 0; in[i] != '\0' && j + 1 < outSize; i++) {
        // Replace KOF XIII special placeholders (GAMEDATA / newline escapes)
        if (in[i] == '\\') {
            if (strncmp(in + i, "\\GAMEDATA\\", 10) == 0) {
                const char* rep = "los datos del juego";
                for (size_t r = 0; rep[r] && j + 1 < outSize; r++) out[j++] = rep[r];
                lastWasSpace = false;
                i += 9;
                continue;
            }
            if (strncmp(in + i, "\\n", 2) == 0) {
                if (!lastWasSpace && j + 1 < outSize) { out[j++] = ' '; lastWasSpace = true; }
                i += 1;
                continue;
            }
        }

        unsigned char c = (unsigned char)in[i];
        if (c == '<') {
            if ((in[i+1] == 'b' || in[i+1] == 'B') && (in[i+2] == 'r' || in[i+2] == 'R')) {
                if (!lastWasSpace && j + 1 < outSize) { out[j++] = ' '; lastWasSpace = true; }
            }
            inTag = true;
            continue;
        }
        if (c == '>') {
            inTag = false;
            continue;
        }
        if (inTag) continue;

        if (c == '\r' || c == '\n' || c == '\t' || c == ' ') {
            if (!lastWasSpace && j + 1 < outSize) {
                out[j++] = ' ';
                lastWasSpace = true;
            }
            continue;
        }
        out[j++] = (char)c;
        lastWasSpace = false;
    }
    while (j > 0 && out[j - 1] == ' ') j--;
    out[j] = '\0';
}

static void ExpandPercentKeys(const char* in, char* out, size_t outSize) {
    if (!out || outSize == 0) return;
    out[0] = '\0';
    if (!in || !in[0]) return;

    size_t j = 0;
    size_t len = strlen(in);
    for (size_t i = 0; i < len && j + 1 < outSize; ) {
        if (in[i] == '%') {
            size_t end = i + 1;
            bool validKey = true;
            while (end < len && in[end] != '%' && (end - i) <= 50) {
                unsigned char c = (unsigned char)in[end];
                if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) {
                    validKey = false;
                    break;
                }
                end++;
            }
            if (validKey && end < len && in[end] == '%' && (end - i) >= 3) {
                char key[64];
                size_t klen = end - i - 1;
                if (klen < sizeof(key)) {
                    memcpy(key, in + i + 1, klen);
                    key[klen] = '\0';
                    const char* tr = KofTranslateKey(key);
                    if (tr && tr[0]) {
                        char trClean[256];
                        KofCleanText(tr, trClean, sizeof(trClean));
                        for (size_t r = 0; trClean[r] && j + 1 < outSize; r++) {
                            out[j++] = trClean[r];
                        }
                        i = end + 1;
                        continue;
                    }
                }
            }
        }
        out[j++] = in[i++];
    }
    out[j] = '\0';
}

static bool ExpandAtKeys(const char* in, char* out, size_t outSize) {
    if (!in || !out || outSize == 0) return false;
    out[0] = '\0';
    bool replacedAny = false;
    size_t j = 0;
    size_t len = strlen(in);
    for (size_t i = 0; i < len && j + 1 < outSize; ) {
        if (in[i] == '@') {
            size_t end = i + 1;
            while (end < len && (end - i) <= 48) {
                unsigned char c = (unsigned char)in[end];
                if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || (c >= 'a' && c <= 'f')) {
                    end++;
                } else {
                    break;
                }
            }
            if ((end - i) >= 4) {
                char keyTok[64];
                size_t klen = end - i;
                if (klen < sizeof(keyTok)) {
                    memcpy(keyTok, in + i, klen);
                    keyTok[klen] = '\0';
                    const char* tr = KofTranslateKey(keyTok);
                    if (tr && tr[0]) {
                        for (size_t r = 0; tr[r] && j + 1 < outSize; ++r) {
                            out[j++] = tr[r];
                        }
                        replacedAny = true;
                        i = end;
                        continue;
                    }
                }
            }
        }
        out[j++] = in[i++];
    }
    out[j] = '\0';
    return replacedAny;
}

void KofResolveText(const char* raw, char* outBuf, size_t outSize) {
    if (!outBuf || outSize == 0) return;
    outBuf[0] = '\0';
    if (!raw || !raw[0]) return;

    char atExpanded[768] = {0};
    const char* src = raw;
    if (LooksLikeTranslationKey(raw)) {
        const char* tr = KofTranslateKey(raw);
        // KOF XIII's Translator returns the raw key without '@' when a compound key isn't found in translate.lua
        bool isEchoedRaw = (!tr || !tr[0]) ||
                           (raw[0] == '@' && strcmp(tr, raw + 1) == 0) ||
                           (strcmp(tr, raw) == 0);
        if (!isEchoedRaw) {
            src = tr;
        } else if (strchr(raw, '@') != nullptr) {
            if (ExpandAtKeys(raw, atExpanded, sizeof(atExpanded))) {
                src = atExpanded;
            }
        }
    } else if (strchr(raw, '@') != nullptr) {
        if (ExpandAtKeys(raw, atExpanded, sizeof(atExpanded))) {
            src = atExpanded;
        }
    }
    if (strchr(src, '%') != nullptr) {
        char expanded[768];
        ExpandPercentKeys(src, expanded, sizeof(expanded));
        KofCleanText(expanded, outBuf, outSize);
    } else {
        KofCleanText(src, outBuf, outSize);
    }
}

static void FormatArgsForLog(const GFxValue* pArgs, uint32_t numArgs, char* out, size_t outSize) {
    out[0] = '\0';
    if (!pArgs || numArgs == 0) return;
    if (numArgs > 16) numArgs = 16;

    size_t pos = 0;
    for (uint32_t i = 0; i < numArgs && pos + 8 < outSize; i++) {
        if (i > 0) pos += _snprintf(out + pos, outSize - pos, ", ");
        uint32_t t = pArgs[i].type & 0x1F;
        switch (t) {
            case 0: pos += _snprintf(out + pos, outSize - pos, "undef"); break;
            case 1: pos += _snprintf(out + pos, outSize - pos, "null"); break;
            case 2: pos += _snprintf(out + pos, outSize - pos, "%s", pArgs[i].bValue ? "true" : "false"); break;
            case 3: pos += _snprintf(out + pos, outSize - pos, "%.4g", pArgs[i].nValue); break;
            case 4: {
                const char* s = pArgs[i].pString;
                if (KofIsReadablePtr(s, 1)) {
                    char clean[256];
                    KofCleanText(s, clean, sizeof(clean));
                    if (LooksLikeTranslationKey(s)) {
                        const char* tr = KofTranslateKey(s);
                        if (tr) {
                            char trClean[256];
                            KofCleanText(tr, trClean, sizeof(trClean));
                            pos += _snprintf(out + pos, outSize - pos, "\"%s\"[=\"%s\"]", clean, trClean);
                            break;
                        }
                    }
                    pos += _snprintf(out + pos, outSize - pos, "\"%s\"", clean);
                } else {
                    pos += _snprintf(out + pos, outSize - pos, "<badstr>");
                }
                break;
            }
            case 5: {
                const wchar_t* ws = pArgs[i].pStringW;
                if (KofIsReadablePtr(ws, 2)) {
                    char u8[256] = {0};
                    WideCharToMultiByte(CP_UTF8, 0, ws, -1, u8, sizeof(u8) - 1, nullptr, nullptr);
                    pos += _snprintf(out + pos, outSize - pos, "L\"%s\"", u8);
                } else {
                    pos += _snprintf(out + pos, outSize - pos, "<badwstr>");
                }
                break;
            }
            default:
                pos += _snprintf(out + pos, outSize - pos, "<type:%u>", (unsigned)pArgs[i].type);
                break;
        }
    }
    out[outSize - 1] = '\0';
}

// ============================================================================
// High-frequency spam filters (recorded via LogThrottleRecord instead of flooding)
// ============================================================================
static bool IsHighFrequencySpamEvent(const char* name) {
    if (!name) return true;
    return strcmp(name, "eventStateString") == 0 ||
           strcmp(name, "AddKeyHistory") == 0 ||
           strcmp(name, "eventP1CCGaugeAnimationChange") == 0 ||
           strcmp(name, "eventP2CCGaugeAnimationChange") == 0 ||
           strcmp(name, "eventP1PowerGaugeAnimationChange") == 0 ||
           strcmp(name, "eventP2PowerGaugeAnimationChange") == 0 ||
           strcmp(name, "eventP1HpChanged") == 0 ||
           strcmp(name, "eventP2HpChanged") == 0 ||
           strcmp(name, "eventP1GuardChanged") == 0 ||
           strcmp(name, "eventP2GuardChanged") == 0 ||
           strcmp(name, "ChangePlayer1ComboAnimation") == 0 ||
           strcmp(name, "ChangePlayer2ComboAnimation") == 0 ||
           strcmp(name, "Player1ComboFinish") == 0 ||
           strcmp(name, "Player2ComboFinish") == 0 ||
           strcmp(name, "eventTrainingScoreBoardSetScore") == 0 ||
           strcmp(name, "eventAdvanceTime") == 0 ||
           strcmp(name, "eventBattleGaugeRefresh") == 0 ||
           strcmp(name, "eventAdvanceContinueTime") == 0 ||
           strcmp(name, "eventAdvanceContinueServiceTime") == 0 ||
           strcmp(name, "eventColorSelectAdvanceTime") == 0 ||
           strcmp(name, "eventCheckLoadComplete") == 0 ||
           strcmp(name, "eventClearTimerCountAnimation") == 0 ||
           strcmp(name, "eventSetSubTitleFrame") == 0 ||
           strcmp(name, "NodeEventCharaSelExcludeColor") == 0;
}

static bool IsHighFrequencyExtCall(const char* name, const GFxValue* pArgs, uint32_t argCount) {
    if (!name) return true;
    if (strcmp(name, "exNotifyEvent") == 0 && argCount >= 1 && ((pArgs[0].type & 0x1F) == 4) &&
        KofIsReadablePtr(pArgs[0].pString, 1) &&
        strcmp(pArgs[0].pString, "StartMatchingLineAnimation") == 0) {
        return true;
    }
    return strcmp(name, "exGetBattleTime") == 0 ||
           strcmp(name, "exGetFighterHealthPoint") == 0 ||
           strcmp(name, "exGetFighterGuardPoint") == 0 ||
           strcmp(name, "exGetPlayerPowerValue") == 0 ||
           strcmp(name, "exGetPlayerCCValue") == 0 ||
           strcmp(name, "exGetCCGaugeMAXNum") == 0 ||
           strcmp(name, "exGetPowerGaugeMAXStock") == 0 ||
           strcmp(name, "exGetSpecialItemVisible") == 0 ||
           strcmp(name, "exGetSpecialItemNum") == 0 ||
           strcmp(name, "exGetImageParameter") == 0 ||
           strcmp(name, "exGetCharacterSelectTableContents") == 0 ||
           strcmp(name, "exGetReversideCharacterContents") == 0 ||
           strcmp(name, "exGetPlayerSelectCharacter") == 0 ||
           strcmp(name, "exGetAvailableTeamMember") == 0 ||
           strcmp(name, "exGetAvailableTeamMemberCount") == 0 ||
           strcmp(name, "exGetPlayerDecisionInfo") == 0 ||
           strcmp(name, "kofxGetLanguage") == 0 ||
           strcmp(name, "exOwnerSettingLanguage") == 0 ||
           strcmp(name, "kofxTranslateMessage") == 0 ||
           strcmp(name, "exTranslateMessage") == 0 ||
           strcmp(name, "exCustomOpenIcon") == 0 ||
           strcmp(name, "exCustomNewIcon") == 0 ||
           strcmp(name, "exGalleryOpenVisual") == 0 ||
           strcmp(name, "exGalleryNewVisual") == 0 ||
           strcmp(name, "exOnlineUseCharactorAmount") == 0 ||
           strcmp(name, "exCharacterPoint") == 0;
}

// ============================================================================
// Detour Functions
// ============================================================================
static void __fastcall Hook_GfxNode_InvokeEvent(void* thisNode, void* edxDummy,
                                                const char* eventName, const GFxValue* pArgs, uint32_t numArgs) {
    if (eventName && KofIsReadablePtr(eventName, 1)) {
        if (IsHighFrequencySpamEvent(eventName)) {
            LogThrottleRecord("GFX", eventName);
            if ((strcmp(eventName, "eventTrainingScoreBoardSetScore") == 0 ||
                 strcmp(eventName, "ChangePlayer1ComboAnimation") == 0 ||
                 strcmp(eventName, "Player1ComboFinish") == 0) &&
                GfxNodeHasEvent(thisNode, eventName)) {
                UiReaderOnHighFreqGfxEvent(eventName, pArgs, numArgs);
            }
        } else if (GfxNodeHasEvent(thisNode, eventName)) {
            double t0 = LogGetElapsedMs();
            const char* nodeName = SafeReadGfxNodeName(thisNode);
            char argsBuf[1024];
            FormatArgsForLog(pArgs, numArgs, argsBuf, sizeof(argsBuf));
            LogEvent("GFX_EVT", "[%s] %s(%s)", nodeName, eventName, argsBuf);
            bool handled = UiReaderOnGfxEvent(nodeName, eventName, pArgs, numArgs);
            if (!handled) {
                LogUnhandledEvent(nodeName, eventName, argsBuf);
            }
            LogPerfWarning("GfxNode::InvokeEvent hook", LogGetElapsedMs() - t0, eventName);
        }
    }

    GfxNodeInvokeOriginalFn orig = (GfxNodeInvokeOriginalFn)g_hookGfxInvoke.trampoline;
    orig(thisNode, edxDummy, eventName, pArgs, numArgs);
}

static void __fastcall Hook_ExternalInterface_Callback(void* thisHandler, void* edxDummy,
                                                       void* pMovie, const char* methodName,
                                                       const GFxValue* pArgs, uint32_t argCount) {
    bool hasValidName = (methodName && KofIsReadablePtr(methodName, 1));
    bool notifyUi = false;
    if (hasValidName) {
        if (IsHighFrequencyExtCall(methodName, pArgs, argCount)) {
            LogThrottleRecord("EXT", methodName);
        } else {
            if (g_config.logExternalInterface) {
                char argsBuf[1024];
                FormatArgsForLog(pArgs, argCount, argsBuf, sizeof(argsBuf));
                LogEvent("EXT_IF", "%s(%s)", methodName, argsBuf);
            }
            notifyUi = true;
        }
    }

    g_hasExtRetVal = false;
    g_lastExtRetStr[0] = '\0';

    ExtInterfaceOriginalFn orig = (ExtInterfaceOriginalFn)g_hookExtInterface.trampoline;
    orig(thisHandler, edxDummy, pMovie, methodName, pArgs, argCount);

    if (hasValidName) {
        if (notifyUi) {
            UiReaderOnExternalInterface(methodName, pArgs, argCount);
        }
        if (g_hasExtRetVal) {
            if (strcmp(methodName, "kofxGetLanguage") == 0 ||
                strcmp(methodName, "exOwnerSettingLanguage") == 0) {
                uint32_t rt = g_lastExtRetVal.type & 0x1F;
                if (g_lastExtRetStr[0]) I18nOnGameLanguageString(g_lastExtRetStr);
                else if (rt == 3)       I18nOnGameLanguageId((int)g_lastExtRetVal.nValue);
            }
            UiReaderOnExternalInterfaceResult(methodName, pArgs, argCount, &g_lastExtRetVal, g_lastExtRetStr);
        }
    }
}

static const char* __fastcall Hook_Translator_Translate(const char* key, void* edxDummy, void* translatorSingleton) {
    TranslatorOriginalFn orig = (TranslatorOriginalFn)g_hookTranslator.trampoline;
    const char* result = orig(key, edxDummy, translatorSingleton);

    if (InterlockedCompareExchange(&g_inInternalTranslate, 0, 0) == 0) {
        if (key && KofIsReadablePtr(key, 1) && key[0] &&
            result && KofIsReadablePtr(result, 1) && result[0]) {
            // Notify UI reader (used for Story Mode visual novel cutscenes & speaker names)
            UiReaderOnTranslation(key, result);

            if (g_config.logTranslations || g_config.speakRawTranslations) {
                char clean[512];
                KofCleanText(result, clean, sizeof(clean));
                if (g_config.logTranslations) {
                    LogEvent("TRANS", "%s => \"%s\"", key, clean);
                }
                if (g_config.speakRawTranslations && clean[0]) {
                    SpeechSpeakUtf8(clean, false);
                }
            }
        }
    }
    return result;
}

static const char* __stdcall Hook_Translator_MovieCaption(void* translatorSingleton, const char* fullPath) {
    MovieCaptionOriginalFn orig = (MovieCaptionOriginalFn)g_hookMovieCaption.trampoline;
    const char* result = orig(translatorSingleton, fullPath);

    if (fullPath && KofIsReadablePtr(fullPath, 1) && fullPath[0] &&
        result && KofIsReadablePtr(result, 1) && result[0]) {
        UiReaderOnMovieCaption(fullPath, result);
    }
    return result;
}

static MsvcString* __cdecl Hook_BuildActiveMissionText(MsvcString* outStr) {
    BuildMissionTextOriginalFn orig = (BuildMissionTextOriginalFn)g_hookMissionText.trampoline;
    MsvcString* res = orig(outStr);

    if (outStr && KofIsReadablePtr(outStr, sizeof(MsvcString))) {
        const char* txt = outStr->c_str_safe();
        if (txt && txt[0] && KofIsReadablePtr(txt, 1)) {
            UiReaderOnBattleMissionText(txt);
        }
    }
    return res;
}

// ============================================================================
// Hook 6: Avatar::PostCombatEvent (0x0040D080, __thiscall, ret 4)
// Captures real-time Blocks (crouch/stand/air/Guard Crush) and Hits (low/mid/high/air/throw/counter) for P1 & P2
// ============================================================================
typedef void (__thiscall *AvatarPostEventFn)(void* pAvatar, uint32_t eventId);

static void __fastcall Hook_AvatarPostEvent(void* pAvatar, void* /*edx*/, uint32_t eventId) {
    CombatRadarOnCombatEvent(pAvatar, eventId);
    AvatarPostEventFn orig = (AvatarPostEventFn)g_hookAvatarPostEvent.trampoline;
    if (orig) orig(pAvatar, eventId);
}

// ============================================================================
// Hook 7: MissileController::OnRectUpdate (0x00485E10, __thiscall, ret 12)
// Captures live world (X, Y) and owner of every active projectile on screen (P1 & P2)
// ============================================================================
typedef void (__thiscall *MissileUpdateFn)(void* pMissile, void* pCore, void* arg1, void* arg2);

static void __fastcall Hook_MissileUpdate(void* pMissile, void* /*edx*/, void* pCore, void* arg1, void* arg2) {
    CombatRadarOnMissileUpdate(pMissile, pCore);
    MissileUpdateFn orig = (MissileUpdateFn)g_hookMissileUpdate.trampoline;
    if (orig) orig(pMissile, pCore, arg1, arg2);
}

// ============================================================================
// Hooks 8/9/10: Pre-rendered WMV Video Lifecycle (Phase 6 Audio Description)
//   Open  (0x00520940, __stdcall, ret 12): builds "video/<name>.wmv" & creates WmvPlayer
//   Play  (0x00521030, __thiscall, ret 0): IMediaControl::Run
//   Close (0x00520E60, __stdcall, ret 4):  ~WmvPlayer -> IMediaControl::Stop
// ============================================================================
typedef void* (__stdcall *WmvOpenFn)(void* outSharedPtr, const MsvcString* movieName, void* arg2);
typedef void  (__thiscall *WmvPlayFn)(void* pPlayer);
typedef void  (__stdcall *WmvCloseFn)(void* pPlayer);

static void* __stdcall Hook_WmvOpen(void* outSharedPtr, const MsvcString* movieName, void* arg2) {
    char nameCopy[96] = {0};
    if (movieName && KofIsReadablePtr(movieName, sizeof(MsvcString))) {
        const char* s = movieName->c_str_safe();
        if (s && KofIsReadablePtr(s, 1) && s[0]) {
            strncpy(nameCopy, s, sizeof(nameCopy) - 1);
            nameCopy[sizeof(nameCopy) - 1] = '\0';
        }
    }
    WmvOpenFn orig = (WmvOpenFn)g_hookWmvOpen.trampoline;
    void* ret = orig ? orig(outSharedPtr, movieName, arg2) : outSharedPtr;

    void* pPlayer = nullptr;
    if (outSharedPtr && KofIsReadablePtr(outSharedPtr, 4)) {
        pPlayer = *(void* const*)outSharedPtr;
    }
    AudioDescOnMovieOpen(pPlayer, nameCopy);
    return ret;
}

static void __fastcall Hook_WmvPlay(void* pPlayer, void* /*edx*/) {
    AudioDescOnMoviePlay(pPlayer);
    WmvPlayFn orig = (WmvPlayFn)g_hookWmvPlay.trampoline;
    if (orig) orig(pPlayer);
}

static void __stdcall Hook_WmvClose(void* pPlayer) {
    AudioDescOnMovieClose(pPlayer);
    WmvCloseFn orig = (WmvCloseFn)g_hookWmvClose.trampoline;
    if (orig) orig(pPlayer);
}

// ============================================================================
// Hook 11: GFxMovieRoot::SetExternalInterfaceRetVal (0x00665610, __thiscall, ret 4)
// Captures real return values from ExternalInterface calls (icons, records, rankings, online!)
// ============================================================================
typedef void (__thiscall *SetExtRetValFn)(void* pMovie, const GFxValue* pVal);

static void __fastcall Hook_SetExternalInterfaceRetVal(void* pMovie, void* /*edx*/, const GFxValue* pVal) {
    if (pVal && KofIsReadablePtr(pVal, sizeof(GFxValue))) {
        g_lastExtRetVal = *pVal;
        g_lastExtRetStr[0] = '\0';
        uint32_t t = pVal->type & 0x1F;
        if (t == 4 && pVal->pString && KofIsReadablePtr(pVal->pString, 1)) {
            strncpy(g_lastExtRetStr, pVal->pString, sizeof(g_lastExtRetStr) - 1);
            g_lastExtRetStr[sizeof(g_lastExtRetStr) - 1] = '\0';
        } else if (t == 5 && pVal->pStringW && KofIsReadablePtr(pVal->pStringW, 2)) {
            WideCharToMultiByte(CP_UTF8, 0, pVal->pStringW, -1, g_lastExtRetStr, sizeof(g_lastExtRetStr) - 1, nullptr, nullptr);
            g_lastExtRetStr[sizeof(g_lastExtRetStr) - 1] = '\0';
        }
        g_hasExtRetVal = true;
    }
    SetExtRetValFn orig = (SetExtRetValFn)g_hookSetExtRetVal.trampoline;
    if (orig) orig(pMovie, pVal);
}

bool KofReadPlayerTeamCharacters(int pid, int outCharIds[3], int* outCount) {
    if (!outCharIds || !outCount) return false;
    outCharIds[0] = outCharIds[1] = outCharIds[2] = -1;
    *outCount = 0;
    if (!g_exeBase || (pid != 0 && pid != 1)) return false;

    // Verified from GetPlayerSelectCharacter (@0x4EB19E..0x4EB206):
    //   init flag  : g_exeBase + 0x00432074 (bit 0 != 0)
    //   team base  : g_exeBase + 0x00431E1C + (pid & 1) * 0x104
    //   member cnt : *(uint32_t*)(teamBase + 0x54)
    //   charId[s]  : *(int16_t*)(teamBase + s * 0x1C)
    uintptr_t initAddr = g_exeBase + 0x00432074u;
    if (!KofIsReadablePtr((const void*)initAddr, 1)) return false;
    if ((*(const uint8_t*)initAddr & 1u) == 0) return false;

    uintptr_t teamBase = g_exeBase + 0x00431E1Cu + (uintptr_t)(pid & 1) * 0x104u;
    if (!KofIsReadablePtr((const void*)teamBase, 0x58u)) return false;

    uint32_t cnt = *(const uint32_t*)(teamBase + 0x54u);
    if (cnt == 0 || cnt > 3u) return false;

    int valid = 0;
    for (uint32_t s = 0; s < cnt; ++s) {
        int16_t cid = *(const int16_t*)(teamBase + s * 0x1Cu);
        if (cid >= 0 && cid <= 0x25) {
            outCharIds[s] = (int)cid;
            valid++;
        } else {
            outCharIds[s] = -1;
        }
    }
    *outCount = (int)cnt;
    return valid > 0;
}

// ============================================================================
// Public Install / Uninstall / Hotkeys
// ============================================================================
bool KofHooksInstall() {
    UiReaderReset();
    g_exeBase = (uintptr_t)GetModuleHandleW(nullptr);
    LogInfo("Installing Phase 2-7 hooks into process (ImageBase=0x%08X)...", (unsigned)g_exeBase);
    bool ok1  = HookInstall(&g_hookGfxInvoke, g_exeBase + RVA_GFXNODE_INVOKE_EVENT,
                            (void*)&Hook_GfxNode_InvokeEvent, SIG_GFXNODE_INVOKE, sizeof(SIG_GFXNODE_INVOKE));
    bool ok2  = HookInstall(&g_hookExtInterface, g_exeBase + RVA_EXT_INTERFACE_CALLBACK,
                            (void*)&Hook_ExternalInterface_Callback, SIG_EXT_INTERFACE, sizeof(SIG_EXT_INTERFACE));
    bool ok3  = HookInstall(&g_hookTranslator, g_exeBase + RVA_TRANSLATOR_TRANSLATE,
                            (void*)&Hook_Translator_Translate, SIG_TRANSLATOR, sizeof(SIG_TRANSLATOR));
    bool ok4  = HookInstall(&g_hookMovieCaption, g_exeBase + RVA_TRANSLATOR_MOVIE_CAPTION,
                            (void*)&Hook_Translator_MovieCaption, SIG_MOVIE_CAPTION, sizeof(SIG_MOVIE_CAPTION));
    bool ok5  = HookInstall(&g_hookMissionText, g_exeBase + RVA_BUILD_MISSION_TEXT,
                            (void*)&Hook_BuildActiveMissionText, SIG_MISSION_TEXT, sizeof(SIG_MISSION_TEXT));
    bool ok6  = HookInstall(&g_hookAvatarPostEvent, g_exeBase + RVA_AVATAR_POST_COMBAT_EVENT,
                            (void*)&Hook_AvatarPostEvent, SIG_AVATAR_POST_EVT, sizeof(SIG_AVATAR_POST_EVT));
    bool ok7  = HookInstall(&g_hookMissileUpdate, g_exeBase + RVA_MISSILE_ON_RECT_UPDATE,
                            (void*)&Hook_MissileUpdate, SIG_MISSILE_UPDATE, sizeof(SIG_MISSILE_UPDATE));
    bool ok8  = HookInstall(&g_hookWmvOpen, g_exeBase + RVA_WMV_PLAYER_OPEN,
                            (void*)&Hook_WmvOpen, SIG_WMV_OPEN, sizeof(SIG_WMV_OPEN));
    bool ok9  = HookInstall(&g_hookWmvPlay, g_exeBase + RVA_WMV_PLAYER_PLAY,
                            (void*)&Hook_WmvPlay, SIG_WMV_PLAY, sizeof(SIG_WMV_PLAY));
    bool ok10 = HookInstall(&g_hookWmvClose, g_exeBase + RVA_WMV_PLAYER_CLOSE,
                            (void*)&Hook_WmvClose, SIG_WMV_CLOSE, sizeof(SIG_WMV_CLOSE));
    bool ok11 = HookInstall(&g_hookSetExtRetVal, g_exeBase + RVA_GFX_SET_EXT_RETVAL,
                            (void*)&Hook_SetExternalInterfaceRetVal, SIG_GFX_SET_EXT_RETVAL, sizeof(SIG_GFX_SET_EXT_RETVAL));

    LogInfo("Hook summary: GfxNode=%d, ExternalInterface=%d, Translator=%d, MovieCaption=%d, MissionText=%d, CombatEvent=%d, Missile=%d, WmvOpen=%d, WmvPlay=%d, WmvClose=%d, SetExtRetVal=%d",
            ok1 ? 1 : 0, ok2 ? 1 : 0, ok3 ? 1 : 0, ok4 ? 1 : 0, ok5 ? 1 : 0,
            ok6 ? 1 : 0, ok7 ? 1 : 0, ok8 ? 1 : 0, ok9 ? 1 : 0, ok10 ? 1 : 0, ok11 ? 1 : 0);
    return ok1 || ok2 || ok3;
}

void KofHooksUninstall() {
    HookRemove(&g_hookSetExtRetVal);
    HookRemove(&g_hookWmvClose);
    HookRemove(&g_hookWmvPlay);
    HookRemove(&g_hookWmvOpen);
    HookRemove(&g_hookMissileUpdate);
    HookRemove(&g_hookAvatarPostEvent);
    HookRemove(&g_hookMissionText);
    HookRemove(&g_hookMovieCaption);
    HookRemove(&g_hookTranslator);
    HookRemove(&g_hookExtInterface);
    HookRemove(&g_hookGfxInvoke);
}

void KofHotkeysPoll() {
    static bool prevF1  = false;
    static bool prevF2  = false;
    static bool prevF3  = false;
    static bool prevF4  = false;
    static bool prevF5  = false;
    static bool prevF6  = false;
    static bool prevF7  = false;
    static bool prevF8  = false;
    static bool prevF9  = false;
    static bool prevF11 = false;
    static bool prevF12 = false;

    bool f1    = (GetAsyncKeyState(VK_F1)      & 0x8000) != 0;
    bool f2    = (GetAsyncKeyState(VK_F2)      & 0x8000) != 0;
    bool f3    = (GetAsyncKeyState(VK_F3)      & 0x8000) != 0;
    bool f4    = (GetAsyncKeyState(VK_F4)      & 0x8000) != 0;
    bool f5    = (GetAsyncKeyState(VK_F5)      & 0x8000) != 0;
    bool f6    = (GetAsyncKeyState(VK_F6)      & 0x8000) != 0;
    bool f7    = (GetAsyncKeyState(VK_F7)      & 0x8000) != 0;
    bool f8    = (GetAsyncKeyState(VK_F8)      & 0x8000) != 0;
    bool f9    = (GetAsyncKeyState(VK_F9)      & 0x8000) != 0;
    bool f11   = (GetAsyncKeyState(VK_F11)     & 0x8000) != 0;
    bool f12   = (GetAsyncKeyState(VK_F12)     & 0x8000) != 0;
    bool ctrl  = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
    bool shift = (GetAsyncKeyState(VK_SHIFT)   & 0x8000) != 0;

    if (f1 && !prevF1) {
        LogInfo("Hotkey F1: Quick help spoken");
        SpeechSpeakUtf8(T(STR_HELP_F1), true);
    }

    if (f2 && !prevF2) {
        CombatAudioCycleCategory();
    }

    if (f3 && !prevF3) {
        CombatAudioAdjustVolume(-10);
    }

    if (f4 && !prevF4) {
        CombatAudioAdjustVolume(+10);
    }

    if (f5 && !prevF5) {
        if (shift) CombatAudioCycleTickWave();
        else       CombatAudioPreviewCurrent();
    }

    if (f6 && !prevF6) {
        UiReaderSpeakCurrentContext();
    }

    if (f7 && !prevF7) {
        g_config.numpadNotation = !g_config.numpadNotation;
        LogInfo("Hotkey F7: NumpadNotation = %d", g_config.numpadNotation ? 1 : 0);
        SpeechSpeakUtf8(T(g_config.numpadNotation ? STR_HK_NUMPAD_ON : STR_HK_NUMPAD_OFF), true);
    }

    if (f8 && !prevF8) {
        if (shift) {
            g_config.audioDescEnabled = !g_config.audioDescEnabled;
            SaveAudioDescConfig();
            LogInfo("Hotkey Shift+F8: AudioDescription = %d", g_config.audioDescEnabled ? 1 : 0);
            SpeechSpeakUtf8(T(g_config.audioDescEnabled ? STR_HK_AD_ON : STR_HK_AD_OFF), true);
        } else {
            g_config.readDescriptions = !g_config.readDescriptions;
            LogInfo("Hotkey F8: ReadDescriptions = %d", g_config.readDescriptions ? 1 : 0);
            SpeechSpeakUtf8(T(g_config.readDescriptions ? STR_HK_MENU_DESC_ON : STR_HK_MENU_DESC_OFF), true);
        }
    }

    if (f9 && !prevF9) {
        g_config.speakRawTranslations = !g_config.speakRawTranslations;
        g_config.logTranslations = g_config.speakRawTranslations;
        LogInfo("Hotkey F9: Raw translation speech/log = %d", g_config.speakRawTranslations ? 1 : 0);
        SpeechSpeakUtf8(T(g_config.speakRawTranslations ? STR_HK_DIAG_ON : STR_HK_DIAG_OFF), true);
    }

    if (f11 && !prevF11) {
        SpeechRepeatLast();
    }

    if (f12 && !prevF12) {
        if (ctrl && shift) {
            LogDumpFlightRecorder("Ctrl+Shift+F12 snapshot");
            LogThrottleFlush(true);
            LogPrintSessionSummary();
            LogFlush();
            SpeechSpeakUtf8(T(STR_HK_LOG_SAVED), true);
        } else {
            bool nowMuted = !SpeechIsMuted();
            if (nowMuted) {
                SpeechSpeakUtf8(T(STR_HK_MUTED), true);
                Sleep(600);
                SpeechSetMuted(true);
            } else {
                SpeechSetMuted(false);
                SpeechSpeakUtf8(T(STR_HK_UNMUTED), true);
            }
        }
    }

    prevF1  = f1;
    prevF2  = f2;
    prevF3  = f3;
    prevF4  = f4;
    prevF5  = f5;
    prevF6  = f6;
    prevF7  = f7;
    prevF8  = f8;
    prevF9  = f9;
    prevF11 = f11;
    prevF12 = f12;
}
