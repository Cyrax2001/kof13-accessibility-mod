#include "kof_edition.h"
#include <string.h>

namespace {

// ============================================================================
// Steam Edition (kofxiii.exe, 2013-12-03, MSVC 2010) prologue signatures
// ============================================================================
static const uint8_t SE_SIG_GFXNODE_INVOKE[5]     = { 0x55, 0x8B, 0xEC, 0x6A, 0xFF };
static const uint8_t SE_SIG_EXT_INTERFACE[6]      = { 0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF8 };
static const uint8_t SE_SIG_TRANSLATOR[5]         = { 0x55, 0x8B, 0xEC, 0x6A, 0xFF };
static const uint8_t SE_SIG_MOVIE_CAPTION[5]      = { 0x55, 0x8B, 0xEC, 0x51, 0x53 };
static const uint8_t SE_SIG_MISSION_TEXT[5]       = { 0x55, 0x8B, 0xEC, 0x6A, 0xFF };
static const uint8_t SE_SIG_AVATAR_POST_EVT[6]    = { 0x55, 0x8B, 0xEC, 0x8B, 0x41, 0x08 };
static const uint8_t SE_SIG_MISSILE_UPDATE[6]     = { 0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF8 };
static const uint8_t SE_SIG_WMV_OPEN[5]           = { 0x55, 0x8B, 0xEC, 0x6A, 0xFF };
static const uint8_t SE_SIG_WMV_PLAY[5]           = { 0x8B, 0x41, 0x10, 0x8B, 0x08 };
static const uint8_t SE_SIG_WMV_CLOSE[5]          = { 0x55, 0x8B, 0xEC, 0x6A, 0xFF };
static const uint8_t SE_SIG_GFX_SET_EXT_RETVAL[10]= { 0x8B, 0x54, 0x24, 0x04, 0x8D, 0x81, 0xE4, 0x09, 0x00, 0x00 };

// ============================================================================
// Global Match (game.exe, 2025-07-08, MSVC 2019/2022) prologue signatures
// ============================================================================
static const uint8_t GM_SIG_GFXNODE_INVOKE[5]     = { 0x55, 0x8B, 0xEC, 0x6A, 0xFF };
static const uint8_t GM_SIG_EXT_INTERFACE[6]      = { 0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF8 };
static const uint8_t GM_SIG_TRANSLATOR[6]         = { 0x53, 0x8B, 0xDC, 0x83, 0xEC, 0x08 };
static const uint8_t GM_SIG_MOVIE_CAPTION[5]      = { 0x55, 0x8B, 0xEC, 0x6A, 0xFF };
static const uint8_t GM_SIG_MISSION_TEXT[5]       = { 0x55, 0x8B, 0xEC, 0x6A, 0xFF };
static const uint8_t GM_SIG_AVATAR_POST_EVT[6]    = { 0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF8 };
static const uint8_t GM_SIG_MISSILE_UPDATE[6]     = { 0x53, 0x8B, 0xDC, 0x83, 0xEC, 0x08 };
static const uint8_t GM_SIG_WMV_OPEN[5]           = { 0x55, 0x8B, 0xEC, 0x6A, 0xFF };
static const uint8_t GM_SIG_WMV_PLAY[6]           = { 0x8B, 0x41, 0x10, 0x50, 0x8B, 0x08 };
static const uint8_t GM_SIG_WMV_CLOSE[5]          = { 0x55, 0x8B, 0xEC, 0x6A, 0xFF };
static const uint8_t GM_SIG_GFX_SET_EXT_RETVAL[9] = { 0x55, 0x8B, 0xEC, 0x8D, 0x81, 0xE4, 0x09, 0x00, 0x00 };

static const KofOffsets kOffsetsSteam2013 = {
    // 11 function hooks
    { 0x000EA1F0, SE_SIG_GFXNODE_INVOKE,      sizeof(SE_SIG_GFXNODE_INVOKE)      },
    { 0x00138270, SE_SIG_EXT_INTERFACE,       sizeof(SE_SIG_EXT_INTERFACE)       },
    { 0x000A5770, SE_SIG_TRANSLATOR,          sizeof(SE_SIG_TRANSLATOR)          },
    { 0x000A5D40, SE_SIG_MOVIE_CAPTION,       sizeof(SE_SIG_MOVIE_CAPTION)       },
    { 0x00051B00, SE_SIG_MISSION_TEXT,        sizeof(SE_SIG_MISSION_TEXT)        },
    { 0x0000D080, SE_SIG_AVATAR_POST_EVT,     sizeof(SE_SIG_AVATAR_POST_EVT)     },
    { 0x00085E10, SE_SIG_MISSILE_UPDATE,      sizeof(SE_SIG_MISSILE_UPDATE)      },
    { 0x00120940, SE_SIG_WMV_OPEN,            sizeof(SE_SIG_WMV_OPEN)            },
    { 0x00121030, SE_SIG_WMV_PLAY,            sizeof(SE_SIG_WMV_PLAY)            },
    { 0x00120E60, SE_SIG_WMV_CLOSE,           sizeof(SE_SIG_WMV_CLOSE)           },
    { 0x00265610, SE_SIG_GFX_SET_EXT_RETVAL,  sizeof(SE_SIG_GFX_SET_EXT_RETVAL)  },

    // GfxNode & Translator
    0x00431C88, // rvaTranslatorSingleton
    0x38,       // offGfxNodeName1
    0x5C,       // offGfxNodeName2
    0x88,       // offGfxNodeMovie
    0x90,       // gfxNodeMinReadSize

    // GameData / PlayerSlot / BattleResult
    0x00432074, // rvaGameDataInitFlag
    0x00431DD0, // rvaPlayerSlotBase
    0x00020310, // rvaGetWinnerPlayerId
    0x104,      // stridePlayerSlot
    0x08,       // offSlotIsHuman
    0x0C,       // offSlotInputNode
    0x04,       // offInputNodeUserId
    0x4C,       // offSlotTeamArray (0x431E1C - 0x431DD0)
    0x1C,       // strideSlotTeamChar
    0xA0,       // offSlotTeamCount (0x4C + 0x54)
    0xC0,       // offSlotBonusBase

    // BattleManager / Combat Radar / SceneAdvanceLock / OnlineMatchingImpl
    0x004320E4, // rvaBattleMgrInitFlag
    0x004320A0, // rvaPlayerCtrlArray
    0x003EA798, // rvaPlayerAiFlags
    0x003F4998, // rvaSceneAdvInitFlag
    0x003F498C, // rvaSceneAdvanceLock
    0x00432078, // rvaOnlineMatchInit
    0x003F29F0, // rvaOnlineMatchObj
    0x00398414, // rvaOnlineMatchVtable

    // PlayerController & InputHistory
    0x38,       // offPcAvatarHolder
    0x3C,       // offPcInputBuf
    0x4004,     // offInputBufIdx
    0x04,       // offInputBufArr
    0x50,       // offPcCurHp
    0x54,       // offPcMaxHp
    0x68,       // offPcMaxGuard
    0x6C,       // offPcCurGuard
    0xC0,       // offPcMaxCc
    0xC8,       // offPcCurCc
    0xD4,       // offPcHdInactive
    0xD8,       // offPcPowerSub
    0xDC,       // offPcPowerStocks
    0xE0,       // offPcPowerMaxM1

    // AvatarHolder -> AvatarProxy -> FighterCore
    0x08,       // offHolderAvatar
    0x08,       // offAvatarCore
    0x18,       // offCoreParentHolder
    0xA4,       // offCoreStateNo
    0x120,      // offCorePosX
    0x124,      // offCorePosY
    0x1C4,      // offCoreOwnerPid
    0x1F4,      // offCoreFlags

    // MissileController
    0x24,       // offMissileType
    0x30,       // offMissileSticky
    0x31,       // offMissileInactive

    // 33 SNK Combat Judge Event IDs
    0x003E28E0, 0x003E28E4, 0x003E28E8, 0x003E28EC, 0x003E28F0, 0x003E2904, 0x003E290C, 0x003E2930,
    0x003E2960, 0x003E2964, 0x003E2968, 0x003E296C,
    0x003E2970, 0x003E2974, 0x003E2978, 0x003E297C,
    0x003E29CC, 0x003E29D0, 0x003E29D4, 0x003E29D8, 0x003E29DC,
    0x003E29E0, 0x003E29E4, 0x003E29E8, 0x003E29EC,
    0x003E29F0, 0x003E29F4, 0x003E29F8, 0x003E29FC,
    0x003E2A00, 0x003E2A04, 0x003E2A08, 0x003E2A0C
};

static const KofOffsets kOffsetsGlobalMatch = {
    // 11 function hooks
    { 0x001B4D40, GM_SIG_GFXNODE_INVOKE,      sizeof(GM_SIG_GFXNODE_INVOKE)      },
    { 0x00206A30, GM_SIG_EXT_INTERFACE,       sizeof(GM_SIG_EXT_INTERFACE)       },
    { 0x0016FA30, GM_SIG_TRANSLATOR,          sizeof(GM_SIG_TRANSLATOR)          },
    { 0x001E7470, GM_SIG_MOVIE_CAPTION,       sizeof(GM_SIG_MOVIE_CAPTION)       },
    { 0x000BE600, GM_SIG_MISSION_TEXT,        sizeof(GM_SIG_MISSION_TEXT)        },
    { 0x00047E20, GM_SIG_AVATAR_POST_EVT,     sizeof(GM_SIG_AVATAR_POST_EVT)     },
    { 0x0014AEC0, GM_SIG_MISSILE_UPDATE,      sizeof(GM_SIG_MISSILE_UPDATE)      },
    { 0x001E8890, GM_SIG_WMV_OPEN,            sizeof(GM_SIG_WMV_OPEN)            },
    { 0x001E9210, GM_SIG_WMV_PLAY,            sizeof(GM_SIG_WMV_PLAY)            },
    { 0x001E9040, GM_SIG_WMV_CLOSE,           sizeof(GM_SIG_WMV_CLOSE)           },
    { 0x003A2A50, GM_SIG_GFX_SET_EXT_RETVAL,  sizeof(GM_SIG_GFX_SET_EXT_RETVAL)  },

    // GfxNode & Translator
    0x009B73CC, // rvaTranslatorSingleton
    0x54,       // offGfxNodeName1
    0x74,       // offGfxNodeName2
    0x9C,       // offGfxNodeMovie
    0xA4,       // gfxNodeMinReadSize

    // GameData / PlayerSlot / BattleResult
    0x0099A598, // rvaGameDataInitFlag
    0x0099A218, // rvaPlayerSlotBase
    0x00090740, // rvaGetWinnerPlayerId
    0xEC,       // stridePlayerSlot
    0x08,       // offSlotIsHuman
    0x0C,       // offSlotInputNode
    0x08,       // offInputNodeUserId
    0x4C,       // offSlotTeamArray
    0x18,       // strideSlotTeamChar
    0x94,       // offSlotTeamCount
    0xAC,       // offSlotBonusBase

    // BattleManager / Combat Radar / SceneAdvanceLock / OnlineMatchingImpl
    0x009B7034, // rvaBattleMgrInitFlag
    0x009B6FE8, // rvaPlayerCtrlArray
    0x00594350, // rvaPlayerAiFlags
    0x0099E7F8, // rvaSceneAdvInitFlag
    0x0099E7EC, // rvaSceneAdvanceLock
    0x00A13058, // rvaOnlineMatchInit
    0x009E1DE8, // rvaOnlineMatchObj
    0x004BA54C, // rvaOnlineMatchVtable

    // PlayerController & InputHistory
    0x30,       // offPcAvatarHolder
    0x34,       // offPcInputBuf
    0x4008,     // offInputBufIdx
    0x08,       // offInputBufArr
    0x48,       // offPcCurHp
    0x4C,       // offPcMaxHp
    0x60,       // offPcMaxGuard
    0x64,       // offPcCurGuard
    0xB8,       // offPcMaxCc
    0xC0,       // offPcCurCc
    0xCC,       // offPcHdInactive
    0xD0,       // offPcPowerSub
    0xD4,       // offPcPowerStocks
    0xD8,       // offPcPowerMaxM1

    // AvatarHolder -> AvatarProxy -> FighterCore
    0x08,       // offHolderAvatar
    0x08,       // offAvatarCore
    0x18,       // offCoreParentHolder
    0xA0,       // offCoreStateNo
    0x11C,      // offCorePosX
    0x120,      // offCorePosY
    0x1B4,      // offCoreOwnerPid
    0x1E4,      // offCoreFlags

    // MissileController
    0x24,       // offMissileType
    0x30,       // offMissileSticky
    0x31,       // offMissileInactive

    // 33 SNK Combat Judge Event IDs (exact call 0x4d27a0 -> next mov [dst],eax in game.exe)
    0x0055D4DC, 0x0055D538, 0x0055D568, 0x0055D444, 0x0055D40C, 0x0055D450, 0x0055D478, 0x0055D4C4,
    0x0055D4AC, 0x0055D484, 0x0055D4D8, 0x0055D504,
    0x0055D4BC, 0x0055D408, 0x0055D4B8, 0x0055D41C,
    0x0055D4A8, 0x0055D4C8, 0x0055D418, 0x0055D4A4, 0x0055D414,
    0x0055D434, 0x0055D498, 0x0055D558, 0x0055D4CC,
    0x0055D48C, 0x0055D544, 0x0055D4B0, 0x0055D474,
    0x0055D4B4, 0x0055D448, 0x0055D438, 0x0055D52C
};

static KofEdition g_detectedEdition = KOF_EDITION_UNKNOWN;

static bool MatchBytesAt(uintptr_t exeBase, const KofHookSpec& spec) {
    if (!exeBase || !spec.sig || spec.sigLen == 0) return false;
    const void* p = (const void*)(exeBase + spec.rva);
    if (IsBadReadPtr(p, spec.sigLen)) return false;
    return memcmp(p, spec.sig, spec.sigLen) == 0;
}

} // namespace

KofEdition KofDetectEdition(uintptr_t exeBase) {
    if (!exeBase) exeBase = (uintptr_t)GetModuleHandleW(nullptr);
    if (!exeBase) {
        g_detectedEdition = KOF_EDITION_UNKNOWN;
        return g_detectedEdition;
    }

    // Check Global Match first using 3 distinct multi-byte code signatures
    if (MatchBytesAt(exeBase, kOffsetsGlobalMatch.hookSetExtRetVal) &&
        MatchBytesAt(exeBase, kOffsetsGlobalMatch.hookTranslator) &&
        MatchBytesAt(exeBase, kOffsetsGlobalMatch.hookGfxNodeInvoke)) {
        g_detectedEdition = KOF_EDITION_GLOBAL_MATCH;
        return g_detectedEdition;
    }

    // Check Steam Edition (2013) using 3 distinct multi-byte code signatures
    if (MatchBytesAt(exeBase, kOffsetsSteam2013.hookSetExtRetVal) &&
        MatchBytesAt(exeBase, kOffsetsSteam2013.hookAvatarPostEvent) &&
        MatchBytesAt(exeBase, kOffsetsSteam2013.hookGfxNodeInvoke)) {
        g_detectedEdition = KOF_EDITION_STEAM_2013;
        return g_detectedEdition;
    }

    g_detectedEdition = KOF_EDITION_UNKNOWN;
    return g_detectedEdition;
}

KofEdition KofGetEdition() {
    if (g_detectedEdition == KOF_EDITION_UNKNOWN) {
        KofDetectEdition((uintptr_t)GetModuleHandleW(nullptr));
    }
    return g_detectedEdition;
}

bool KofIsGlobalMatch() {
    return KofGetEdition() == KOF_EDITION_GLOBAL_MATCH;
}

const char* KofGetEditionName() {
    switch (KofGetEdition()) {
        case KOF_EDITION_GLOBAL_MATCH: return "KOF XIII Global Match (2025)";
        case KOF_EDITION_STEAM_2013:   return "KOF XIII Steam Edition (2013)";
        default:                       return "Unknown KOF XIII binary";
    }
}

const KofOffsets& KofGetOffsets() {
    return (KofGetEdition() == KOF_EDITION_GLOBAL_MATCH) ? kOffsetsGlobalMatch : kOffsetsSteam2013;
}

bool KofIsStaticInitialized(uintptr_t exeBase, uintptr_t guardRva) {
    if (!exeBase || !guardRva) return false;
    uintptr_t addr = exeBase + guardRva;
    if (KofGetEdition() == KOF_EDITION_GLOBAL_MATCH) {
        if (IsBadReadPtr((const void*)addr, 4)) return false;
        int32_t g = *(const int32_t*)addr;
        return (g != 0 && g != -1);
    }
    if (IsBadReadPtr((const void*)addr, 1)) return false;
    return ((*(const uint8_t*)addr) & 1u) != 0;
}
