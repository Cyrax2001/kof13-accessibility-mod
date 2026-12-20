#include "kof_hooks.h"
#include "kof_edition.h"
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

static uintptr_t g_exeBase = 0x00400000;

// MSVC std::string SSO layout (24 bytes — identical in MSVC 2010 Steam Edition & MSVC 2019/2022 Global Match!)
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
typedef void (__fastcall *GfxNodeInvokeOriginalFn_SE)(void* thisNode, void* edxDummy,
                                                      const char* eventName, const GFxValue* pArgs, uint32_t numArgs);
typedef void (__fastcall *GfxNodeInvokeOriginalFn_GM)(void* thisNode, void* edxDummy,
                                                      const char* eventName, uint32_t eventNameLen,
                                                      const GFxValue* pArgs, uint32_t numArgs);
typedef void (__fastcall *ExtInterfaceOriginalFn)(void* thisHandler, void* edxDummy,
                                                  void* pMovie, const char* methodName, const GFxValue* pArgs, uint32_t argCount);
typedef const char* (__fastcall *TranslatorOriginalFn_SE)(const char* key, void* edxDummy, void* translatorSingleton);
typedef const char* (__fastcall *TranslatorOriginalFn_GM)(void* translatorSingleton, void* edxDummy, const char* key);
typedef const char* (__stdcall  *MovieCaptionOriginalFn_SE)(void* translatorSingleton, const char* fullPath);
typedef MsvcString* (__fastcall *MovieCaptionOriginalFn_GM)(void* thisCaptionPlayer, void* edxDummy,
                                                            MsvcString* outStr, const char* mesKey);
typedef MsvcString* (__cdecl    *BuildMissionTextOriginalFn_SE)(MsvcString* outStr);
typedef MsvcString* (__fastcall *BuildMissionTextOriginalFn_GM)(MsvcString* outStr, void* edxDummy);
// GFxMovieView::IsAvailable(const char* pPath) -> vtable + 0x28 (verified in both SE & GM)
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

    const KofOffsets& off = KofGetOffsets();
    if (!KofIsStaticInitialized(g_exeBase, off.rvaGameDataInitFlag)) return false;

    const uint8_t* mgrBase = (const uint8_t*)(g_exeBase + off.rvaPlayerSlotBase);
    if (!KofIsReadablePtr(mgrBase, off.stridePlayerSlot * 2)) return false;

    typedef int (__fastcall *GetWinnerFn)(void* thisMgr, void* edxDummy);
    GetWinnerFn getWinner = (GetWinnerFn)(g_exeBase + off.rvaGetWinnerPlayerId);
    if (!KofIsReadablePtr((const void*)getWinner, 4)) return false;

    int winner = getWinner((void*)mgrBase, nullptr);
    if (winner < 0 || winner > 1) winner = 0;
    out->winnerPlayerId = winner;

    const uint8_t* blk = mgrBase + (size_t)winner * off.stridePlayerSlot;
    const uint8_t* bonusBase = blk + off.offSlotBonusBase;
    if (!KofIsReadablePtr(bonusBase, 20)) return false;

    auto clampScore = [](int v) -> int {
        if (v < 0) return 0;
        if (v > 99999999) return 99999999;
        return v;
    };

    out->lifeBonus       = clampScore(*(const int32_t*)(bonusBase + 0x00));
    out->timeBonus       = clampScore(*(const int32_t*)(bonusBase + 0x04));
    out->perfectBonus    = clampScore(*(const int32_t*)(bonusBase + 0x08));
    out->successiveBonus = clampScore(*(const int32_t*)(bonusBase + 0x0C));
    out->maxComboBonus   = clampScore(*(const int32_t*)(bonusBase + 0x10));

    int64_t sum = (int64_t)out->lifeBonus + out->timeBonus + out->perfectBonus +
                  out->successiveBonus + out->maxComboBonus;
    out->totalScore = (sum > 99999999) ? 99999999 : (sum < 0 ? 0 : (int)sum);

    // Exact thresholds verified in kofxiii.exe @ 0x0041FDB0 & game.exe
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
    const KofOffsets& off = KofGetOffsets();
    if (!KofIsReadablePtr(gfxNode, off.gfxNodeMinReadSize)) return "?";
    const MsvcString* s1 = (const MsvcString*)((const uint8_t*)gfxNode + off.offGfxNodeName1);
    const char* n1 = s1->c_str_safe();
    if (n1 && n1[0] && KofIsReadablePtr(n1, 1)) return n1;
    const MsvcString* s2 = (const MsvcString*)((const uint8_t*)gfxNode + off.offGfxNodeName2);
    const char* n2 = s2->c_str_safe();
    if (n2 && n2[0] && KofIsReadablePtr(n2, 1)) return n2;
    return "?";
}

// Checks whether this specific GfxNode's GFxMovieView actually defines _root.<eventName>
// Eliminates 100% of multi-node broadcast duplicates!
static bool GfxNodeHasEvent(void* gfxNode, const char* eventName) {
    const KofOffsets& off = KofGetOffsets();
    if (!KofIsReadablePtr(gfxNode, off.gfxNodeMinReadSize) || !eventName || !eventName[0]) return false;
    void* movie = *(void**)((const uint8_t*)gfxNode + off.offGfxNodeMovie);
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
    const KofOffsets& off = KofGetOffsets();
    uintptr_t singletonAddr = g_exeBase + off.rvaTranslatorSingleton;
    const uint8_t* singleton = (const uint8_t*)singletonAddr;
    if (!KofIsReadablePtr(singleton, 8) || singleton[4] == 0) return nullptr;

    const char* cleanKey = (key[0] == '@') ? (key + 1) : key;
    if (!cleanKey[0]) return nullptr;

    InterlockedIncrement(&g_inInternalTranslate);
    const char* res = nullptr;
    void* targetFn = (g_hookTranslator.installed && g_hookTranslator.trampoline)
        ? g_hookTranslator.trampoline
        : (void*)(g_exeBase + off.hookTranslator.rva);

    if (KofIsGlobalMatch()) {
        TranslatorOriginalFn_GM orig = (TranslatorOriginalFn_GM)targetFn;
        res = orig((void*)singletonAddr, nullptr, cleanKey);
    } else {
        TranslatorOriginalFn_SE orig = (TranslatorOriginalFn_SE)targetFn;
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
           strcmp(name, "exCharacterPoint") == 0 ||
           strcmp(name, "exFightRate") == 0;
}

// ============================================================================
// Detour Functions (Dual-Edition: Steam Edition 2013 + Global Match 2025)
// ============================================================================
static void ProcessGfxNodeInvokeEvent(void* thisNode, const char* eventName,
                                      const GFxValue* pArgs, uint32_t numArgs) {
    if (!eventName || !eventName[0]) return;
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

static void __fastcall Hook_GfxNode_InvokeEvent_SE(void* thisNode, void* edxDummy,
                                                   const char* eventName, const GFxValue* pArgs, uint32_t numArgs) {
    if (eventName && KofIsReadablePtr(eventName, 1)) {
        ProcessGfxNodeInvokeEvent(thisNode, eventName, pArgs, numArgs);
    }
    GfxNodeInvokeOriginalFn_SE orig = (GfxNodeInvokeOriginalFn_SE)g_hookGfxInvoke.trampoline;
    orig(thisNode, edxDummy, eventName, pArgs, numArgs);
}

static void __fastcall Hook_GfxNode_InvokeEvent_GM(void* thisNode, void* edxDummy,
                                                   const char* eventName, uint32_t eventNameLen,
                                                   const GFxValue* pArgs, uint32_t numArgs) {
    if (eventName && eventNameLen > 0 && eventNameLen < 128 && KofIsReadablePtr(eventName, eventNameLen)) {
        char evtBuf[128];
        memcpy(evtBuf, eventName, eventNameLen);
        evtBuf[eventNameLen] = '\0';
        ProcessGfxNodeInvokeEvent(thisNode, evtBuf, pArgs, numArgs);
    }
    GfxNodeInvokeOriginalFn_GM orig = (GfxNodeInvokeOriginalFn_GM)g_hookGfxInvoke.trampoline;
    orig(thisNode, edxDummy, eventName, eventNameLen, pArgs, numArgs);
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

static void ProcessTranslatorResult(const char* key, const char* result) {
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
}

static const char* __fastcall Hook_Translator_Translate_SE(const char* key, void* edxDummy, void* translatorSingleton) {
    TranslatorOriginalFn_SE orig = (TranslatorOriginalFn_SE)g_hookTranslator.trampoline;
    const char* result = orig(key, edxDummy, translatorSingleton);
    ProcessTranslatorResult(key, result);
    return result;
}

static const char* __fastcall Hook_Translator_Translate_GM(void* translatorSingleton, void* edxDummy, const char* key) {
    TranslatorOriginalFn_GM orig = (TranslatorOriginalFn_GM)g_hookTranslator.trampoline;
    const char* result = orig(translatorSingleton, edxDummy, key);
    ProcessTranslatorResult(key, result);
    return result;
}

static const char* __stdcall Hook_Translator_MovieCaption_SE(void* translatorSingleton, const char* fullPath) {
    MovieCaptionOriginalFn_SE orig = (MovieCaptionOriginalFn_SE)g_hookMovieCaption.trampoline;
    const char* result = orig(translatorSingleton, fullPath);

    if (fullPath && KofIsReadablePtr(fullPath, 1) && fullPath[0] &&
        result && KofIsReadablePtr(result, 1) && result[0]) {
        UiReaderOnMovieCaption(fullPath, result);
    }
    return result;
}

static MsvcString* __fastcall Hook_Translator_MovieCaption_GM(void* thisCaptionPlayer, void* edxDummy,
                                                              MsvcString* outStr, const char* mesKey) {
    MovieCaptionOriginalFn_GM orig = (MovieCaptionOriginalFn_GM)g_hookMovieCaption.trampoline;
    MsvcString* res = orig(thisCaptionPlayer, edxDummy, outStr, mesKey);

    if (outStr && KofIsReadablePtr(outStr, sizeof(MsvcString))) {
        const char* captionUtf8 = outStr->c_str_safe();
        if (captionUtf8 && KofIsReadablePtr(captionUtf8, 1) && captionUtf8[0]) {
            char fullPath[192] = {0};
            const char* key = (mesKey && KofIsReadablePtr(mesKey, 1)) ? mesKey : "";
            const MsvcString* prefixStr = (thisCaptionPlayer &&
                                           KofIsReadablePtr((const uint8_t*)thisCaptionPlayer + 0x18, sizeof(MsvcString)))
                                              ? (const MsvcString*)((const uint8_t*)thisCaptionPlayer + 0x18)
                                              : nullptr;
            const char* prefix = prefixStr ? prefixStr->c_str_safe() : "";
            if (prefix && prefix[0] && KofIsReadablePtr(prefix, 1)) {
                _snprintf(fullPath, sizeof(fullPath) - 1, "%s%s", prefix, key);
            } else {
                _snprintf(fullPath, sizeof(fullPath) - 1, "%s", key);
            }
            fullPath[sizeof(fullPath) - 1] = '\0';
            if (fullPath[0]) {
                UiReaderOnMovieCaption(fullPath, captionUtf8);
            }
        }
    }
    return res;
}

static void ProcessMissionTextResult(MsvcString* outStr) {
    if (outStr && KofIsReadablePtr(outStr, sizeof(MsvcString))) {
        const char* txt = outStr->c_str_safe();
        if (txt && txt[0] && KofIsReadablePtr(txt, 1)) {
            UiReaderOnBattleMissionText(txt);
        }
    }
}

static MsvcString* __cdecl Hook_BuildActiveMissionText_SE(MsvcString* outStr) {
    BuildMissionTextOriginalFn_SE orig = (BuildMissionTextOriginalFn_SE)g_hookMissionText.trampoline;
    MsvcString* res = orig(outStr);
    ProcessMissionTextResult(outStr);
    return res;
}

static MsvcString* __fastcall Hook_BuildActiveMissionText_GM(MsvcString* outStr, void* edxDummy) {
    BuildMissionTextOriginalFn_GM orig = (BuildMissionTextOriginalFn_GM)g_hookMissionText.trampoline;
    MsvcString* res = orig(outStr, edxDummy);
    ProcessMissionTextResult(outStr);
    return res;
}

// ============================================================================
// Hook 6: Avatar::PostCombatEvent (__thiscall, ret 4 in both SE & GM)
// Captures real-time Blocks (crouch/stand/air/Guard Crush) and Hits (low/mid/high/air/throw/counter) for P1 & P2
// ============================================================================
typedef void (__thiscall *AvatarPostEventFn)(void* pAvatar, uint32_t eventId);

static void __fastcall Hook_AvatarPostEvent(void* pAvatar, void* /*edx*/, uint32_t eventId) {
    CombatRadarOnCombatEvent(pAvatar, eventId);
    AvatarPostEventFn orig = (AvatarPostEventFn)g_hookAvatarPostEvent.trampoline;
    if (orig) orig(pAvatar, eventId);
}

// ============================================================================
// Hook 7: MissileController::OnRectUpdate (__thiscall, ret 12 in both SE & GM)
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
//   Open  (__stdcall ret 12 in both SE & GM): builds "video/<name>.wmv" & creates WmvPlayer
//   Play  (__thiscall ret 0 in both SE & GM): IMediaControl::Run
//   Close (SE: __stdcall ret 4, GM: __thiscall ret 0): ~WmvPlayer -> IMediaControl::Stop
// ============================================================================
typedef void* (__stdcall  *WmvOpenFn)(void* outSharedPtr, const MsvcString* movieName, void* arg2);
typedef void  (__thiscall *WmvPlayFn)(void* pPlayer);
typedef void  (__stdcall  *WmvCloseFn_SE)(void* pPlayer);
typedef void  (__thiscall *WmvCloseFn_GM)(void* pPlayer);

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

static void __stdcall Hook_WmvClose_SE(void* pPlayer) {
    AudioDescOnMovieClose(pPlayer);
    WmvCloseFn_SE orig = (WmvCloseFn_SE)g_hookWmvClose.trampoline;
    if (orig) orig(pPlayer);
}

static void __fastcall Hook_WmvClose_GM(void* pPlayer, void* /*edx*/) {
    AudioDescOnMovieClose(pPlayer);
    WmvCloseFn_GM orig = (WmvCloseFn_GM)g_hookWmvClose.trampoline;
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

    const KofOffsets& off = KofGetOffsets();
    if (!KofIsStaticInitialized(g_exeBase, off.rvaGameDataInitFlag)) return false;

    uintptr_t slotBase = g_exeBase + off.rvaPlayerSlotBase + (uintptr_t)(pid & 1) * off.stridePlayerSlot;
    if (!KofIsReadablePtr((const void*)slotBase, off.offSlotTeamCount + 4u)) return false;

    uint32_t cnt = *(const uint32_t*)(slotBase + off.offSlotTeamCount);
    if (cnt == 0 || cnt > 3u) return false;

    uintptr_t teamArr = slotBase + off.offSlotTeamArray;
    int valid = 0;
    for (uint32_t s = 0; s < cnt; ++s) {
        int16_t cid = *(const int16_t*)(teamArr + s * off.strideSlotTeamChar);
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
    KofEdition ed = KofDetectEdition(g_exeBase);
    LogInfo("Installing Phase 2-7 hooks into %s (ImageBase=0x%08X)...",
            KofGetEditionName(), (unsigned)g_exeBase);
    if (ed == KOF_EDITION_UNKNOWN) {
        LogInfo("WARNING: Unrecognized KOF XIII executable! Skipping unsafe hook installation.");
        return false;
    }

    const KofOffsets& off = KofGetOffsets();
    const bool isGM = (ed == KOF_EDITION_GLOBAL_MATCH);

    bool ok1  = HookInstall(&g_hookGfxInvoke, g_exeBase + off.hookGfxNodeInvoke.rva,
                            isGM ? (void*)&Hook_GfxNode_InvokeEvent_GM : (void*)&Hook_GfxNode_InvokeEvent_SE,
                            off.hookGfxNodeInvoke.sig, off.hookGfxNodeInvoke.sigLen);
    bool ok2  = HookInstall(&g_hookExtInterface, g_exeBase + off.hookExtInterface.rva,
                            (void*)&Hook_ExternalInterface_Callback,
                            off.hookExtInterface.sig, off.hookExtInterface.sigLen);
    bool ok3  = HookInstall(&g_hookTranslator, g_exeBase + off.hookTranslator.rva,
                            isGM ? (void*)&Hook_Translator_Translate_GM : (void*)&Hook_Translator_Translate_SE,
                            off.hookTranslator.sig, off.hookTranslator.sigLen);
    bool ok4  = HookInstall(&g_hookMovieCaption, g_exeBase + off.hookMovieCaption.rva,
                            isGM ? (void*)&Hook_Translator_MovieCaption_GM : (void*)&Hook_Translator_MovieCaption_SE,
                            off.hookMovieCaption.sig, off.hookMovieCaption.sigLen);
    bool ok5  = HookInstall(&g_hookMissionText, g_exeBase + off.hookBuildMissionText.rva,
                            isGM ? (void*)&Hook_BuildActiveMissionText_GM : (void*)&Hook_BuildActiveMissionText_SE,
                            off.hookBuildMissionText.sig, off.hookBuildMissionText.sigLen);
    bool ok6  = HookInstall(&g_hookAvatarPostEvent, g_exeBase + off.hookAvatarPostEvent.rva,
                            (void*)&Hook_AvatarPostEvent,
                            off.hookAvatarPostEvent.sig, off.hookAvatarPostEvent.sigLen);
    bool ok7  = HookInstall(&g_hookMissileUpdate, g_exeBase + off.hookMissileUpdate.rva,
                            (void*)&Hook_MissileUpdate,
                            off.hookMissileUpdate.sig, off.hookMissileUpdate.sigLen);
    bool ok8  = HookInstall(&g_hookWmvOpen, g_exeBase + off.hookWmvOpen.rva,
                            (void*)&Hook_WmvOpen,
                            off.hookWmvOpen.sig, off.hookWmvOpen.sigLen);
    bool ok9  = HookInstall(&g_hookWmvPlay, g_exeBase + off.hookWmvPlay.rva,
                            (void*)&Hook_WmvPlay,
                            off.hookWmvPlay.sig, off.hookWmvPlay.sigLen);
    bool ok10 = HookInstall(&g_hookWmvClose, g_exeBase + off.hookWmvClose.rva,
                            isGM ? (void*)&Hook_WmvClose_GM : (void*)&Hook_WmvClose_SE,
                            off.hookWmvClose.sig, off.hookWmvClose.sigLen);
    bool ok11 = HookInstall(&g_hookSetExtRetVal, g_exeBase + off.hookSetExtRetVal.rva,
                            (void*)&Hook_SetExternalInterfaceRetVal,
                            off.hookSetExtRetVal.sig, off.hookSetExtRetVal.sigLen);

    LogInfo("Hook summary (%s): GfxNode=%d, ExternalInterface=%d, Translator=%d, MovieCaption=%d, MissionText=%d, CombatEvent=%d, Missile=%d, WmvOpen=%d, WmvPlay=%d, WmvClose=%d, SetExtRetVal=%d",
            isGM ? "GlobalMatch" : "Steam2013",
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
        if (shift) {
            g_config.battleAnnouncements = !g_config.battleAnnouncements;
            SaveBattleAnnouncementsConfig();
            LogInfo("Hotkey Shift+F6: BattleAnnouncements = %d", g_config.battleAnnouncements ? 1 : 0);
            SpeechSpeakUtf8(T(g_config.battleAnnouncements ? STR_HK_BANNERS_ON : STR_HK_BANNERS_OFF), true);
        } else {
            UiReaderSpeakCurrentContext();
        }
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
