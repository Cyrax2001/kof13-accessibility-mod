#pragma once
#include <windows.h>
#include <stdint.h>
#include <stddef.h>

enum KofEdition {
    KOF_EDITION_UNKNOWN      = 0,
    KOF_EDITION_STEAM_2013   = 1, // KOF XIII Steam Edition (kofxiii.exe, 2013, MSVC 2010)
    KOF_EDITION_GLOBAL_MATCH = 2  // KOF XIII Global Match  (game.exe,    2025, MSVC 2019/2022)
};

struct KofHookSpec {
    uintptr_t      rva;
    const uint8_t* sig;
    size_t         sigLen;
};

struct KofOffsets {
    // 11 hooked engine functions (RVA + verified instruction-boundary prologue)
    KofHookSpec hookGfxNodeInvoke;
    KofHookSpec hookExtInterface;
    KofHookSpec hookTranslator;
    KofHookSpec hookMovieCaption;
    KofHookSpec hookBuildMissionText;
    KofHookSpec hookAvatarPostEvent;
    KofHookSpec hookMissileUpdate;
    KofHookSpec hookWmvOpen;
    KofHookSpec hookWmvPlay;
    KofHookSpec hookWmvClose;
    KofHookSpec hookSetExtRetVal;

    // GfxNode & Translator
    uintptr_t rvaTranslatorSingleton;
    uintptr_t offGfxNodeName1;
    uintptr_t offGfxNodeName2;
    uintptr_t offGfxNodeMovie;
    size_t    gfxNodeMinReadSize;

    // GameData / PlayerSlot / BattleResult
    uintptr_t rvaGameDataInitFlag;
    uintptr_t rvaPlayerSlotBase;
    uintptr_t rvaGetWinnerPlayerId;
    uintptr_t stridePlayerSlot;
    uintptr_t offSlotIsHuman;
    uintptr_t offSlotInputNode;
    uintptr_t offInputNodeUserId;
    uintptr_t offSlotTeamArray;
    uintptr_t strideSlotTeamChar;
    uintptr_t offSlotTeamCount;
    uintptr_t offSlotBonusBase;

    // BattleManager / Combat Radar / SceneAdvanceLock / OnlineMatchingImpl
    uintptr_t rvaBattleMgrInitFlag;
    uintptr_t rvaPlayerCtrlArray;
    uintptr_t rvaPlayerAiFlags;
    uintptr_t rvaSceneAdvInitFlag;
    uintptr_t rvaSceneAdvanceLock;
    uintptr_t rvaOnlineMatchInit;
    uintptr_t rvaOnlineMatchObj;
    uintptr_t rvaOnlineMatchVtable;

    // PlayerController & InputHistory offsets
    uintptr_t offPcAvatarHolder;
    uintptr_t offPcInputBuf;
    uintptr_t offInputBufIdx;
    uintptr_t offInputBufArr;
    uintptr_t offPcCurHp;
    uintptr_t offPcMaxHp;
    uintptr_t offPcMaxGuard;
    uintptr_t offPcCurGuard;
    uintptr_t offPcMaxCc;
    uintptr_t offPcCurCc;
    uintptr_t offPcHdInactive;
    uintptr_t offPcPowerSub;
    uintptr_t offPcPowerStocks;
    uintptr_t offPcPowerMaxM1;

    // AvatarHolder -> AvatarProxy -> FighterCore chain
    uintptr_t offHolderAvatar;
    uintptr_t offAvatarCore;
    uintptr_t offCoreParentHolder;
    uintptr_t offCoreStateNo;
    uintptr_t offCorePosX;
    uintptr_t offCorePosY;
    uintptr_t offCoreOwnerPid;
    uintptr_t offCoreFlags;

    // MissileController offsets
    uintptr_t offMissileType;
    uintptr_t offMissileSticky;
    uintptr_t offMissileInactive;

    // 33 SNK Combat Judge Event ID global RVAs
    uintptr_t rvaEvtGuardCrush;
    uintptr_t rvaEvtAirCtrUntech;
    uintptr_t rvaEvtAirCtr;
    uintptr_t rvaEvtStandCtr;
    uintptr_t rvaEvtCrouchCtr;
    uintptr_t rvaEvtStun;
    uintptr_t rvaEvtThrowHit;
    uintptr_t rvaEvtProjGuard;
    uintptr_t rvaEvtGuardSp;
    uintptr_t rvaEvtGuardHvy;
    uintptr_t rvaEvtGuardLgt;
    uintptr_t rvaEvtGuardVlgt;
    uintptr_t rvaEvtCguardSp;
    uintptr_t rvaEvtCguardHvy;
    uintptr_t rvaEvtCguardLgt;
    uintptr_t rvaEvtCguardVlgt;
    uintptr_t rvaEvtDmgHead;
    uintptr_t rvaEvtDmgBody;
    uintptr_t rvaEvtDmgCrouch;
    uintptr_t rvaEvtDmgAir;
    uintptr_t rvaEvtDmgAirUntech;
    uintptr_t rvaEvtDmgFireHead;
    uintptr_t rvaEvtDmgFireBody;
    uintptr_t rvaEvtDmgFireCrouch;
    uintptr_t rvaEvtDmgFireAir;
    uintptr_t rvaEvtDmgGfireHead;
    uintptr_t rvaEvtDmgGfireBody;
    uintptr_t rvaEvtDmgGfireCrouch;
    uintptr_t rvaEvtDmgGfireAir;
    uintptr_t rvaEvtDmgElecHead;
    uintptr_t rvaEvtDmgElecBody;
    uintptr_t rvaEvtDmgElecCrouch;
    uintptr_t rvaEvtDmgElecAir;
};

KofEdition        KofDetectEdition(uintptr_t exeBase);
KofEdition        KofGetEdition();
bool              KofIsGlobalMatch();
const char*       KofGetEditionName();
const KofOffsets& KofGetOffsets();

// Checks MSVC function-local static guard variable:
//   - Steam Edition (MSVC 2010): uint8_t bit-0 flag ((*(const uint8_t*)addr & 1) != 0)
//   - Global Match  (MSVC 2019/2022 thread-safe magic static): int32_t guard (v != 0 && v != -1)
bool KofIsStaticInitialized(uintptr_t exeBase, uintptr_t guardRva);
