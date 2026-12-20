#include "phase7_screens.h"
#include "i18n.h"
#include "profile_icons.h"
#include "combat_radar.h"
#include "kof_hooks.h"
#include "speech.h"
#include "logger.h"
#include "config.h"
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

namespace {

static bool StrContainsNoCase(const char* haystack, const char* needle) {
    if (!haystack || !needle || !needle[0]) return false;
    size_t nlen = strlen(needle);
    for (const char* p = haystack; *p; ++p) {
        if (_strnicmp(p, needle, nlen) == 0) return true;
    }
    return false;
}

static int GfxInt(const GFxValue* pArgs, uint32_t numArgs, uint32_t idx, int defVal = 0) {
    if (!pArgs || idx >= numArgs) return defVal;
    uint32_t t = pArgs[idx].type & 0x1F;
    if (t == 3) return (int)(pArgs[idx].nValue >= 0 ? (pArgs[idx].nValue + 0.5) : (pArgs[idx].nValue - 0.5));
    if (t == 2) return pArgs[idx].bValue ? 1 : 0;
    return defVal;
}

static bool GfxBool(const GFxValue* pArgs, uint32_t numArgs, uint32_t idx, bool defVal = false) {
    if (!pArgs || idx >= numArgs) return defVal;
    uint32_t t = pArgs[idx].type & 0x1F;
    if (t == 2) return pArgs[idx].bValue;
    if (t == 3) return pArgs[idx].nValue != 0.0;
    return defVal;
}

static const char* GfxStr(const GFxValue* pArgs, uint32_t numArgs, uint32_t idx, char* scratch, size_t scratchSize) {
    if (!scratch || scratchSize == 0) return "";
    scratch[0] = '\0';
    if (!pArgs || idx >= numArgs) return scratch;
    uint32_t t = pArgs[idx].type & 0x1F;
    if (t == 4 && pArgs[idx].pString && KofIsReadablePtr(pArgs[idx].pString, 1)) {
        KofResolveText(pArgs[idx].pString, scratch, scratchSize);
    } else if (t == 5 && pArgs[idx].pStringW && KofIsReadablePtr(pArgs[idx].pStringW, 2)) {
        char u8[384] = {0};
        WideCharToMultiByte(CP_UTF8, 0, pArgs[idx].pStringW, -1, u8, sizeof(u8) - 1, nullptr, nullptr);
        KofResolveText(u8, scratch, scratchSize);
    }
    return scratch;
}

static int ParseIntSimple(const char* s, int defVal) {
    if (!s) return defVal;
    while (*s == ' ' || *s == '\t') ++s;
    bool neg = false;
    if (*s == '-') { neg = true; ++s; }
    else if (*s == '+') { ++s; }
    if (*s < '0' || *s > '9') return defVal;
    int val = 0;
    while (*s >= '0' && *s <= '9') {
        val = val * 10 + (*s - '0');
        ++s;
    }
    return neg ? -val : val;
}

static int RetInt(const GFxValue* pRet, int defVal = 0, const char* retStrUtf8 = nullptr) {
    if (pRet) {
        uint32_t t = pRet->type & 0x1F;
        if (t == 3) return (int)(pRet->nValue >= 0 ? (pRet->nValue + 0.5) : (pRet->nValue - 0.5));
        if (t == 2) return pRet->bValue ? 1 : 0;
        if (t == 4 && pRet->pString && KofIsReadablePtr(pRet->pString, 1)) {
            return ParseIntSimple(pRet->pString, defVal);
        }
    }
    if (retStrUtf8 && retStrUtf8[0]) {
        return ParseIntSimple(retStrUtf8, defVal);
    }
    return defVal;
}

static bool RetBool(const GFxValue* pRet, bool defVal = false) {
    if (!pRet) return defVal;
    uint32_t t = pRet->type & 0x1F;
    if (t == 2) return pRet->bValue;
    if (t == 3) return pRet->nValue != 0.0;
    return defVal;
}

// Canonical character names by KOF XIII internal ID (0x00 .. 0x25)
static const char* CharNameById(int cid) {
    if (cid == 25) return T(STR_CHAR_SAIKI_BOSS);
    if (cid == 30) return T(STR_CHAR_IORI_EX);
    if (cid == 35) return T(STR_CHAR_KYO_NESTS);
    if (cid == 36) return T(STR_CHAR_MR_KARATE);
    static const char* const kNames[38] = {
        "Elisabeth", "Duo Lon", "Shen Woo", "Kyo", "Benimaru", "Daimon",
        "Iori", "Mature", "Vice", "Terry", "Andy", "Joe",
        "Athena", "Kensou", "Chin", "Kim", "Hwa Jai", "Raiden",
        "Ryo", "Robert", "Takuma", "Ralf", "Clark", "Leona",
        "Ash", nullptr, "Dark Ash", "Mai", "King", "Yuri",
        nullptr, "Billy Kane", "K'", "Kula", "Maxima", nullptr,
        nullptr, "Saiki"
    };
    if (cid >= 0 && cid < 38 && kNames[cid]) return kNames[cid];
    return T(STR_CHAR_GENERIC);
}

// ============================================================================
// Active Context Summary (for F6 repeat on Phase 7 screens)
// ============================================================================
static char g_p7LastSummary[1024] = {0};
static bool g_p7Active = false;

static void SetPhase7Summary(const char* txt) {
    if (!txt) return;
    strncpy(g_p7LastSummary, txt, sizeof(g_p7LastSummary) - 1);
    g_p7LastSummary[sizeof(g_p7LastSummary) - 1] = '\0';
    g_p7Active = true;
}

// ============================================================================
// 1. Customize Character Select (3x12 grid: Color Editor & Character Records)
// ============================================================================
static char g_custGrid[4][16][48];
static bool g_custGridEx[4][16];
static bool g_custCharSelOpen = false;
static int  g_custCurRow = 0;
static int  g_custCurCol = 0;

static void FormatCustGridName(int row, int col, char* out, size_t outSize) {
    if (row < 0 || row >= 4 || col < 0 || col >= 16) { out[0] = '\0'; return; }
    const char* raw = g_custGrid[row][col];
    if (!raw[0]) {
        _snprintf(out, outSize - 1, "%s", T(STR_EMPTY_SLOT));
    } else if (_stricmp(raw, "IORI") == 0 && (g_custGridEx[row][col] || (row == 2 && col == 9))) {
        _snprintf(out, outSize - 1, "%s", T(STR_CHAR_IORI_EX));
    } else if (_stricmp(raw, "KYO") == 0 && (row == 2 && col == 10)) {
        _snprintf(out, outSize - 1, "%s", T(STR_CHAR_KYO_NESTS));
    } else if (_stricmp(raw, "Mr.KARATE") == 0) {
        _snprintf(out, outSize - 1, "%s", T(STR_CHAR_MR_KARATE));
    } else {
        _snprintf(out, outSize - 1, "%s", raw);
    }
    out[outSize - 1] = '\0';
}

static bool HandleCustomizeCharSelect(const char* eventName, const GFxValue* pArgs, uint32_t numArgs) {
    if (strcmp(eventName, "eventItemSetting") == 0) {
        int r = GfxInt(pArgs, numArgs, 0, -1);
        int c = GfxInt(pArgs, numArgs, 1, -1);
        if (r >= 0 && r < 4 && c >= 0 && c < 16) {
            char nm[48];
            GfxStr(pArgs, numArgs, 2, nm, sizeof(nm));
            strncpy(g_custGrid[r][c], nm, sizeof(g_custGrid[r][c]) - 1);
            g_custGrid[r][c][sizeof(g_custGrid[r][c]) - 1] = '\0';
            g_custGridEx[r][c] = GfxBool(pArgs, numArgs, 3, false);
        }
        return true;
    }
    if (strcmp(eventName, "eventMenuOpen") == 0) {
        LogSetScene("customize_char_select");
        g_custCharSelOpen = true;
        char nm[64], msg[160];
        FormatCustGridName(g_custCurRow, g_custCurCol, nm, sizeof(nm));
        _snprintf(msg, sizeof(msg) - 1, T(STR_P7_CHARSEL_FMT), nm);
        msg[sizeof(msg) - 1] = '\0';
        SetPhase7Summary(msg);
        SpeechSpeakUtf8(msg, true);
        return true;
    }
    if (strcmp(eventName, "eventItemSelect") == 0) {
        int r = GfxInt(pArgs, numArgs, 0, 0);
        int c = GfxInt(pArgs, numArgs, 1, 0);
        g_custCurRow = r;
        g_custCurCol = c;
        if (g_custCharSelOpen) {
            char nm[64];
            FormatCustGridName(r, c, nm, sizeof(nm));
            SetPhase7Summary(nm);
            SpeechSpeakUtf8(nm, true);
        }
        return true;
    }
    if (strcmp(eventName, "eventMenuClose") == 0 || strcmp(eventName, "exitScene") == 0) {
        g_custCharSelOpen = false;
        return true;
    }
    return true;
}

// ============================================================================
// 2. Color Editor (customize.lua)
// ============================================================================
struct CustColorPanel {
    int  r, g, b;
    bool valid;
    bool isNew;
};
static constexpr int kMaxCustPages  = 16;
static constexpr int kMaxCustPanels = 64;
static CustColorPanel g_custPanels[kMaxCustPages][kMaxCustPanels];
static int            g_custPanelCount[kMaxCustPages];
static CustColorPanel g_custStaging[kMaxCustPanels];
static int            g_custStagingCount = 0;
static CustColorPanel g_custPageRgb[kMaxCustPages];
static int            g_custPageCount = 0;
static int            g_custCurPage   = 0;
static char           g_custTitle[96] = {0};
static bool           g_custPendingColorSelect = false;
static int            g_custPendingSelectIdx   = 0;
static DWORD          g_custPendingSelectTick  = 0;

static void CommitCustomizeStagingToPage(int pg) {
    if (g_custStagingCount <= 0 || pg < 0 || pg >= kMaxCustPages) return;
    int cnt = (g_custStagingCount > kMaxCustPanels) ? kMaxCustPanels : g_custStagingCount;
    for (int i = 0; i < cnt; ++i) {
        g_custPanels[pg][i] = g_custStaging[i];
    }
    g_custPanelCount[pg] = cnt;
    g_custStagingCount = 0;
}

static void DecodeRgbArgs(const GFxValue* pArgs, uint32_t numArgs, uint32_t startIdx, int* outR, int* outG, int* outB, bool* outValid) {
    *outR = 128; *outG = 128; *outB = 128; *outValid = false;
    if (!pArgs || startIdx >= numArgs) return;
    // Two possible patterns in Scaleform ColorTransform:
    //   (a) three separate ints (R, G, B) in [0..255]
    //   (b) single packed 0xRRGGBB integer (> 255)
    if (startIdx + 2 < numArgs &&
        (pArgs[startIdx].type & 0x1F) == 3 &&
        (pArgs[startIdx + 1].type & 0x1F) == 3 &&
        (pArgs[startIdx + 2].type & 0x1F) == 3) {
        int a = GfxInt(pArgs, numArgs, startIdx, -1);
        int b = GfxInt(pArgs, numArgs, startIdx + 1, -1);
        int c = GfxInt(pArgs, numArgs, startIdx + 2, -1);
        if (a >= 0 && a <= 255 && b >= 0 && b <= 255 && c >= 0 && c <= 255) {
            *outR = a; *outG = b; *outB = c; *outValid = true;
            return;
        }
    }
    int packed = GfxInt(pArgs, numArgs, startIdx, -1);
    if (packed >= 0) {
        *outR = (packed >> 16) & 0xFF;
        *outG = (packed >> 8)  & 0xFF;
        *outB = packed & 0xFF;
        *outValid = true;
    }
}

static bool HandleCustomizeEditor(const char* eventName, const GFxValue* pArgs, uint32_t numArgs) {
    if (strcmp(eventName, "eventCustomizeMenuOpen") == 0) {
        LogSetScene("customize_editor");
        g_custCharSelOpen = false;
        g_custCurPage = 0;
        g_custPendingColorSelect = false;
        CommitCustomizeStagingToPage(0);
        char title[96];
        GfxStr(pArgs, numArgs, 0, title, sizeof(title));
        strncpy(g_custTitle, title[0] ? title : T(STR_P7_COLOR_EDITOR), sizeof(g_custTitle) - 1);
        g_custTitle[sizeof(g_custTitle) - 1] = '\0';
        char msg[256];
        if (g_custPageCount > 0 && g_custPageRgb[0].valid) {
            char cname[64];
            DescribeRgbColorEs(g_custPageRgb[0].r, g_custPageRgb[0].g, g_custPageRgb[0].b, cname, sizeof(cname));
            _snprintf(msg, sizeof(msg) - 1, T(STR_P7_ZONE1_COL_FMT), g_custTitle, g_custPageCount, cname);
        } else if (g_custPageCount > 0) {
            _snprintf(msg, sizeof(msg) - 1, T(STR_P7_ZONE1_FMT), g_custTitle, g_custPageCount);
        } else {
            _snprintf(msg, sizeof(msg) - 1, "%s.", g_custTitle);
        }
        msg[sizeof(msg) - 1] = '\0';
        SetPhase7Summary(msg);
        SpeechSpeakUtf8(msg, true);
        return true;
    }
    if (strcmp(eventName, "eventCustomizeMenuAddPage") == 0) {
        if (g_custPageCount == 0) {
            g_custCurPage = 0;
            g_custStagingCount = 0;
        }
        if (g_custPageCount < kMaxCustPages) {
            int r = 0, g = 0, b = 0; bool valid = false;
            DecodeRgbArgs(pArgs, numArgs, 0, &r, &g, &b, &valid);
            g_custPageRgb[g_custPageCount] = { r, g, b, valid, false };
            g_custPanelCount[g_custPageCount] = 0;
            g_custPageCount++;
        }
        return true;
    }
    if (strcmp(eventName, "eventCustomizeMenuAddColorPanel") == 0) {
        // Live verified: KOF XIII fires all 15 AddColorPanel calls BEFORE Open / PageMove(pg)!
        // Buffer into staging and commit when Open or PageMove(pg) identifies the destination page.
        if (g_custStagingCount < kMaxCustPanels) {
            int r = 0, g = 0, b = 0; bool valid = false;
            if (numArgs >= 4 && (pArgs[0].type & 0x1F) == 3 && (pArgs[1].type & 0x1F) == 3 &&
                (pArgs[2].type & 0x1F) == 3 && (pArgs[3].type & 0x1F) == 3) {
                DecodeRgbArgs(pArgs, numArgs, 1, &r, &g, &b, &valid);
            } else {
                DecodeRgbArgs(pArgs, numArgs, 0, &r, &g, &b, &valid);
            }
            bool isNew = false;
            for (uint32_t k = 0; k < numArgs; ++k) {
                if ((pArgs[k].type & 0x1F) == 2 && pArgs[k].bValue) isNew = true;
            }
            g_custStaging[g_custStagingCount++] = { r, g, b, valid, isNew };
        }
        return true;
    }
    if (strcmp(eventName, "eventCustomizeMenuPageMove") == 0) {
        int pg = GfxInt(pArgs, numArgs, 0, g_custCurPage);
        if (pg >= 0 && pg < kMaxCustPages) {
            g_custCurPage = pg;
            CommitCustomizeStagingToPage(pg);
        }
        g_custPendingColorSelect = false;
        char msg[192];
        if (g_custPageCount > 0 && g_custPageRgb[g_custCurPage].valid) {
            char cname[64];
            DescribeRgbColorEs(g_custPageRgb[g_custCurPage].r, g_custPageRgb[g_custCurPage].g, g_custPageRgb[g_custCurPage].b, cname, sizeof(cname));
            _snprintf(msg, sizeof(msg) - 1, T(STR_P7_ZONE_COL_FMT), g_custCurPage + 1, g_custPageCount, cname);
        } else if (g_custPageCount > 0) {
            _snprintf(msg, sizeof(msg) - 1, T(STR_P7_ZONE_OF_FMT), g_custCurPage + 1, g_custPageCount);
        } else {
            _snprintf(msg, sizeof(msg) - 1, T(STR_P7_ZONE_FMT), g_custCurPage + 1);
        }
        msg[sizeof(msg) - 1] = '\0';
        SetPhase7Summary(msg);
        SpeechSpeakUtf8(msg, true);
        return true;
    }
    if (strcmp(eventName, "eventCustomizeMenuSetTabColor") == 0) {
        // Live signature: eventCustomizeMenuSetTabColor(tabIdx, r, g, b)
        int tab = GfxInt(pArgs, numArgs, 0, g_custCurPage);
        int r = 0, g = 0, b = 0; bool valid = false;
        DecodeRgbArgs(pArgs, numArgs, 1, &r, &g, &b, &valid);
        if (valid && tab >= 0 && tab < kMaxCustPages) {
            g_custPageRgb[tab] = { r, g, b, true, false };
            if (g_custPendingColorSelect) {
                int idx = g_custPendingSelectIdx;
                g_custPendingColorSelect = false;
                if (idx >= 0 && idx < kMaxCustPanels) {
                    g_custPanels[tab][idx] = { r, g, b, true, false };
                }
                char cname[64], msg[192];
                DescribeRgbColorEs(r, g, b, cname, sizeof(cname));
                int pcnt = g_custPanelCount[tab];
                if (pcnt > 0) _snprintf(msg, sizeof(msg) - 1, T(STR_P7_COL_OF_NAMED_FMT), idx + 1, pcnt, cname, "");
                else          _snprintf(msg, sizeof(msg) - 1, T(STR_P7_COL_NAMED_FMT), idx + 1, cname);
                msg[sizeof(msg) - 1] = '\0';
                SetPhase7Summary(msg);
                SpeechSpeakUtf8(msg, true);
            }
        }
        return true;
    }
    if (strcmp(eventName, "eventCustomizeMenuItemSelect") == 0) {
        int idx = GfxInt(pArgs, numArgs, 0, 0);
        int pcnt = (g_custCurPage >= 0 && g_custCurPage < kMaxCustPages) ? g_custPanelCount[g_custCurPage] : 0;
        if (idx >= 0 && idx < pcnt && g_custPanels[g_custCurPage][idx].valid) {
            g_custPendingColorSelect = false;
            const CustColorPanel& cp = g_custPanels[g_custCurPage][idx];
            char cname[64], msg[192];
            DescribeRgbColorEs(cp.r, cp.g, cp.b, cname, sizeof(cname));
            _snprintf(msg, sizeof(msg) - 1, T(STR_P7_COL_OF_NAMED_FMT),
                      idx + 1, pcnt, cname, cp.isNew ? T(STR_NEW_SUFFIX) : "");
            msg[sizeof(msg) - 1] = '\0';
            SetPhase7Summary(msg);
            SpeechSpeakUtf8(msg, true);
        } else {
            // Wait up to 45ms for eventCustomizeMenuSetTabColor(tab, r, g, b) on the same frame!
            g_custPendingColorSelect = true;
            g_custPendingSelectIdx   = idx;
            g_custPendingSelectTick  = GetTickCount();
        }
        return true;
    }
    if (strcmp(eventName, "eventCustomizeMenuDecision") == 0) {
        g_custPendingColorSelect = false;
        SpeechSpeakUtf8(T(STR_P7_COL_APPLIED), true);
        return true;
    }
    if (strcmp(eventName, "eventCustomizeMenuRefashion") == 0) {
        g_custPendingColorSelect = false;
        SpeechSpeakUtf8(T(STR_P7_COL_RESET), true);
        return true;
    }
    if (strcmp(eventName, "eventCustomizeMenuClose") == 0) {
        g_custPageCount = 0;
        g_custCurPage   = 0;
        g_custStagingCount = 0;
        g_custPendingColorSelect = false;
        memset(g_custPanelCount, 0, sizeof(g_custPanelCount));
        memset(g_custPageRgb, 0, sizeof(g_custPageRgb));
        return true;
    }
    return true;
}

// ============================================================================
// 3. Profile Icons (profile_icon.lua — All 183 visually verified icons!)
// ============================================================================
static int  g_iconTotalCount = kProfileIconCount;
static bool g_iconUnlocked[kProfileIconCount];
static bool g_iconUnlockedKnown[kProfileIconCount];
static int  g_iconOwnerId    = -1;
static int  g_iconOpenRate   = -1;
static bool g_iconRateSpoken = false;

static void SpeakProfileIcon(int iconId, bool interrupt) {
    char msg[256];
    int total = (g_iconTotalCount > 0) ? g_iconTotalCount : kProfileIconCount;
    bool known = (iconId >= 0 && iconId < kProfileIconCount) && g_iconUnlockedKnown[iconId];
    bool unlocked = (!known) ? true : g_iconUnlocked[iconId];
    bool equipped = (iconId >= 0 && iconId == g_iconOwnerId);

    if (!unlocked) {
        _snprintf(msg, sizeof(msg) - 1, T(STR_P7_ICON_LOCKED_FMT), iconId + 1, total);
    } else {
        const char* name = ProfileIconGetName(iconId);
        if (name) {
            _snprintf(msg, sizeof(msg) - 1, T(STR_P7_ICON_NAMED_FMT),
                      iconId + 1, total, name, equipped ? T(STR_EQUIPPED_SUFFIX) : "");
        } else {
            _snprintf(msg, sizeof(msg) - 1, T(STR_P7_ICON_NUM_FMT),
                      iconId + 1, total, equipped ? T(STR_EQUIPPED_SUFFIX) : "");
        }
    }
    msg[sizeof(msg) - 1] = '\0';
    SetPhase7Summary(msg);
    SpeechSpeakUtf8(msg, interrupt);
}

static bool HandleProfileIcon(const char* eventName, const GFxValue* pArgs, uint32_t numArgs) {
    if (strcmp(eventName, "eventSetIconCount") == 0) {
        int cnt = GfxInt(pArgs, numArgs, 0, kProfileIconCount);
        if (cnt > 0 && cnt <= kProfileIconCount) g_iconTotalCount = cnt;
        return true;
    }
    if (strcmp(eventName, "eventOpenProfileIconMenu") == 0) {
        LogSetScene("profile_icon");
        g_iconRateSpoken = false;
        char hdr[256];
        const char* ownerName = ProfileIconGetName(g_iconOwnerId);
        if (g_iconOpenRate >= 0 && ownerName) {
            _snprintf(hdr, sizeof(hdr) - 1, T(STR_P7_ICON_HDR_RATE_CUR_FMT),
                      g_iconOpenRate, ownerName);
            g_iconRateSpoken = true;
        } else if (g_iconOpenRate >= 0) {
            _snprintf(hdr, sizeof(hdr) - 1, T(STR_P7_ICON_HDR_RATE_FMT), g_iconOpenRate);
            g_iconRateSpoken = true;
        } else {
            _snprintf(hdr, sizeof(hdr) - 1, "%s", T(STR_P7_ICON_HDR));
        }
        hdr[sizeof(hdr) - 1] = '\0';
        SetPhase7Summary(hdr);
        SpeechSpeakUtf8(hdr, true);
        return true;
    }
    if (strcmp(eventName, "eventIconItemSelect") == 0) {
        int id = GfxInt(pArgs, numArgs, 0, 0);
        SpeakProfileIcon(id, true);
        return true;
    }
    if (strcmp(eventName, "eventProfileMainAnimation") == 0) {
        char anim[32];
        GfxStr(pArgs, numArgs, 0, anim, sizeof(anim));
        if (_stricmp(anim, "IN") == 0 && !g_iconRateSpoken && g_iconOpenRate >= 0) {
            g_iconRateSpoken = true;
            char msg[192];
            const char* ownerName = ProfileIconGetName(g_iconOwnerId);
            if (ownerName) {
                _snprintf(msg, sizeof(msg) - 1, T(STR_P7_ICON_RATE_CUR_FMT), g_iconOpenRate, ownerName);
            } else {
                _snprintf(msg, sizeof(msg) - 1, T(STR_P7_ICON_RATE_FMT), g_iconOpenRate);
            }
            msg[sizeof(msg) - 1] = '\0';
            SpeechSpeakUtf8(msg, false);
        }
        return true;
    }
    return true;
}

// ============================================================================
// 4. Profile Message (profile_message.lua — C_MESSAGE999 & C_MESSAGE04..021)
// ============================================================================
static int   g_profMsgOwnerId   = -1;
static int   g_profMsgPendingId = -1;
static DWORD g_profMsgSetTick   = 0;
static bool  g_profMsgPending   = false;

static void FormatProfileMessageText(int msgId, char* out, size_t outSize) {
    char key[32];
    if (msgId <= 0) {
        strcpy(key, "C_MESSAGE999");
    } else {
        // Live verified: C_MESSAGE01..03 are Customize menu prompts; profile messages start at C_MESSAGE04 (id=1 -> 04 .. id=18 -> 021, 19 total)
        _snprintf(key, sizeof(key) - 1, "C_MESSAGE0%d", msgId + 3);
        key[sizeof(key) - 1] = '\0';
    }
    const char* tr = KofTranslateKey(key);
    if (!tr || !tr[0]) {
        _snprintf(key, sizeof(key) - 1, "C_MESSAGE%02d", msgId + 3);
        key[sizeof(key) - 1] = '\0';
        tr = KofTranslateKey(key);
    }
    char clean[256] = {0};
    if (tr && tr[0]) {
        KofCleanText(tr, clean, sizeof(clean));
    }
    bool equipped = (msgId >= 0 && msgId == g_profMsgOwnerId);
    if (clean[0]) {
        _snprintf(out, outSize - 1, T(STR_P7_MSG_NAMED_FMT), msgId + 1, clean, equipped ? T(STR_EQUIPPED_SUFFIX) : "");
    } else {
        _snprintf(out, outSize - 1, T(STR_P7_MSG_NUM_FMT), msgId + 1, equipped ? T(STR_EQUIPPED_SUFFIX) : "");
    }
    out[outSize - 1] = '\0';
}

static bool HandleProfileMessage(const char* eventName, const GFxValue* pArgs, uint32_t numArgs) {
    if (strcmp(eventName, "eventOpenProfileMessageMenu") == 0) {
        LogSetScene("profile_message");
        g_profMsgPending = false;
        char hdr[256];
        if (g_profMsgOwnerId >= 0) {
            char cur[192];
            FormatProfileMessageText(g_profMsgOwnerId, cur, sizeof(cur));
            _snprintf(hdr, sizeof(hdr) - 1, T(STR_P7_MSG_HDR_CUR_FMT), cur);
        } else {
            _snprintf(hdr, sizeof(hdr) - 1, "%s", T(STR_P7_MSG_HDR));
        }
        hdr[sizeof(hdr) - 1] = '\0';
        SetPhase7Summary(hdr);
        SpeechSpeakUtf8(hdr, true);
        return true;
    }
    if (strcmp(eventName, "eventMessageItemSelect") == 0) {
        int id = GfxInt(pArgs, numArgs, 0, 0);
        // Debounce 55ms so fast page-wrap sweeps (1..18 in 8ms) only speak the final settled message!
        g_profMsgPendingId = id;
        g_profMsgSetTick   = GetTickCount();
        g_profMsgPending   = true;
        return true;
    }
    if (strcmp(eventName, "eventProfileMainAnimation") == 0) {
        char anim[32];
        GfxStr(pArgs, numArgs, 0, anim, sizeof(anim));
        if (_stricmp(anim, "OUT") == 0) {
            g_profMsgPending = false;
        }
        return true;
    }
    return true;
}

// ============================================================================
// 5. Player Data & Character Records (captured via Hook 11 SetExtRetVal!)
// ============================================================================
struct PlayerRecordCache {
    bool   pendingSpeak;
    DWORD  openTick;
    int    playTimeSec;
    char   playTimeStr[64];
    int    hiScore;
    int    timeAttackMs;
    char   timeAttackStr[64];
    int    bestSurvival;
    int    trialCompRate;
    int    galleryRate;
    int    skillLevel;
    int    rankWin;
    int    rankLose;
    int    maxStreak;
    int    completeRate;
    int    playerWin;
    int    playerLose;
    bool   hasPlayTime, hasHiScore, hasTA, hasSurv, hasTrial, hasGal, hasRank, hasPlayerMatch;
};
static PlayerRecordCache g_prec = {};

struct CharRecordCache {
    bool   pendingSpeak;
    DWORD  openTick;
    int    charId;
    int    offlineUses;
    int    timeAttackMs;
    char   timeAttackStr[64];
    int    survival;
    int    trialRate;
    int    onlineBattles;
    int    onlineKo;
    int    onlinePerfect;
    int    superFinish;
    int    neoMaxFinish;
};
static CharRecordCache g_crec = {};

static bool IsValidTimeAttackInt(int val) {
    // Live verified: KOF XIII uses 6,000,000 (100,000s / 99:59:59 sentinel) when no Time Attack record exists!
    return val > 0 && val < 3599999;
}

static void FormatTimeTenths(int val, char* out, size_t outSize) {
    if (!IsValidTimeAttackInt(val)) {
        _snprintf(out, outSize - 1, "%s", T(STR_NO_RECORD));
        out[outSize - 1] = '\0';
        return;
    }
    // If large (> 60000), likely milliseconds; else frames (60fps)
    int totalSec = (val > 60000) ? (val / 1000) : (val / 60);
    int mins = totalSec / 60;
    int secs = totalSec % 60;
    if (mins > 0) _snprintf(out, outSize - 1, T(STR_TIME_MIN_SEC_FMT), mins, secs);
    else          _snprintf(out, outSize - 1, T(STR_TIME_SEC_FMT), secs);
    out[outSize - 1] = '\0';
}

static void FormatPlayTimeStrEs(const char* raw, char* out, size_t outSize) {
    if (!raw || !raw[0]) { out[0] = '\0'; return; }
    int parts[3] = {0, 0, 0};
    int count = 0;
    const char* p = raw;
    while (*p == ' ') ++p;
    while (*p && count < 3) {
        if (*p < '0' || *p > '9') { count = 0; break; }
        int val = 0;
        while (*p >= '0' && *p <= '9') {
            val = val * 10 + (*p - '0');
            ++p;
        }
        parts[count++] = val;
        if (*p == ':') {
            ++p;
        } else {
            while (*p == ' ') ++p;
            if (*p != '\0') count = 0;
            break;
        }
    }
    if (count == 3) {
        int h = parts[0], m = parts[1], s = parts[2];
        if (h > 0)      _snprintf(out, outSize - 1, T(STR_TIME_HR_MIN_FMT), h, m);
        else if (m > 0) _snprintf(out, outSize - 1, T(STR_TIME_MIN_SEC_FMT), m, s);
        else            _snprintf(out, outSize - 1, T(STR_TIME_SEC_FMT), s);
    } else if (count == 2) {
        _snprintf(out, outSize - 1, T(STR_TIME_HR_MIN_FMT), parts[0], parts[1]);
    } else {
        _snprintf(out, outSize - 1, "%s", raw);
    }
    out[outSize - 1] = '\0';
}

static bool IsNonEmptyTimeRecord(const char* s) {
    if (!s || !s[0]) return false;
    bool hasNonZeroDigit = false;
    for (const char* p = s; *p; ++p) {
        if (*p >= '1' && *p <= '9') { hasNonZeroDigit = true; break; }
    }
    return hasNonZeroDigit;
}

static void FlushPlayerRecordSummary() {
    char buf[960];
    int pos = 0;
    pos += _snprintf(buf + pos, sizeof(buf) - pos - 1, "%s", T(STR_P7_PREC_HDR));
    if (g_prec.hasPlayTime) {
        if (g_prec.playTimeStr[0]) {
            char pt[96];
            FormatPlayTimeStrEs(g_prec.playTimeStr, pt, sizeof(pt));
            pos += _snprintf(buf + pos, sizeof(buf) - pos - 1, T(STR_P7_PREC_PLAYTIME_STR_FMT), pt);
        } else {
            int hrs = g_prec.playTimeSec / 3600;
            int mins = (g_prec.playTimeSec % 3600) / 60;
            pos += _snprintf(buf + pos, sizeof(buf) - pos - 1, T(STR_P7_PREC_PLAYTIME_HM_FMT), hrs, mins);
        }
    }
    if (g_prec.hasHiScore) {
        pos += _snprintf(buf + pos, sizeof(buf) - pos - 1, T(STR_P7_PREC_HISCORE_FMT), g_prec.hiScore);
    }
    if (g_prec.hasTA) {
        if (IsNonEmptyTimeRecord(g_prec.timeAttackStr)) {
            pos += _snprintf(buf + pos, sizeof(buf) - pos - 1, T(STR_P7_PREC_BEST_TA_FMT), g_prec.timeAttackStr);
        } else if (IsValidTimeAttackInt(g_prec.timeAttackMs)) {
            char ta[64];
            FormatTimeTenths(g_prec.timeAttackMs, ta, sizeof(ta));
            pos += _snprintf(buf + pos, sizeof(buf) - pos - 1, T(STR_P7_PREC_BEST_TA_FMT), ta);
        } else {
            pos += _snprintf(buf + pos, sizeof(buf) - pos - 1, "%s", T(STR_P7_PREC_BEST_TA_NONE));
        }
    }
    if (g_prec.hasSurv) {
        pos += _snprintf(buf + pos, sizeof(buf) - pos - 1, T(STR_P7_PREC_BEST_SURV_FMT),
                         g_prec.bestSurvival, g_prec.bestSurvival == 1 ? T(STR_WIN_SG) : T(STR_WIN_PL));
    }
    if (g_prec.hasTrial) {
        pos += _snprintf(buf + pos, sizeof(buf) - pos - 1, T(STR_P7_PREC_TRIALS_FMT), g_prec.trialCompRate);
    }
    if (g_prec.hasGal) {
        pos += _snprintf(buf + pos, sizeof(buf) - pos - 1, T(STR_P7_PREC_GALLERY_FMT), g_prec.galleryRate);
    }
    if (g_prec.hasRank) {
        pos += _snprintf(buf + pos, sizeof(buf) - pos - 1,
                         T(STR_P7_PREC_RANKED_FMT),
                         g_prec.rankWin, g_prec.rankWin == 1 ? T(STR_WIN_SG) : T(STR_WIN_PL),
                         g_prec.rankLose, g_prec.rankLose == 1 ? T(STR_LOSS_SG) : T(STR_LOSS_PL),
                         g_prec.maxStreak);
    }
    if (g_prec.hasPlayerMatch) {
        pos += _snprintf(buf + pos, sizeof(buf) - pos - 1,
                         T(STR_P7_PREC_PLAYERMATCH_FMT),
                         g_prec.playerWin, g_prec.playerWin == 1 ? T(STR_WIN_SG) : T(STR_WIN_PL),
                         g_prec.playerLose, g_prec.playerLose == 1 ? T(STR_LOSS_SG) : T(STR_LOSS_PL));
    }
    buf[sizeof(buf) - 1] = '\0';
    SetPhase7Summary(buf);
    SpeechSpeakUtf8(buf, true);
}

static void FlushCharRecordSummary() {
    char buf[768];
    char taPart[96] = {0};
    if (IsNonEmptyTimeRecord(g_crec.timeAttackStr)) {
        _snprintf(taPart, sizeof(taPart) - 1, T(STR_P7_CREC_TA_PART_FMT), g_crec.timeAttackStr);
    } else if (IsValidTimeAttackInt(g_crec.timeAttackMs)) {
        char taBuf[64];
        FormatTimeTenths(g_crec.timeAttackMs, taBuf, sizeof(taBuf));
        _snprintf(taPart, sizeof(taPart) - 1, T(STR_P7_CREC_TA_PART_FMT), taBuf);
    }
    _snprintf(buf, sizeof(buf) - 1,
              T(STR_P7_CREC_FULL_FMT),
              CharNameById(g_crec.charId),
              g_crec.offlineUses, taPart, g_crec.survival, g_crec.trialRate,
              g_crec.onlineBattles, g_crec.onlineKo, g_crec.onlinePerfect);
    buf[sizeof(buf) - 1] = '\0';
    SetPhase7Summary(buf);
    SpeechSpeakUtf8(buf, true);
}

// ============================================================================
// 6. Offline Rankings, Replays, Survival Result, Display Option
// ============================================================================
static char g_rankScoreNames[10][64];
static int  g_rankScoreTeam[10][3];
static int  g_rankScoreVals[10];
static int  g_rankBattleWins[10];
static char g_rankBattleNames[10][64];
static int  g_rankTaScores[10];
static int  g_pendingRankMode = 0; // 0=none, 1=score, 2=battle, 3=timeattack

static void ResetOfflineRankingCache(int mode) {
    g_pendingRankMode = mode;
    if (mode == 1) {
        memset(g_rankScoreNames, 0, sizeof(g_rankScoreNames));
        memset(g_rankScoreVals, 0, sizeof(g_rankScoreVals));
        for (int r = 0; r < 10; ++r) {
            g_rankScoreTeam[r][0] = g_rankScoreTeam[r][1] = g_rankScoreTeam[r][2] = -1;
        }
    } else if (mode == 2) {
        memset(g_rankBattleNames, 0, sizeof(g_rankBattleNames));
        memset(g_rankBattleWins, 0, sizeof(g_rankBattleWins));
    } else if (mode == 3) {
        memset(g_rankTaScores, 0, sizeof(g_rankTaScores));
    }
}

static void FormatScoreRankLabel(int rank, char* out, size_t outSize) {
    out[0] = '\0';
    if (g_rankScoreNames[rank][0]) {
        strncpy(out, g_rankScoreNames[rank], outSize - 1);
        out[outSize - 1] = '\0';
        return;
    }
    int pos = 0;
    for (int s = 0; s < 3; ++s) {
        int cid = g_rankScoreTeam[rank][s];
        if (cid >= 0 && cid < 38) {
            pos += _snprintf(out + pos, outSize - pos - 1, "%s%s", (pos > 0 ? ", " : ""), CharNameById(cid));
        }
    }
    if (pos == 0) {
        strncpy(out, T(STR_PLAYER_GENERIC), outSize - 1);
    }
    out[outSize - 1] = '\0';
}

static void SpeakOfflineRankingSummary(int mode) {
    char speakBuf[512];
    char fullBuf[1024];
    int sPos = 0, fPos = 0;

    int shown = 0;
    if (mode == 1) {
        sPos = _snprintf(speakBuf, sizeof(speakBuf) - 1, "%s", T(STR_P7_RANK_SCORE_HDR));
        fPos = _snprintf(fullBuf, sizeof(fullBuf) - 1, "%s", T(STR_P7_RANK_SCORE_HDR));
        for (int i = 0; i < 10; ++i) {
            if (g_rankScoreVals[i] > 0) {
                shown++;
                char label[96];
                FormatScoreRankLabel(i, label, sizeof(label));
                if (i < 3 && sPos < (int)sizeof(speakBuf) - 16) {
                    sPos += _snprintf(speakBuf + sPos, sizeof(speakBuf) - sPos - 1, T(STR_P7_RANK_SCORE_ROW_FMT),
                                      i + 1, label, g_rankScoreVals[i]);
                }
                if (fPos < (int)sizeof(fullBuf) - 16) {
                    fPos += _snprintf(fullBuf + fPos, sizeof(fullBuf) - fPos - 1, T(STR_P7_RANK_SCORE_ROW_FMT),
                                      i + 1, label, g_rankScoreVals[i]);
                }
            }
        }
    } else if (mode == 2) {
        sPos = _snprintf(speakBuf, sizeof(speakBuf) - 1, "%s", T(STR_P7_RANK_SURV_HDR));
        fPos = _snprintf(fullBuf, sizeof(fullBuf) - 1, "%s", T(STR_P7_RANK_SURV_HDR));
        for (int i = 0; i < 10; ++i) {
            if (g_rankBattleWins[i] > 0) {
                shown++;
                const char* nm = g_rankBattleNames[i][0] ? g_rankBattleNames[i] : T(STR_PLAYER_GENERIC);
                if (i < 3 && sPos < (int)sizeof(speakBuf) - 16) {
                    sPos += _snprintf(speakBuf + sPos, sizeof(speakBuf) - sPos - 1, T(STR_P7_RANK_SURV_ROW_FMT),
                                      i + 1, nm, g_rankBattleWins[i]);
                }
                if (fPos < (int)sizeof(fullBuf) - 16) {
                    fPos += _snprintf(fullBuf + fPos, sizeof(fullBuf) - fPos - 1, T(STR_P7_RANK_SURV_ROW_FMT),
                                      i + 1, nm, g_rankBattleWins[i]);
                }
            }
        }
    } else if (mode == 3) {
        sPos = _snprintf(speakBuf, sizeof(speakBuf) - 1, "%s", T(STR_P7_RANK_TA_HDR));
        fPos = _snprintf(fullBuf, sizeof(fullBuf) - 1, "%s", T(STR_P7_RANK_TA_HDR));
        for (int i = 0; i < 10; ++i) {
            if (g_rankTaScores[i] > 0) {
                shown++;
                char tbuf[64];
                FormatTimeTenths(g_rankTaScores[i], tbuf, sizeof(tbuf));
                if (i < 3 && sPos < (int)sizeof(speakBuf) - 16) {
                    sPos += _snprintf(speakBuf + sPos, sizeof(speakBuf) - sPos - 1, "%d: %s. ", i + 1, tbuf);
                }
                if (fPos < (int)sizeof(fullBuf) - 16) {
                    fPos += _snprintf(fullBuf + fPos, sizeof(fullBuf) - fPos - 1, "%d: %s. ", i + 1, tbuf);
                }
            }
        }
    } else {
        return;
    }

    if (shown == 0) {
        if (sPos < (int)sizeof(speakBuf) - 16) sPos += _snprintf(speakBuf + sPos, sizeof(speakBuf) - sPos - 1, "%s", T(STR_P7_RANK_EMPTY));
        if (fPos < (int)sizeof(fullBuf) - 16)  fPos += _snprintf(fullBuf + fPos, sizeof(fullBuf) - fPos - 1, "%s", T(STR_P7_RANK_EMPTY));
    }

    speakBuf[sizeof(speakBuf) - 1] = '\0';
    fullBuf[sizeof(fullBuf) - 1] = '\0';
    SetPhase7Summary(fullBuf);
    SpeechSpeakUtf8(speakBuf, true);
}

static bool HandleOfflineRanking(const char* eventName, const GFxValue* pArgs, uint32_t numArgs) {
    if (strcmp(eventName, "eventStartRankingScene") == 0) {
        LogSetScene("ranking");
        g_pendingRankMode = 0;
        SpeechSpeakUtf8(T(STR_P7_RANK_HDR), true);
        return true;
    }
    if (strcmp(eventName, "eventApprarScoreRanking") == 0) {
        // KOF XIII queries exScoreRankingTeamMember(0..9, 0..2) & exScoreRankingScore(0..9)
        // immediately AFTER this event; defer readout until row 9 arrives.
        ResetOfflineRankingCache(1);
        SetPhase7Summary(T(STR_P7_RANK_SCORE_HDR));
        return true;
    }
    if (strcmp(eventName, "eventApprarBattleRanking") == 0) {
        ResetOfflineRankingCache(2);
        SetPhase7Summary(T(STR_P7_RANK_SURV_HDR));
        return true;
    }
    if (strcmp(eventName, "eventApprarTimeAttackRanking") == 0) {
        ResetOfflineRankingCache(3);
        SetPhase7Summary(T(STR_P7_RANK_TA_HDR));
        return true;
    }
    if (strcmp(eventName, "eventRankingEmphasis") == 0) {
        int rank = GfxInt(pArgs, numArgs, 0, -1);
        if (rank >= 0) {
            char buf[96];
            _snprintf(buf, sizeof(buf) - 1, T(STR_P7_NEW_RECORD_POS_FMT), rank + 1);
            buf[sizeof(buf) - 1] = '\0';
            SpeechSpeakUtf8(buf, false);
        }
        return true;
    }
    return true;
}

// Replays
static int  g_replayMaxPage = 1;
static int  g_replayCurPage = 0;
static char g_replayItems[32][160];
static int  g_replayItemCount = 0;

static bool HandleReplayScreens(const char* nodeName, const char* eventName, const GFxValue* pArgs, uint32_t numArgs) {
    if (StrContainsNoCase(nodeName, "replay_save")) {
        if (strcmp(eventName, "eventReplayMenuOpen") == 0) {
            LogSetScene("replay_save");
            SpeechSpeakUtf8(T(STR_P7_SAVE_REPLAY), true);
            return true;
        }
        if (strcmp(eventName, "eventReplayMenuAddCreateNew") == 0) {
            g_replayItemCount = 0;
            strncpy(g_replayItems[g_replayItemCount], T(STR_P7_SAVE_REPLAY), 159);
            g_replayItems[g_replayItemCount][159] = '\0';
            g_replayItemCount++;
            return true;
        }
        if (strcmp(eventName, "eventReplayMenuAddItem") == 0) {
            if (g_replayItemCount < 32) {
                char p1[48], p2[48], dt[48];
                GfxStr(pArgs, numArgs, 0, p1, sizeof(p1));
                GfxStr(pArgs, numArgs, 1, p2, sizeof(p2));
                GfxStr(pArgs, numArgs, 2, dt, sizeof(dt));
                if (p1[0] || p2[0]) {
                    _snprintf(g_replayItems[g_replayItemCount], 159, T(STR_P7_VS_DATE_FMT), p1, p2, dt);
                } else {
                    _snprintf(g_replayItems[g_replayItemCount], 159, T(STR_P7_REPLAY_SLOT_FMT), g_replayItemCount + 1);
                }
                g_replayItems[g_replayItemCount][159] = '\0';
                g_replayItemCount++;
            }
            return true;
        }
        if (strcmp(eventName, "eventReplayMenuItemSelect") == 0) {
            int idx = GfxInt(pArgs, numArgs, 0, 0);
            char msg[224];
            if (idx >= 0 && idx < g_replayItemCount) {
                _snprintf(msg, sizeof(msg) - 1, T(STR_P7_ON_ROW_PLAIN_FMT), g_replayItems[idx], idx + 1, g_replayItemCount);
            } else {
                _snprintf(msg, sizeof(msg) - 1, T(STR_P7_REPLAY_NUM_FMT), idx + 1);
            }
            msg[sizeof(msg) - 1] = '\0';
            SetPhase7Summary(msg);
            SpeechSpeakUtf8(msg, true);
            return true;
        }
        if (strcmp(eventName, "eventReplayMenuItemDecision") == 0) {
            SpeechSpeakUtf8(T(STR_P7_REPLAY_SAVED), true);
            return true;
        }
        return true;
    }

    if (StrContainsNoCase(nodeName, "replay_key_info")) {
        if (strcmp(eventName, "exitScene") == 0 || strcmp(eventName, "eventMenuClose") == 0) {
            CombatRadarSetReplayMode(false);
            return true;
        }
        CombatRadarSetReplayMode(true);
        if (strcmp(eventName, "eventKeyInfoChangePlayOrStop") == 0) {
            bool playing = GfxBool(pArgs, numArgs, 0, true);
            SpeechSpeakUtf8(playing ? T(STR_P7_PLAYING) : T(STR_P7_PAUSED), true);
            return true;
        }
        if (strcmp(eventName, "eventCustomMenuOpen") == 0) {
            SpeechSpeakUtf8(T(STR_P7_REPLAY_MENU), true);
            return true;
        }
        if (strcmp(eventName, "eventItemSelect") == 0) {
            int idx = GfxInt(pArgs, numArgs, 0, 0);
            char buf[64];
            _snprintf(buf, sizeof(buf) - 1, T(STR_OPT_NUM_FMT), idx + 1);
            buf[sizeof(buf) - 1] = '\0';
            SpeechSpeakUtf8(buf, true);
            return true;
        }
        return true;
    }

    // replay_menu.lua
    if (strcmp(eventName, "eventSetMaxPage") == 0) {
        g_replayMaxPage = GfxInt(pArgs, numArgs, 0, 1);
        return true;
    }
    if (strcmp(eventName, "eventMenuOpen") == 0) {
        LogSetScene("replay_menu");
        g_replayCurPage = 0;
        char msg[128];
        _snprintf(msg, sizeof(msg) - 1, T(STR_P7_REPLAYS_PAGE1_FMT), g_replayMaxPage > 0 ? g_replayMaxPage : 1);
        msg[sizeof(msg) - 1] = '\0';
        SetPhase7Summary(msg);
        SpeechSpeakUtf8(msg, true);
        return true;
    }
    if (strcmp(eventName, "eventAddNextPageItem") == 0) {
        if (g_replayItemCount < 32) {
            char s0[64], s1[64], s2[64];
            GfxStr(pArgs, numArgs, 0, s0, sizeof(s0));
            GfxStr(pArgs, numArgs, 1, s1, sizeof(s1));
            GfxStr(pArgs, numArgs, 2, s2, sizeof(s2));
            if (s0[0] || s1[0]) _snprintf(g_replayItems[g_replayItemCount], 159, T(STR_P7_VS_DATE_FMT), s0, s1, s2);
            else _snprintf(g_replayItems[g_replayItemCount], 159, T(STR_P7_REPLAY_NUM_FMT), g_replayItemCount + 1);
            g_replayItems[g_replayItemCount][159] = '\0';
            g_replayItemCount++;
        }
        return true;
    }
    if (strcmp(eventName, "eventMovePage") == 0) {
        g_replayCurPage = GfxInt(pArgs, numArgs, 0, g_replayCurPage);
        g_replayItemCount = 0;
        char msg[96];
        _snprintf(msg, sizeof(msg) - 1, T(STR_P7_PAGE_OF_FMT), g_replayCurPage + 1, g_replayMaxPage > 0 ? g_replayMaxPage : 1);
        msg[sizeof(msg) - 1] = '\0';
        SpeechSpeakUtf8(msg, true);
        return true;
    }
    if (strcmp(eventName, "eventItemSelect") == 0) {
        int idx = GfxInt(pArgs, numArgs, 0, 0);
        char msg[224];
        if (idx >= 0 && idx < g_replayItemCount) {
            _snprintf(msg, sizeof(msg) - 1, T(STR_P7_ON_ROW_PLAIN_FMT), g_replayItems[idx], idx + 1, g_replayItemCount);
        } else {
            _snprintf(msg, sizeof(msg) - 1, T(STR_P7_REPLAY_NUM_FMT), idx + 1);
        }
        msg[sizeof(msg) - 1] = '\0';
        SetPhase7Summary(msg);
        SpeechSpeakUtf8(msg, true);
        return true;
    }
    return true;
}

static bool HandleSurvivalResult(const char* eventName, const GFxValue* pArgs, uint32_t numArgs) {
    if (strcmp(eventName, "eventBattleResultSceneStart") == 0) {
        LogSetScene("survival_result");
        SpeechSpeakUtf8(T(STR_P7_SURV_RESULT), true);
        return true;
    }
    if (strcmp(eventName, "eventBattleResultPutSurvivalScore") == 0) {
        int wins = GfxInt(pArgs, numArgs, 0, 0);
        // Verified in survival_result.gfx: arg[0]=score(wins), arg[1]=isAnimation(bool), arg[2]=isNewRecord(bool)
        int score = (numArgs >= 2 && (pArgs[1].type & 0x1F) == 3) ? GfxInt(pArgs, numArgs, 1, 0) : 0;
        bool isNewRecord = GfxBool(pArgs, numArgs, 2, false);
        char msg[224];
        if (score > 0) _snprintf(msg, sizeof(msg) - 1, T(STR_P7_SURV_WINS_SCORE_FMT), wins, score);
        else           _snprintf(msg, sizeof(msg) - 1, T(STR_P7_SURV_WINS_FMT), wins);
        msg[sizeof(msg) - 1] = '\0';
        if (isNewRecord) {
            size_t len = strlen(msg);
            if (len + 4 < sizeof(msg)) {
                _snprintf(msg + len, sizeof(msg) - len - 1, " %s", T(STR_NEW_RECORD));
                msg[sizeof(msg) - 1] = '\0';
            }
        }
        SetPhase7Summary(msg);
        SpeechSpeakUtf8(msg, false);
        return true;
    }
    return true;
}

// ============================================================================
// 7. Online Screens (online_menu + all 9 online_* subscreens)
// ============================================================================
struct OnlineMenuEntry {
    char label[128];
    char desc[256];
};
static OnlineMenuEntry g_onlineMenuItems[8];
static int  g_onlineMenuCount = 0;
static bool g_onlineMenuOpen  = false;

// Generic key-value row cache for CreateRoom / SearchCondition / CustomSetting / MatchingCondition
struct OnlineSettingRow {
    char title[128];
    char value[128];
};
static OnlineSettingRow g_onlineRows[12];
static int g_onlineRowCount = 0;
static int g_onlineCurRow   = 0;
static char g_onlineScreenTitle[96] = {0};

// Online room / lobby / ranking captured ExternalInterface data
static char g_onRoomName[128] = {0};
static char g_onRoomHost[96]  = {0};
static char g_onMemberName[12][96];
static int  g_onMemberWin[12];
static int  g_onMemberLose[12];
static int  g_onMemberLevel[12];
static int  g_onMemberSignal[12];
static int  g_onMemberCount = 0;

static char  g_onRankName[16][96];
static int   g_onRankPoints[16];
static int   g_onRankNum[16];
static int   g_onRankPendingPos  = -1;
static bool  g_onRankPendingSpeak = false;
static DWORD g_onRankPendingTick = 0;
static char  g_onPrevPlayerName[2][96];
static int   g_onPrevFightRate     = -1;
static bool  g_onPrevPendingSpeak  = false;
static DWORD g_onPrevOpenTick      = 0;
static DWORD g_onPrevPrepSpokenTick = 0;
static int   g_onResultGetRankPts[2] = {0, 0};
static bool  g_onResultRankUp[2]     = {false, false};
static bool  g_onResultLevelUp[2]    = {false, false};
static bool  g_onResultPendingSpeak  = false;
static DWORD g_onResultOpenTick      = 0;

static void FlushOnlineBattleResultSummary() {
    int localPid = CombatRadarGetOnlineLocalPid();
    if (localPid < 0 || localPid > 1) localPid = 0;
    char msg[256];
    _snprintf(msg, sizeof(msg) - 1, T(STR_P7_ON_RESULT_FMT),
              g_onResultGetRankPts[localPid],
              g_onResultRankUp[localPid] ? T(STR_P7_ON_RANK_UP) : "",
              g_onResultLevelUp[localPid] ? T(STR_P7_ON_LEVEL_UP) : "");
    msg[sizeof(msg) - 1] = '\0';
    SetPhase7Summary(msg);
    SpeechSpeakUtf8(msg, true);
}

static void FlushOnlinePrevFightSummary() {
    char msg[288];
    if (g_onPrevPlayerName[0][0] || g_onPrevPlayerName[1][0]) {
        if (g_onPrevFightRate > 0) {
            _snprintf(msg, sizeof(msg) - 1,
                      T(STR_P7_ON_MATCH_VS_SIG_FMT),
                      g_onPrevPlayerName[0][0] ? g_onPrevPlayerName[0] : T(STR_P1),
                      g_onPrevPlayerName[1][0] ? g_onPrevPlayerName[1] : T(STR_P2),
                      g_onPrevFightRate);
        } else {
            _snprintf(msg, sizeof(msg) - 1,
                      T(STR_P7_ON_MATCH_VS_FMT),
                      g_onPrevPlayerName[0][0] ? g_onPrevPlayerName[0] : T(STR_P1),
                      g_onPrevPlayerName[1][0] ? g_onPrevPlayerName[1] : T(STR_P2));
        }
    } else if (g_onPrevFightRate > 0) {
        _snprintf(msg, sizeof(msg) - 1,
                  T(STR_P7_ON_MATCH_SIG_FMT),
                  g_onPrevFightRate);
    } else {
        _snprintf(msg, sizeof(msg) - 1, "%s", T(STR_P7_ON_MATCH_PLAIN));
    }
    msg[sizeof(msg) - 1] = '\0';
    SetPhase7Summary(msg);
    SpeechSpeakUtf8(msg, true);
}

static int g_onlineScreenMode = 0; // 0=none, 1=createroom, 2=search, 3=custom, 4=matching, 5=createlobby, 6=searchlobby

static void ResolveOnlineSettingValue(int mode, int row, int valIdx, char* out, size_t outSize) {
    if (!out || outSize == 0) return;
    out[0] = '\0';
    if (valIdx < 0) return;

    static const char* const kArea[2]   = { "ON_AREA_CONDITION", "ON_SEARCH_OTHER_CONDITION" };
    static const char* const kRate[4]   = {
        "ON_SIGNALRATE_CONDITION4", "ON_SIGNALRATE_CONDITION3",
        "ON_SIGNALRATE_CONDITION2", "ON_SEARCH_OTHER_CONDITION"
    };
    static const char* const kComp[2]   = { "ON_COMPLATE_RATE_CONDITION", "ON_SEARCH_OTHER_CONDITION" };
    static const char* const kFriend[2] = { "UZA_OFF", "UZA_ON" };
    static const char* const kTime[5]   = { "45", "60", "75", "99", "ON_SEARCH_OTHER_CONDITION" };
    static const char* const kVoice[3]  = { "ON_VOICECHAT_CONDITION1", "ON_VOICECHAT_CONDITION2", "ON_SEARCH_OTHER_CONDITION" };
    static const char* const kLevel[3]  = { "ON_PLAYERLEVEL_CONDITION2", "ON_PLAYERLEVEL_CONDITION1", "ON_SEARCH_OTHER_CONDITION" };
    static const char* const kVs[2]     = { "ON_TEAM_VS_MODE", "ON_SINGLE_VS_MODE" };
    static const char* const kChara[2]  = { "ON_CHARACTER_MODE_NORMAL", "ON_CHARACTER_MODE_ALL" };

    const char* key = nullptr;
    if (mode == 3) {
        // online_customsetting: 0=START, 1=AREA, 2=SIGNAL_RATE, 3=COMPLATE_RATE
        if (row == 1 && valIdx < 2) key = kArea[valIdx];
        else if (row == 2 && valIdx < 4) key = kRate[valIdx];
        else if (row == 3 && valIdx < 2) key = kComp[valIdx];
    } else if (mode == 4) {
        // online_matchingcondition: 0=START, 1=SIGNAL_RATE, 2=COMPLATE_RATE
        if (row == 1 && valIdx < 4) key = kRate[valIdx];
        else if (row == 2 && valIdx < 2) key = kComp[valIdx];
    } else if (mode == 1 || mode == 5 || mode == 6) {
        // online_createroom (0..6), online_createlobby / online_searchcondition_lobby (0..9):
        //   0=START, 1=ROOMNAME, 2=FRIEND_INV, 3=ROUNDTIME, 4=VOICECHAT,
        //   5=PLAYERLEVEL, 6=SIGNAL_RATE, 7=VS_MODE, 8=CHARACTER_MODE, 9=PEOPLES_CAPACITY
        if (row == 2 && valIdx < 2) key = kFriend[valIdx];
        else if (row == 3 && valIdx < 5) {
            if (valIdx < 4) { strncpy(out, kTime[valIdx], outSize - 1); out[outSize - 1] = '\0'; return; }
            key = kTime[valIdx];
        } else if (row == 4 && valIdx < 3) key = kVoice[valIdx];
        else if (row == 5 && valIdx < 3) key = kLevel[valIdx];
        else if (row == 6 && valIdx < 4) key = kRate[valIdx];
        else if (row == 7 && valIdx < 2) key = kVs[valIdx];
        else if (row == 8 && valIdx < 2) key = kChara[valIdx];
        else if (row == 9) {
            if (mode == 6 && valIdx == 0) key = "ON_SEARCH_OTHER_CONDITION";
            else { _snprintf(out, outSize - 1, "%d", valIdx + 2); out[outSize - 1] = '\0'; return; }
        }
    } else if (mode == 2) {
        // online_searchcondition: 0=START, 1=ROUNDTIME, 2=VOICECHAT, 3=PLAYERLEVEL, 4=SIGNAL_RATE
        if (row == 1 && valIdx < 5) {
            if (valIdx < 4) { strncpy(out, kTime[valIdx], outSize - 1); out[outSize - 1] = '\0'; return; }
            key = kTime[valIdx];
        } else if (row == 2 && valIdx < 3) key = kVoice[valIdx];
        else if (row == 3 && valIdx < 3) key = kLevel[valIdx];
        else if (row == 4 && valIdx < 4) key = kRate[valIdx];
    }

    if (key) {
        KofResolveText(key, out, outSize);
    }
}

static void SpeakOnlineRow(int idx, bool includeScreenTitle) {
    char msg[384];
    int total = (g_onlineRowCount > 0) ? g_onlineRowCount : 1;
    if (idx >= 0 && idx < g_onlineRowCount && g_onlineRows[idx].title[0]) {
        if (includeScreenTitle && g_onlineScreenTitle[0]) {
            if (g_onlineRows[idx].value[0]) {
                _snprintf(msg, sizeof(msg) - 1, T(STR_P7_ON_ROW_TITLE_VAL_FMT),
                          g_onlineScreenTitle, g_onlineRows[idx].title, g_onlineRows[idx].value, idx + 1, total);
            } else {
                _snprintf(msg, sizeof(msg) - 1, T(STR_P7_ON_ROW_TITLE_FMT),
                          g_onlineScreenTitle, g_onlineRows[idx].title, idx + 1, total);
            }
        } else {
            if (g_onlineRows[idx].value[0]) {
                _snprintf(msg, sizeof(msg) - 1, T(STR_P7_ON_ROW_VAL_FMT),
                          g_onlineRows[idx].title, g_onlineRows[idx].value, idx + 1, total);
            } else {
                _snprintf(msg, sizeof(msg) - 1, T(STR_P7_ON_ROW_PLAIN_FMT),
                          g_onlineRows[idx].title, idx + 1, total);
            }
        }
    } else if (includeScreenTitle && g_onlineScreenTitle[0]) {
        _snprintf(msg, sizeof(msg) - 1, T(STR_P7_ON_OPT_TITLE_FMT), g_onlineScreenTitle, idx + 1);
    } else {
        _snprintf(msg, sizeof(msg) - 1, T(STR_OPT_NUM_FMT), idx + 1);
    }
    msg[sizeof(msg) - 1] = '\0';
    SetPhase7Summary(msg);
    SpeechSpeakUtf8(msg, true);
}

static int DetectOnlineScreenMode(const char* nodeName) {
    if (StrContainsNoCase(nodeName, "createlobby"))          return 5;
    if (StrContainsNoCase(nodeName, "searchcondition_lobby"))return 6;
    if (StrContainsNoCase(nodeName, "createroom"))           return 1;
    if (StrContainsNoCase(nodeName, "searchcondition"))      return 2;
    if (StrContainsNoCase(nodeName, "customsetting"))        return 3;
    if (StrContainsNoCase(nodeName, "matchingcondition"))    return 4;
    return 0;
}

static void SeedDefaultOnlineRows(int mode) {
    g_onlineScreenMode = mode;
    if (mode == 1) {
        // Exact CREATE_KIND order verified from online_createroom.gfx
        static const char* const kKeys[7] = {
            "ON_CREATEROOM_START", "ON_ROOMNAME", "ON_FRIEND_INV", "ON_ROUNDTIME",
            "ON_VOICECHAT", "ON_PLAYERLEVEL", "ON_SIGNAL_RATE"
        };
        for (int i = 0; i < 7; ++i) KofResolveText(kKeys[i], g_onlineRows[i].title, sizeof(g_onlineRows[i].title));
        g_onlineRowCount = 7;
    } else if (mode == 2) {
        // Exact SEARCH_KIND order verified from online_searchcondition.gfx
        static const char* const kKeys[5] = {
            "ON_SEARCH_START", "ON_ROUNDTIME", "ON_VOICECHAT", "ON_PLAYERLEVEL", "ON_SIGNAL_RATE"
        };
        for (int i = 0; i < 5; ++i) KofResolveText(kKeys[i], g_onlineRows[i].title, sizeof(g_onlineRows[i].title));
        g_onlineRowCount = 5;
    } else if (mode == 3) {
        // Exact CUSTOM_KIND order verified from online_customsetting.gfx
        static const char* const kKeys[4] = {
            "ON_MATTING_START", "ON_AREA", "ON_SIGNAL_RATE", "ON_COMPLATE_RATE"
        };
        for (int i = 0; i < 4; ++i) KofResolveText(kKeys[i], g_onlineRows[i].title, sizeof(g_onlineRows[i].title));
        g_onlineRowCount = 4;
    } else if (mode == 4) {
        // Exact CUSTOM_KIND order verified from online_matchingcondition.gfx
        static const char* const kKeys[3] = {
            "ON_CREATEROOM_START", "ON_SIGNAL_RATE", "ON_COMPLATE_RATE"
        };
        for (int i = 0; i < 3; ++i) KofResolveText(kKeys[i], g_onlineRows[i].title, sizeof(g_onlineRows[i].title));
        g_onlineRowCount = 3;
    } else if (mode == 5 || mode == 6) {
        // Exact KIND_ARRAY order verified from online_createlobby.gfx & online_searchcondition_lobby.gfx
        static const char* const kKeys[10] = {
            "ON_CREATEROOM_START", "ON_ROOMNAME", "ON_FRIEND_INV", "ON_ROUNDTIME",
            "ON_VOICECHAT", "ON_PLAYERLEVEL", "ON_SIGNAL_RATE",
            "ON_VS_MODE", "ON_CHARACTER_MODE", "ON_PEOPLES_CAPACITY"
        };
        for (int i = 0; i < 10; ++i) {
            const char* k = (i == 0 && mode == 6) ? "ON_SEARCH_START" : kKeys[i];
            KofResolveText(k, g_onlineRows[i].title, sizeof(g_onlineRows[i].title));
        }
        g_onlineRowCount = 10;
    }
}

static bool HandleOnlineScreens(const char* nodeName, const char* eventName, const GFxValue* pArgs, uint32_t numArgs) {
    // 1. Main Online Menu (online_menu.lua — live verified!)
    if (StrContainsNoCase(nodeName, "online_menu")) {
        if (strcmp(eventName, "eventSetItemParam") == 0) {
            // Reset stale items if previous online_menu closed via ESC without eventMenuClose
            if (g_onlineMenuOpen) {
                g_onlineMenuCount = 0;
                g_onlineMenuOpen  = false;
            }
            if (g_onlineMenuCount < 8) {
                GfxStr(pArgs, numArgs, 0, g_onlineMenuItems[g_onlineMenuCount].label, 128);
                GfxStr(pArgs, numArgs, 1, g_onlineMenuItems[g_onlineMenuCount].desc, 256);
                g_onlineMenuCount++;
            }
            return true;
        }
        if (strcmp(eventName, "eventMenuOpen") == 0) {
            LogSetScene("online_menu");
            g_onlineMenuOpen = true;
            int idx = GfxInt(pArgs, numArgs, 0, 0);
            char msg[448];
            if (idx >= 0 && idx < g_onlineMenuCount) {
                if (g_config.readDescriptions && g_onlineMenuItems[idx].desc[0]) {
                    _snprintf(msg, sizeof(msg) - 1, T(STR_P7_ON_MENU_HDR_DESC_FMT),
                              g_onlineMenuItems[idx].label, idx + 1, g_onlineMenuCount, g_onlineMenuItems[idx].desc);
                } else {
                    _snprintf(msg, sizeof(msg) - 1, T(STR_P7_ON_MENU_HDR_FMT),
                              g_onlineMenuItems[idx].label, idx + 1, g_onlineMenuCount);
                }
            } else {
                _snprintf(msg, sizeof(msg) - 1, "%s", T(STR_P7_ON_MENU_HDR));
            }
            msg[sizeof(msg) - 1] = '\0';
            SetPhase7Summary(msg);
            SpeechSpeakUtf8(msg, true);
            return true;
        }
        if (strcmp(eventName, "eventItemSelect") == 0) {
            int idx = GfxInt(pArgs, numArgs, 0, 0);
            char msg[448];
            if (idx >= 0 && idx < g_onlineMenuCount) {
                if (g_config.readDescriptions && g_onlineMenuItems[idx].desc[0]) {
                    _snprintf(msg, sizeof(msg) - 1, T(STR_P7_ON_ITEM_DESC_FMT),
                              g_onlineMenuItems[idx].label, idx + 1, g_onlineMenuCount, g_onlineMenuItems[idx].desc);
                } else {
                    _snprintf(msg, sizeof(msg) - 1, T(STR_P7_ON_ITEM_FMT),
                              g_onlineMenuItems[idx].label, idx + 1, g_onlineMenuCount);
                }
            } else {
                _snprintf(msg, sizeof(msg) - 1, T(STR_P7_ON_OPT_NUM_FMT), idx + 1);
            }
            msg[sizeof(msg) - 1] = '\0';
            SetPhase7Summary(msg);
            SpeechSpeakUtf8(msg, true);
            return true;
        }
        if (strcmp(eventName, "eventMenuClose") == 0) {
            g_onlineMenuCount = 0;
            g_onlineMenuOpen  = false;
            return true;
        }
        return true;
    }

    // 2. Create Room / Create Lobby / Search Condition / Custom Setting / Matching Condition
    if (StrContainsNoCase(nodeName, "online_createroom") ||
        StrContainsNoCase(nodeName, "online_createlobby") ||
        StrContainsNoCase(nodeName, "online_searchcondition") ||
        StrContainsNoCase(nodeName, "online_customsetting") ||
        StrContainsNoCase(nodeName, "online_matchingcondition")) {

        if (strcmp(eventName, "eventCreateMenuItem") == 0) {
            int idx = GfxInt(pArgs, numArgs, 0, g_onlineRowCount);
            if (idx >= 0 && idx < 12) {
                GfxStr(pArgs, numArgs, 1, g_onlineRows[idx].title, 128);
                GfxStr(pArgs, numArgs, 2, g_onlineRows[idx].value, 128);
                if (idx >= g_onlineRowCount) g_onlineRowCount = idx + 1;
            }
            return true;
        }
        if (strcmp(eventName, "eventChangeMenuItemTitleText") == 0) {
            int idx = GfxInt(pArgs, numArgs, 0, g_onlineCurRow);
            if (idx >= 0 && idx < 12) GfxStr(pArgs, numArgs, 1, g_onlineRows[idx].title, 128);
            return true;
        }
        if (strcmp(eventName, "eventChangeMenuItemSettingText") == 0) {
            int idx = GfxInt(pArgs, numArgs, 0, g_onlineCurRow);
            if (idx >= 0 && idx < 12) {
                GfxStr(pArgs, numArgs, 1, g_onlineRows[idx].value, 128);
                if (idx == g_onlineCurRow) SpeakOnlineRow(idx, false);
            }
            return true;
        }
        if (strcmp(eventName, "SetSearchText") == 0 || strcmp(eventName, "SetCreateText") == 0) {
            int mode   = DetectOnlineScreenMode(nodeName);
            int idx    = GfxInt(pArgs, numArgs, 0, -1);
            int valIdx = GfxInt(pArgs, numArgs, 1, 0);
            if (idx >= 0 && idx < 12) {
                if (g_onlineRowCount == 0 || g_onlineScreenMode != mode) SeedDefaultOnlineRows(mode);
                ResolveOnlineSettingValue(mode, idx, valIdx, g_onlineRows[idx].value, sizeof(g_onlineRows[idx].value));
            }
            return true;
        }
        if (strcmp(eventName, "eventSetRoomName") == 0) {
            // Verified in online_createroom.gfx & online_createlobby.gfx: row 1 is ON_ROOMNAME!
            GfxStr(pArgs, numArgs, 0, g_onlineRows[1].value, 128);
            return true;
        }
        if (strcmp(eventName, "eventMenuOpen") == 0) {
            LogSetScene("online_settings");
            int mode = DetectOnlineScreenMode(nodeName);
            if (mode == 1 || mode == 5) {
                strncpy(g_onlineScreenTitle, T(STR_P7_ON_CREATEROOM), sizeof(g_onlineScreenTitle) - 1);
            } else if (mode == 2 || mode == 6) {
                strncpy(g_onlineScreenTitle, T(STR_P7_ON_SEARCHCOND), sizeof(g_onlineScreenTitle) - 1);
            } else if (mode == 3) {
                strncpy(g_onlineScreenTitle, T(STR_P7_ON_CUSTOMSET), sizeof(g_onlineScreenTitle) - 1);
            } else {
                strncpy(g_onlineScreenTitle, T(STR_P7_ON_MATCHCOND), sizeof(g_onlineScreenTitle) - 1);
            }
            g_onlineScreenTitle[sizeof(g_onlineScreenTitle) - 1] = '\0';
            if (g_onlineScreenMode != mode) {
                memset(g_onlineRows, 0, sizeof(g_onlineRows));
                g_onlineRowCount = 0;
            }
            SeedDefaultOnlineRows(mode);
            g_onlineCurRow = GfxInt(pArgs, numArgs, 0, 0);
            SpeakOnlineRow(g_onlineCurRow, true);
            return true;
        }
        if (strcmp(eventName, "eventItemSelect") == 0 || strcmp(eventName, "eventMenuItemSelect") == 0) {
            int mode = DetectOnlineScreenMode(nodeName);
            if (g_onlineRowCount == 0 || g_onlineScreenMode != mode) SeedDefaultOnlineRows(mode);
            int idx = GfxInt(pArgs, numArgs, 0, 0);
            g_onlineCurRow = idx;
            if (idx >= 0 && idx < 12 && numArgs >= 2) {
                uint32_t t1 = pArgs[1].type & 0x1F;
                if (t1 == 3) {
                    ResolveOnlineSettingValue(mode, idx, GfxInt(pArgs, numArgs, 1, 0),
                                              g_onlineRows[idx].value, sizeof(g_onlineRows[idx].value));
                } else if (t1 == 4 || t1 == 5) {
                    GfxStr(pArgs, numArgs, 1, g_onlineRows[idx].value, 128);
                }
            }
            SpeakOnlineRow(idx, false);
            return true;
        }
        if (strcmp(eventName, "eventChangeItemState") == 0) {
            int mode = DetectOnlineScreenMode(nodeName);
            int idx = GfxInt(pArgs, numArgs, 0, g_onlineCurRow);
            if (idx >= 0 && idx < 12) {
                if (g_onlineRowCount == 0 || g_onlineScreenMode != mode) SeedDefaultOnlineRows(mode);
                if (numArgs >= 2 && (pArgs[1].type & 0x1F) == 3) {
                    ResolveOnlineSettingValue(mode, idx, GfxInt(pArgs, numArgs, 1, 0),
                                              g_onlineRows[idx].value, sizeof(g_onlineRows[idx].value));
                } else {
                    char val[128];
                    GfxStr(pArgs, numArgs, 1, val, sizeof(val));
                    if (val[0]) strncpy(g_onlineRows[idx].value, val, 127);
                    else _snprintf(g_onlineRows[idx].value, 127, T(STR_P7_ON_VAL_NUM_FMT), GfxInt(pArgs, numArgs, 1, 0) + 1);
                    g_onlineRows[idx].value[127] = '\0';
                }
                SpeakOnlineRow(idx, false);
            }
            return true;
        }
        if (strcmp(eventName, "eventMenuClose") == 0) {
            g_onlineRowCount = 0;
            g_onlineScreenMode = 0;
            memset(g_onlineRows, 0, sizeof(g_onlineRows));
            return true;
        }
        return true;
    }

    // 3. Online Room List / Global Match Lobby List (online_roomlist / online_lobbylist)
    if (StrContainsNoCase(nodeName, "online_roomlist") || StrContainsNoCase(nodeName, "online_lobbylist")) {
        if (strcmp(eventName, "eventMenuOpen") == 0) {
            LogSetScene("online_roomlist");
            SpeechSpeakUtf8(T(STR_P7_ON_ROOMLIST), true);
            return true;
        }
        if (strcmp(eventName, "eventChangeListItem") == 0) {
            int idx = GfxInt(pArgs, numArgs, 0, 0);
            char msg[256];
            if (g_onRoomName[0]) {
                _snprintf(msg, sizeof(msg) - 1, T(STR_P7_ON_ROOM_NAMED_FMT), idx + 1, g_onRoomName);
            } else {
                _snprintf(msg, sizeof(msg) - 1, T(STR_P7_ON_ROOM_NUM_FMT), idx + 1);
            }
            msg[sizeof(msg) - 1] = '\0';
            SetPhase7Summary(msg);
            SpeechSpeakUtf8(msg, true);
            return true;
        }
        return true;
    }

    // 4. Online Room / Global Match Lobby (online_room / online_lobby / online_lobby_standByMatch)
    if (StrContainsNoCase(nodeName, "online_room") || StrContainsNoCase(nodeName, "online_lobby")) {
        if (strcmp(eventName, "eventMenuOpen") == 0 || strcmp(eventName, "eventInRoomOpenWindow") == 0) {
            LogSetScene("online_room");
            char msg[256];
            if (g_onRoomName[0] && g_onRoomHost[0]) {
                _snprintf(msg, sizeof(msg) - 1, T(STR_P7_ON_ROOM_HDR_FULL_FMT),
                          g_onRoomName, g_onRoomHost, g_onMemberCount > 0 ? g_onMemberCount : 1);
            } else if (g_onRoomName[0]) {
                _snprintf(msg, sizeof(msg) - 1, T(STR_P7_ON_ROOM_HDR_NAME_FMT), g_onRoomName);
            } else {
                _snprintf(msg, sizeof(msg) - 1, "%s", T(STR_P7_ON_ROOM_HDR));
            }
            msg[sizeof(msg) - 1] = '\0';
            SetPhase7Summary(msg);
            SpeechSpeakUtf8(msg, true);
            return true;
        }
        if (strcmp(eventName, "eventItemSelect") == 0) {
            int idx = GfxInt(pArgs, numArgs, 0, 0);
            char msg[256];
            if (idx >= 0 && idx < 12 && g_onMemberName[idx][0]) {
                _snprintf(msg, sizeof(msg) - 1, T(STR_P7_ON_MEMBER_FMT),
                          idx + 1, g_onMemberName[idx], g_onMemberLevel[idx], g_onMemberWin[idx], g_onMemberLose[idx]);
            } else {
                _snprintf(msg, sizeof(msg) - 1, T(STR_P7_ON_ROOM_SLOT_FMT), idx + 1);
            }
            msg[sizeof(msg) - 1] = '\0';
            SetPhase7Summary(msg);
            SpeechSpeakUtf8(msg, true);
            return true;
        }
        if (strcmp(eventName, "eventSetPreparation") == 0 || strcmp(eventName, "eventSetPreparationComplete") == 0) {
            bool ready = GfxBool(pArgs, numArgs, 0, true);
            SpeechSpeakUtf8(ready ? T(STR_P7_ON_READY) : T(STR_P7_ON_WAITING_READY), true);
            return true;
        }
        if (strcmp(eventName, "eventSetOnlineMessage") == 0) {
            char m[192];
            GfxStr(pArgs, numArgs, 0, m, sizeof(m));
            if (m[0]) SpeechSpeakUtf8(m, false);
            return true;
        }
        return true;
    }

    // 5. Online Ranking & Ranking Player Data
    if (StrContainsNoCase(nodeName, "online_ranking")) {
        if (strcmp(eventName, "eventMenuOpen") == 0) {
            LogSetScene("online_ranking");
            memset(g_onRankName, 0, sizeof(g_onRankName));
            memset(g_onRankPoints, 0, sizeof(g_onRankPoints));
            memset(g_onRankNum, 0, sizeof(g_onRankNum));
            g_onRankPendingSpeak = false;
            g_onRankPendingPos   = -1;
            SpeechSpeakUtf8(T(STR_P7_ON_LEADERBOARD), true);
            return true;
        }
        if (strcmp(eventName, "eventMenuClose") == 0 || strcmp(eventName, "exitScene") == 0) {
            g_onRankPendingSpeak = false;
            return true;
        }
        if (strcmp(eventName, "eventPageSelect") == 0) {
            int pg = GfxInt(pArgs, numArgs, 0, 0);
            static const StrId kTabs[4] = {
                STR_P7_ON_LB_TAB_0, STR_P7_ON_LB_TAB_1, STR_P7_ON_LB_TAB_2, STR_P7_ON_LB_TAB_3
            };
            const char* t = (pg >= 0 && pg < 4) ? T(kTabs[pg]) : T(STR_P7_ON_LB_GENERIC);
            char msg[96];
            _snprintf(msg, sizeof(msg) - 1, T(STR_P7_ON_LB_CUR_FMT), t);
            msg[sizeof(msg) - 1] = '\0';
            SetPhase7Summary(msg);
            SpeechSpeakUtf8(msg, true);
            return true;
        }
        if (strcmp(eventName, "eventSetPageData") == 0) {
            // Verified AS2 signature: eventSetPageData(page_index, aid, index, rank, clear)
            int slot = GfxInt(pArgs, numArgs, 2, -1);
            int rank = GfxInt(pArgs, numArgs, 3, 0);
            if (slot >= 0 && slot < 16) g_onRankNum[slot] = rank;
            return true;
        }
        if (strcmp(eventName, "eventChangeRankItem") == 0) {
            // Verified AS2 signature: eventChangeRankItem(pageindex, aid, pos, kind)
            int pos = (numArgs >= 3) ? GfxInt(pArgs, numArgs, 2, 0) : GfxInt(pArgs, numArgs, 0, 0);
            bool isFocused = true;
            if (numArgs >= 4) {
                uint32_t t3 = pArgs[3].type & 0x1F;
                if (t3 == 4 && pArgs[3].pString && KofIsReadablePtr(pArgs[3].pString, 1)) {
                    const char* k = pArgs[3].pString;
                    if (_stricmp(k, "OFF") == 0 || _stricmp(k, "NORMAL") == 0 || _stricmp(k, "DEFF") == 0 ||
                        strstr(k, "\xE3\x83\x95\xE3\x82\xA9\xE3\x83\xBC\xE3\x82\xAB\xE3\x82\xB9\xE3\x81\xAA\xE3\x81\x97") != nullptr) {
                        isFocused = false;
                    }
                } else if (t3 == 2) {
                    isFocused = pArgs[3].bValue;
                } else if (t3 == 3) {
                    isFocused = (GfxInt(pArgs, numArgs, 3, 1) != 0);
                }
            }
            if (isFocused && pos >= 0 && pos < 16) {
                // Defer 35ms so Flash's immediate exOnlineRankingAcountName(pos) & RatingPoint(pos) populate first!
                g_onRankPendingPos   = pos;
                g_onRankPendingTick  = GetTickCount();
                g_onRankPendingSpeak = true;
            }
            return true;
        }
        if (strcmp(eventName, "eventPlayerDataOpenWindow") == 0) {
            SpeechSpeakUtf8(T(STR_P7_ON_LB_PLAYERDATA), true);
            return true;
        }
        return true;
    }

    // 6. Online Pre-Fight & Online Battle Result
    if (StrContainsNoCase(nodeName, "online_prevfight")) {
        if (strcmp(eventName, "eventMenuOpen") == 0) {
            LogSetScene("online_prevfight");
            // Clear stale names/rate and wait 120ms so exFightRate() + exPlayerName("1P"/"2P") arrive first!
            memset(g_onPrevPlayerName, 0, sizeof(g_onPrevPlayerName));
            g_onPrevFightRate    = -1;
            g_onPrevPendingSpeak = true;
            g_onPrevOpenTick     = GetTickCount();
            return true;
        }
        if (strcmp(eventName, "SetPlayerData_PrevFight") == 0) {
            LogSetScene("online_prevfight");
            g_onPrevPendingSpeak = false;
            FlushOnlinePrevFightSummary();
            return true;
        }
        if (strcmp(eventName, "eventMenuClose") == 0 || strcmp(eventName, "exitScene") == 0) {
            g_onPrevPendingSpeak = false;
            return true;
        }
        if (strcmp(eventName, "eventSetPreparationOK") == 0 || strcmp(eventName, "eventSetPreparationComplete") == 0) {
            DWORD now = GetTickCount();
            if ((now - g_onPrevPrepSpokenTick) >= 2000) {
                g_onPrevPrepSpokenTick = now;
                SpeechSpeakUtf8(T(STR_P7_ON_PREP_DONE), false);
            }
            return true;
        }
        return true;
    }

    // 7. Online Lobby / Standby Match Request Notification (Here Comes a New Challenger popup!)
    if (StrContainsNoCase(nodeName, "online_matchreq_notification") || StrContainsNoCase(nodeName, "matchreq")) {
        if (strcmp(eventName, "InitMenuItem") == 0 || strcmp(eventName, "MessageText_NotifType") == 0 ||
            strcmp(eventName, "eventProfileMainAnimation") == 0) {
            LogSetScene("online_challenger");
            char body[384] = {0};
            for (uint32_t i = 0; i < numArgs; ++i) {
                uint32_t t = pArgs[i].type & 0x1F;
                if (t == 4 || t == 5) {
                    GfxStr(pArgs, numArgs, i, body, sizeof(body));
                    if (body[0]) break;
                }
            }
            char msg[512];
            if (body[0]) {
                _snprintf(msg, sizeof(msg) - 1, "%s %s", T(STR_NEW_CHALLENGER), body);
            } else {
                _snprintf(msg, sizeof(msg) - 1, "%s", T(STR_NEW_CHALLENGER));
            }
            msg[sizeof(msg) - 1] = '\0';
            SetPhase7Summary(msg);
            SpeechSpeakUtf8(msg, true);
            return true;
        }
        if (strcmp(eventName, "eventMessageItemMove") == 0 || strcmp(eventName, "eventMessageItemMove_Auto") == 0) {
            char txt[256] = {0};
            for (uint32_t i = 0; i < numArgs; ++i) {
                uint32_t t = pArgs[i].type & 0x1F;
                if (t == 4 || t == 5) {
                    GfxStr(pArgs, numArgs, i, txt, sizeof(txt));
                    if (txt[0]) break;
                }
            }
            if (!txt[0] && numArgs >= 1) {
                int idx = GfxInt(pArgs, numArgs, 0, 0);
                KofResolveText(idx == 0 ? "UZA_OK" : "UZA_CANCEL", txt, sizeof(txt));
            }
            if (txt[0]) {
                SpeechSpeakUtf8(txt, true);
            }
            return true;
        }
        if (strcmp(eventName, "eventDecision") == 0) {
            int idx = GfxInt(pArgs, numArgs, 0, 0);
            char btn[96] = {0};
            KofResolveText(idx == 0 ? "UZA_OK" : "UZA_CANCEL", btn, sizeof(btn));
            if (btn[0]) SpeechSpeakUtf8(btn, true);
            return true;
        }
        return true;
    }

    if (StrContainsNoCase(nodeName, "online_battle_result")) {
        if (strcmp(eventName, "eventMenuOpen") == 0) {
            LogSetScene("online_battle_result");
            g_onResultGetRankPts[0] = 0; g_onResultGetRankPts[1] = 0;
            g_onResultRankUp[0] = false; g_onResultRankUp[1] = false;
            g_onResultLevelUp[0] = false; g_onResultLevelUp[1] = false;
            // Defer 140ms so exOnlineRoomMemberGetRankPoint/RankUpCheck/LevelUpCheck arrive first!
            g_onResultPendingSpeak = true;
            g_onResultOpenTick     = GetTickCount();
            return true;
        }
        if (strcmp(eventName, "SetPlayerData_Result") == 0) {
            LogSetScene("online_battle_result");
            if (!g_onResultPendingSpeak) {
                g_onResultPendingSpeak = true;
                g_onResultOpenTick     = GetTickCount();
            }
            return true;
        }
        if (strcmp(eventName, "eventMenuClose") == 0 || strcmp(eventName, "exitScene") == 0) {
            g_onResultPendingSpeak = false;
            return true;
        }
        return true;
    }

    return true;
}

} // namespace

// ============================================================================
// Public Entry Points
// ============================================================================
void Phase7Reset() {
    memset(g_custGrid, 0, sizeof(g_custGrid));
    memset(g_custGridEx, 0, sizeof(g_custGridEx));
    g_custCharSelOpen = false;
    g_custCurRow = 0; g_custCurCol = 0;

    memset(g_custPanels, 0, sizeof(g_custPanels));
    memset(g_custPanelCount, 0, sizeof(g_custPanelCount));
    g_custStagingCount = 0;
    memset(g_custPageRgb, 0, sizeof(g_custPageRgb));
    g_custPageCount = 0; g_custCurPage = 0;
    g_custTitle[0] = '\0';
    g_custPendingColorSelect = false; g_custPendingSelectIdx = 0; g_custPendingSelectTick = 0;

    memset(g_iconUnlocked, 0, sizeof(g_iconUnlocked));
    memset(g_iconUnlockedKnown, 0, sizeof(g_iconUnlockedKnown));
    g_iconTotalCount = kProfileIconCount;
    g_iconOwnerId = -1; g_iconOpenRate = -1; g_iconRateSpoken = false;

    g_profMsgOwnerId = -1; g_profMsgPendingId = -1; g_profMsgSetTick = 0;
    g_profMsgPending = false;

    memset(&g_prec, 0, sizeof(g_prec));
    memset(&g_crec, 0, sizeof(g_crec));

    memset(g_rankScoreNames, 0, sizeof(g_rankScoreNames));
    memset(g_rankScoreVals, 0, sizeof(g_rankScoreVals));
    memset(g_rankBattleWins, 0, sizeof(g_rankBattleWins));
    memset(g_rankBattleNames, 0, sizeof(g_rankBattleNames));
    memset(g_rankTaScores, 0, sizeof(g_rankTaScores));

    g_replayMaxPage = 1; g_replayCurPage = 0; g_replayItemCount = 0;
    g_onlineMenuCount = 0; g_onlineMenuOpen = false; g_onlineRowCount = 0; g_onlineCurRow = 0;
    g_onlineScreenMode = 0;
    g_onlineScreenTitle[0] = '\0';
    g_onRoomName[0] = '\0'; g_onRoomHost[0] = '\0';
    memset(g_onMemberName, 0, sizeof(g_onMemberName));
    memset(g_onMemberWin, 0, sizeof(g_onMemberWin));
    memset(g_onMemberLose, 0, sizeof(g_onMemberLose));
    memset(g_onMemberLevel, 0, sizeof(g_onMemberLevel));
    memset(g_onMemberSignal, 0, sizeof(g_onMemberSignal));
    g_onMemberCount = 0;
    memset(g_onRankName, 0, sizeof(g_onRankName));
    memset(g_onRankPoints, 0, sizeof(g_onRankPoints));
    memset(g_onRankNum, 0, sizeof(g_onRankNum));
    g_onRankPendingPos = -1;
    g_onRankPendingSpeak = false;
    g_onRankPendingTick = 0;
    memset(g_onPrevPlayerName, 0, sizeof(g_onPrevPlayerName));
    g_onPrevFightRate = -1;
    g_onPrevPendingSpeak = false;
    g_onPrevOpenTick = 0;
    g_onPrevPrepSpokenTick = 0;
    g_onResultPendingSpeak = false;
    g_onResultOpenTick = 0;
    g_p7LastSummary[0] = '\0';
    g_p7Active = false;
}

bool Phase7OnGfxEvent(const char* nodeName, const char* eventName,
                      const GFxValue* pArgs, uint32_t numArgs) {
    if (!nodeName || !eventName) return false;

    if (StrContainsNoCase(nodeName, "customize_character_select")) {
        return HandleCustomizeCharSelect(eventName, pArgs, numArgs);
    }
    if (StrContainsNoCase(nodeName, "customize.lua") || _stricmp(nodeName, "customize") == 0) {
        return HandleCustomizeEditor(eventName, pArgs, numArgs);
    }
    if (StrContainsNoCase(nodeName, "profile_icon")) {
        return HandleProfileIcon(eventName, pArgs, numArgs);
    }
    if (StrContainsNoCase(nodeName, "profile_message")) {
        return HandleProfileMessage(eventName, pArgs, numArgs);
    }
    if (StrContainsNoCase(nodeName, "playerdata_playerrecord")) {
        if (strcmp(eventName, "eventOpenMenu") == 0) {
            LogSetScene("player_record");
            memset(&g_prec, 0, sizeof(g_prec));
            g_prec.pendingSpeak = true;
            g_prec.openTick = GetTickCount();
        } else if (strcmp(eventName, "exitScene") == 0) {
            g_prec.pendingSpeak = false;
        }
        return true;
    }
    if (StrContainsNoCase(nodeName, "playerdata_charrecord")) {
        if (strcmp(eventName, "eventOpenMenu") == 0) {
            LogSetScene("char_record");
            memset(&g_crec, 0, sizeof(g_crec));
            g_crec.charId = GfxInt(pArgs, numArgs, 0, 0);
            g_crec.pendingSpeak = true;
            g_crec.openTick = GetTickCount();
        } else if (strcmp(eventName, "exitScene") == 0) {
            g_crec.pendingSpeak = false;
        }
        return true;
    }
    if (StrContainsNoCase(nodeName, "online_")) {
        return HandleOnlineScreens(nodeName, eventName, pArgs, numArgs);
    }
    if (StrContainsNoCase(nodeName, "replay_")) {
        return HandleReplayScreens(nodeName, eventName, pArgs, numArgs);
    }
    if (StrContainsNoCase(nodeName, "survival_result")) {
        return HandleSurvivalResult(eventName, pArgs, numArgs);
    }
    if (StrContainsNoCase(nodeName, "ranking.lua") || _stricmp(nodeName, "ranking") == 0) {
        return HandleOfflineRanking(eventName, pArgs, numArgs);
    }
    return false;
}

void Phase7OnExternalInterfaceResult(const char* methodName,
                                     const GFxValue* pArgs, uint32_t argCount,
                                     const GFxValue* pRetVal, const char* retStrUtf8) {
    if (!methodName || !pRetVal) return;

    // --- Profile Icons & Messages ---
    if (strcmp(methodName, "exCustomOpenIcon") == 0) {
        int id = GfxInt(pArgs, argCount, 0, -1);
        if (id >= 0 && id < kProfileIconCount) {
            g_iconUnlocked[id] = RetBool(pRetVal, false);
            g_iconUnlockedKnown[id] = true;
        }
        return;
    }
    if (strcmp(methodName, "exOwnerIconId") == 0) {
        g_iconOwnerId = RetInt(pRetVal, -1);
        return;
    }
    if (strcmp(methodName, "exProgressIconOpenRate") == 0) {
        g_iconOpenRate = RetInt(pRetVal, -1);
        return;
    }
    if (strcmp(methodName, "exOwnerMessageId") == 0) {
        g_profMsgOwnerId = RetInt(pRetVal, -1);
        return;
    }

    // --- Player Records ---
    if (strcmp(methodName, "exProgressPlayeTime") == 0) {
        if (retStrUtf8 && retStrUtf8[0]) {
            strncpy(g_prec.playTimeStr, retStrUtf8, sizeof(g_prec.playTimeStr) - 1);
            g_prec.playTimeStr[sizeof(g_prec.playTimeStr) - 1] = '\0';
        } else {
            g_prec.playTimeSec = RetInt(pRetVal, 0);
        }
        g_prec.hasPlayTime = true;
        return;
    }
    if (strcmp(methodName, "exProgressHiScore") == 0)          { g_prec.hiScore       = RetInt(pRetVal, 0); g_prec.hasHiScore = true; return; }
    if (strcmp(methodName, "exProgressBestSurvival") == 0)     { g_prec.bestSurvival  = RetInt(pRetVal, 0); g_prec.hasSurv = true; return; }
    if (strcmp(methodName, "exProgressTotalTrialCompRate") == 0){ g_prec.trialCompRate = RetInt(pRetVal, 0); g_prec.hasTrial = true; return; }
    if (strcmp(methodName, "exProgressGalleryOpenRate") == 0)  { g_prec.galleryRate   = RetInt(pRetVal, 0); g_prec.hasGal = true; return; }
    if (strcmp(methodName, "exPlayerSkillLevel") == 0)         { g_prec.skillLevel    = RetInt(pRetVal, 0); return; }
    if (strcmp(methodName, "exRankRecordWin") == 0)            { g_prec.rankWin       = RetInt(pRetVal, 0); g_prec.hasRank = true; return; }
    if (strcmp(methodName, "exRankRecordLose") == 0)           { g_prec.rankLose      = RetInt(pRetVal, 0); g_prec.hasRank = true; return; }
    if (strcmp(methodName, "exMostConsecutiveWins") == 0)      { g_prec.maxStreak     = RetInt(pRetVal, 0); g_prec.hasRank = true; return; }
    if (strcmp(methodName, "exCompleteRate") == 0)             { g_prec.completeRate  = RetInt(pRetVal, 0); return; }
    if (strcmp(methodName, "exPlayerRecordWin") == 0)          { g_prec.playerWin     = RetInt(pRetVal, 0); g_prec.hasPlayerMatch = true; return; }
    if (strcmp(methodName, "exPlayerRecordLose") == 0)         { g_prec.playerLose    = RetInt(pRetVal, 0); g_prec.hasPlayerMatch = true; return; }

    // --- Character Records ---
    if (strcmp(methodName, "exProgressTotalOfflineUsedCharacter") == 0) { g_crec.offlineUses   = RetInt(pRetVal, 0); return; }
    if (strcmp(methodName, "exProgressTimeAttack") == 0) {
        if (argCount >= 1) {
            if (retStrUtf8 && retStrUtf8[0]) {
                strncpy(g_crec.timeAttackStr, retStrUtf8, sizeof(g_crec.timeAttackStr) - 1);
                g_crec.timeAttackStr[sizeof(g_crec.timeAttackStr) - 1] = '\0';
            } else {
                g_crec.timeAttackMs = RetInt(pRetVal, 0);
            }
        } else {
            if (retStrUtf8 && retStrUtf8[0]) {
                strncpy(g_prec.timeAttackStr, retStrUtf8, sizeof(g_prec.timeAttackStr) - 1);
                g_prec.timeAttackStr[sizeof(g_prec.timeAttackStr) - 1] = '\0';
            } else {
                g_prec.timeAttackMs = RetInt(pRetVal, 0);
            }
            g_prec.hasTA = true;
        }
        return;
    }
    if (strcmp(methodName, "exProgressSurvival") == 0)                { g_crec.survival      = RetInt(pRetVal, 0); return; }
    if (strcmp(methodName, "exProgressTrialCompRate") == 0)           { g_crec.trialRate     = RetInt(pRetVal, 0); return; }
    if (strcmp(methodName, "exOnlineCharBattleCount") == 0)           { g_crec.onlineBattles = RetInt(pRetVal, 0); return; }
    if (strcmp(methodName, "exOnlineCharKoCount") == 0)               { g_crec.onlineKo      = RetInt(pRetVal, 0); return; }
    if (strcmp(methodName, "exOnlineCharPerfectWinCount") == 0)       { g_crec.onlinePerfect = RetInt(pRetVal, 0); return; }
    if (strcmp(methodName, "exOnlineCharSuperSpecialFinishCount") == 0){ g_crec.superFinish  = RetInt(pRetVal, 0); return; }
    if (strcmp(methodName, "exOnlineCharNeoMaxFinishCount") == 0)     { g_crec.neoMaxFinish  = RetInt(pRetVal, 0); return; }

    // --- Offline Rankings ---
    if (strcmp(methodName, "exScoreRankingTeamMember") == 0) {
        int i = GfxInt(pArgs, argCount, 0, -1);
        int slot = GfxInt(pArgs, argCount, 1, -1);
        if (i >= 0 && i < 10 && slot >= 0 && slot < 3) {
            g_rankScoreTeam[i][slot] = RetInt(pRetVal, -1);
        }
        return;
    }
    if (strcmp(methodName, "exScoreRankingUserName") == 0 && retStrUtf8) {
        int i = GfxInt(pArgs, argCount, 0, -1);
        if (i >= 0 && i < 10) { strncpy(g_rankScoreNames[i], retStrUtf8, 63); g_rankScoreNames[i][63] = '\0'; }
        return;
    }
    if (strcmp(methodName, "exScoreRankingScore") == 0) {
        int i = GfxInt(pArgs, argCount, 0, -1);
        if (i >= 0 && i < 10) {
            g_rankScoreVals[i] = RetInt(pRetVal, 0, retStrUtf8);
            if (i == 9 && g_pendingRankMode == 1) {
                g_pendingRankMode = 0;
                SpeakOfflineRankingSummary(1);
            }
        }
        return;
    }
    if (strcmp(methodName, "exBattleRankingUserName") == 0 && retStrUtf8) {
        int i = GfxInt(pArgs, argCount, 0, -1);
        if (i >= 0 && i < 10) { strncpy(g_rankBattleNames[i], retStrUtf8, 63); g_rankBattleNames[i][63] = '\0'; }
        return;
    }
    if (strcmp(methodName, "exBattleRankingWinCount") == 0) {
        int i = GfxInt(pArgs, argCount, 0, -1);
        if (i >= 0 && i < 10) {
            g_rankBattleWins[i] = RetInt(pRetVal, 0, retStrUtf8);
            if (i == 9 && g_pendingRankMode == 2) {
                g_pendingRankMode = 0;
                SpeakOfflineRankingSummary(2);
            }
        }
        return;
    }
    if (strcmp(methodName, "exTimeAttackRankingScore") == 0) {
        int i = GfxInt(pArgs, argCount, 0, -1);
        if (i >= 0 && i < 10) {
            g_rankTaScores[i] = RetInt(pRetVal, 0, retStrUtf8);
            if (i == 9 && g_pendingRankMode == 3) {
                g_pendingRankMode = 0;
                SpeakOfflineRankingSummary(3);
            }
        }
        return;
    }

    // --- Online Rooms / Lobby / Rankings / Pre-Fight / Results ---
    if (strcmp(methodName, "exOnlineRoomFeature_RoomName") == 0 && retStrUtf8) {
        strncpy(g_onRoomName, retStrUtf8, sizeof(g_onRoomName) - 1);
        return;
    }
    if (strcmp(methodName, "exOnlineRoomHostMemberInfo_PlayerName") == 0 && retStrUtf8) {
        strncpy(g_onRoomHost, retStrUtf8, sizeof(g_onRoomHost) - 1);
        return;
    }
    if (strcmp(methodName, "exRoomMemberCount") == 0) {
        g_onMemberCount = RetInt(pRetVal, 0);
        return;
    }
    if (strcmp(methodName, "exOnlineRoomMemberPlayerName") == 0 && retStrUtf8) {
        int i = GfxInt(pArgs, argCount, 0, -1);
        if (i >= 0 && i < 12) { strncpy(g_onMemberName[i], retStrUtf8, 95); g_onMemberName[i][95] = '\0'; }
        return;
    }
    if (strcmp(methodName, "exOnlineRoomMemberRoomInWin") == 0) {
        int i = GfxInt(pArgs, argCount, 0, -1);
        if (i >= 0 && i < 12) g_onMemberWin[i] = RetInt(pRetVal, 0);
        return;
    }
    if (strcmp(methodName, "exOnlineRoomMemberRoomInLose") == 0) {
        int i = GfxInt(pArgs, argCount, 0, -1);
        if (i >= 0 && i < 12) g_onMemberLose[i] = RetInt(pRetVal, 0);
        return;
    }
    if (strcmp(methodName, "exOnlineRoomMemberPlayerSkillLevel") == 0) {
        int i = GfxInt(pArgs, argCount, 0, -1);
        if (i >= 0 && i < 12) g_onMemberLevel[i] = RetInt(pRetVal, 0);
        return;
    }
    if (strcmp(methodName, "exOnlineRoomMemberMeasuredNetLevel") == 0) {
        int i = GfxInt(pArgs, argCount, 0, -1);
        if (i >= 0 && i < 12) g_onMemberSignal[i] = RetInt(pRetVal, 0);
        return;
    }
    if (strcmp(methodName, "exOnlineRankingAcountName") == 0 && retStrUtf8) {
        int i = GfxInt(pArgs, argCount, 0, 0) % 16;
        if (i >= 0 && i < 16) { strncpy(g_onRankName[i], retStrUtf8, 95); g_onRankName[i][95] = '\0'; }
        return;
    }
    if (strcmp(methodName, "exOnlineRankingRatingPoint") == 0) {
        int i = GfxInt(pArgs, argCount, 0, 0) % 16;
        if (i >= 0 && i < 16) g_onRankPoints[i] = RetInt(pRetVal, 0);
        return;
    }
    if (strcmp(methodName, "exPlayerName") == 0 && retStrUtf8) {
        int i = -1;
        if (pArgs && argCount >= 1 && ((pArgs[0].type & 0x1F) == 4 || (pArgs[0].type & 0x1F) == 5)) {
            char side[16];
            GfxStr(pArgs, argCount, 0, side, sizeof(side));
            if (_stricmp(side, "1P") == 0)      i = 0;
            else if (_stricmp(side, "2P") == 0) i = 1;
        } else {
            i = GfxInt(pArgs, argCount, 0, 0);
        }
        if (i >= 0 && i < 2) {
            strncpy(g_onPrevPlayerName[i], retStrUtf8, 95);
            g_onPrevPlayerName[i][95] = '\0';
        }
        return;
    }
    if (strcmp(methodName, "exFightRate") == 0) {
        g_onPrevFightRate = RetInt(pRetVal, -1);
        return;
    }
    if (strcmp(methodName, "exOnlineRoomMemberGetRankPoint") == 0) {
        int i = GfxInt(pArgs, argCount, 0, 0);
        if (i >= 0 && i < 2) g_onResultGetRankPts[i] = RetInt(pRetVal, 0);
        return;
    }
    if (strcmp(methodName, "exOnlineRoomMemberRankUpCheck") == 0) {
        int i = GfxInt(pArgs, argCount, 0, 0);
        if (i >= 0 && i < 2) g_onResultRankUp[i] = RetBool(pRetVal, false);
        return;
    }
    if (strcmp(methodName, "exOnlineRoomMemberLevelUpCheck") == 0) {
        int i = GfxInt(pArgs, argCount, 0, 0);
        if (i >= 0 && i < 2) g_onResultLevelUp[i] = RetBool(pRetVal, false);
        return;
    }
}

void Phase7Tick() {
    DWORD now = GetTickCount();

    // Fallback for Customize Color Editor if SetTabColor did not follow ItemSelect within 45ms
    if (g_custPendingColorSelect && (now - g_custPendingSelectTick) >= 45) {
        g_custPendingColorSelect = false;
        int idx  = g_custPendingSelectIdx;
        int pcnt = (g_custCurPage >= 0 && g_custCurPage < kMaxCustPages) ? g_custPanelCount[g_custCurPage] : 0;
        char msg[128];
        if (pcnt > 0) _snprintf(msg, sizeof(msg) - 1, T(STR_P7_COL_OF_FMT), idx + 1, pcnt);
        else          _snprintf(msg, sizeof(msg) - 1, T(STR_COLOR_NUM_FMT), idx + 1);
        msg[sizeof(msg) - 1] = '\0';
        SetPhase7Summary(msg);
        SpeechSpeakUtf8(msg, true);
    }

    // Debounced profile message selection (filters 1..18 fast wrap sweeps)
    if (g_profMsgPending && (now - g_profMsgSetTick) >= 55) {
        g_profMsgPending = false;
        char msg[320];
        FormatProfileMessageText(g_profMsgPendingId, msg, sizeof(msg));
        SetPhase7Summary(msg);
        SpeechSpeakUtf8(msg, true);
    }

    // Settled Online Leaderboard row (35ms after eventChangeRankItem so exOnlineRankingAcountName/RatingPoint populate first)
    if (g_onRankPendingSpeak && (now - g_onRankPendingTick) >= 35) {
        g_onRankPendingSpeak = false;
        int slot = g_onRankPendingPos;
        if (slot >= 0 && slot < 16) {
            int displayRank = (g_onRankNum[slot] > 0) ? g_onRankNum[slot] : (slot + 1);
            char msg[192];
            if (g_onRankName[slot][0]) {
                _snprintf(msg, sizeof(msg) - 1, T(STR_P7_ON_LB_POS_NAMED_FMT), displayRank, g_onRankName[slot], g_onRankPoints[slot]);
            } else {
                _snprintf(msg, sizeof(msg) - 1, T(STR_P7_ON_LB_POS_FMT), displayRank);
            }
            msg[sizeof(msg) - 1] = '\0';
            SetPhase7Summary(msg);
            SpeechSpeakUtf8(msg, true);
        }
    }

    // Settled Online Pre-Fight summary (120ms after eventMenuOpen so exFightRate + exPlayerName("1P"/"2P") arrive)
    if (g_onPrevPendingSpeak && (now - g_onPrevOpenTick) >= 120) {
        g_onPrevPendingSpeak = false;
        FlushOnlinePrevFightSummary();
    }

    // Settled Online Battle Result summary (140ms after eventMenuOpen so GetRankPoint/RankUpCheck/LevelUpCheck arrive)
    if (g_onResultPendingSpeak && (now - g_onResultOpenTick) >= 140) {
        g_onResultPendingSpeak = false;
        FlushOnlineBattleResultSummary();
    }

    // Settled Player Record summary (180ms after eventOpenMenu so all ExternalInterface queries arrive)
    if (g_prec.pendingSpeak && (now - g_prec.openTick) >= 180) {
        g_prec.pendingSpeak = false;
        FlushPlayerRecordSummary();
    }

    // Settled Character Record summary
    if (g_crec.pendingSpeak && (now - g_crec.openTick) >= 180) {
        g_crec.pendingSpeak = false;
        FlushCharRecordSummary();
    }
}

bool Phase7SpeakCurrentContext() {
    if (g_p7Active && g_p7LastSummary[0]) {
        SpeechSpeakUtf8(g_p7LastSummary, true);
        return true;
    }
    return false;
}

void Phase7ClearContext() {
    g_p7Active = false;
    g_p7LastSummary[0] = '\0';
}
