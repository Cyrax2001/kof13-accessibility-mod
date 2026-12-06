#include "combat_radar.h"
#include "audio_synth.h"
#include "speech.h"
#include "config.h"
#include "i18n.h"
#include "logger.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>

namespace {

// ============================================================================
// Verified kofxiii.exe RVAs (ImageBase = 0x00400000, ASLR-safe via exeBase)
// ============================================================================
static constexpr uintptr_t RVA_BATTLE_MGR_INIT_FLAG = 0x004320E4; // (uint8 & 1) != 0
static constexpr uintptr_t RVA_PLAYER_CTRL_ARRAY    = 0x004320A0; // PlayerController*[2]
static constexpr uintptr_t RVA_PLAYER_AI_FLAGS      = 0x003EA798; // uint32_t[2] (bit 0x02 = CrouchGuard)

// Verified PlayerSlot / IsHuman / OnlineMatching RVAs (disassembled from 0x421870, 0x422840, 0x469EC0, 0x469F30)
static constexpr uintptr_t RVA_GAMEDATA_INIT_FLAG   = 0x00432074; // (uint8 & 1) != 0
static constexpr uintptr_t RVA_PLAYER_SLOT_BASE     = 0x00431DD0; // stride 0x104 per player (+0x08=isHuman, +0x0C=pInputNode)
static constexpr uintptr_t STRIDE_PLAYER_SLOT       = 0x104;
static constexpr uintptr_t OFF_SLOT_IS_HUMAN        = 0x08;       // int32_t (1 == Human)
static constexpr uintptr_t OFF_SLOT_INPUT_NODE      = 0x0C;       // InputNode* (+0x04 = int32_t userId)

static constexpr uintptr_t RVA_ONLINE_MATCH_INIT    = 0x00432078; // (uint8 & 1) != 0
static constexpr uintptr_t RVA_ONLINE_MATCH_OBJ     = 0x003F29F0; // OnlineMatchingImpl singleton
static constexpr uintptr_t RVA_ONLINE_MATCH_VTABLE  = 0x00398414; // OnlineMatchingImpl vtable
static constexpr uintptr_t OFF_OM_IS_IDLE           = 0x1BFC;     // uint8_t (vtable[0x48])
static constexpr uintptr_t OFF_OM_SLOT0_ACTIVE      = 0x1D38;     // uint8_t (vtable[0x54])
static constexpr uintptr_t OFF_OM_SLOT1_ACTIVE      = 0x1DE8;     // uint8_t (vtable[0x54])
static constexpr uintptr_t OFF_OM_INGAME_FLAG       = 0x1DF4;     // uint8_t (vtable[0x60])
static constexpr uintptr_t OFF_OM_INGAME_STATE      = 0x1DF8;     // uint32_t (vtable[0x60])

// PlayerController offsets (disassembled from GetFighterHealth/Guard/Power/CC & SetFighterPosition)
static constexpr uintptr_t OFF_PC_AVATAR_HOLDER     = 0x38;
static constexpr uintptr_t OFF_PC_INPUT_BUF         = 0x3C; // InputHistory* (+0x4004 = idx & 0xFFF, +0x04 + idx*4 = dir bits)
static constexpr uintptr_t OFF_PC_CUR_HP            = 0x50; // int32_t
static constexpr uintptr_t OFF_PC_MAX_HP            = 0x54; // int32_t
static constexpr uintptr_t OFF_PC_MAX_GUARD         = 0x68; // int32_t
static constexpr uintptr_t OFF_PC_CUR_GUARD         = 0x6C; // float
static constexpr uintptr_t OFF_PC_MAX_CC            = 0xC0; // float (Hyper Drive max)
static constexpr uintptr_t OFF_PC_CUR_CC            = 0xC8; // float (Hyper Drive cur)
static constexpr uintptr_t OFF_PC_HD_INACTIVE_FLAG  = 0xD4; // uint8_t (0 while HD active)
static constexpr uintptr_t OFF_PC_POWER_SUB         = 0xD8; // float (0..100; reaches 100.0 at MAX stock!)
static constexpr uintptr_t OFF_PC_POWER_STOCKS      = 0xDC; // uint32_t (0..maxStock-1)
static constexpr uintptr_t OFF_PC_POWER_MAX_M1      = 0xE0; // int32_t (maxStock - 1, verified @0x4EA95B)

// AvatarHolder -> AvatarProxy -> FighterCore chain (disassembled from 0x40D260, 0x40D7A0, 0x4174B0)
static constexpr uintptr_t OFF_HOLDER_AVATAR        = 0x08;
static constexpr uintptr_t OFF_AVATAR_CORE          = 0x08;
static constexpr uintptr_t OFF_CORE_PARENT_HOLDER   = 0x18;
static constexpr uintptr_t OFF_CORE_STATE_NO        = 0xA4; // int32_t (1=Stand, 2=Crouch, 19..32=Jump)
static constexpr uintptr_t OFF_CORE_POS_X           = 0x120; // float
static constexpr uintptr_t OFF_CORE_POS_Y           = 0x124; // float (0=ground, >0=airborne)
static constexpr uintptr_t OFF_CORE_OWNER_PID       = 0x1C4; // int32_t (0=P1, 1=P2 for missiles/fighters)
static constexpr uintptr_t OFF_CORE_FLAGS           = 0x1F4; // bit 0x80 = attached to parent

// MissileController offsets (disassembled from 0x485DB0..0x485FFF)
static constexpr uintptr_t OFF_MISSILE_TYPE         = 0x24;  // int32_t (0,1,2,6,7 = jumpable/standard)
static constexpr uintptr_t OFF_MISSILE_STICKY       = 0x30;  // uint8_t (non-zero = sticky/trap)
static constexpr uintptr_t OFF_MISSILE_INACTIVE     = 0x31;  // uint8_t (non-zero = inactive/expired)

// Verified SNK Combat Judge Event ID global RVAs (exact push -> call 0x466520 -> mov [dst],eax trace)
static constexpr uintptr_t RVA_EVT_GUARD_CRUSH      = 0x003E28E0; // ガードクラッシュ
static constexpr uintptr_t RVA_EVT_AIR_CTR_UNTECH   = 0x003E28E4; // 空中カウンターダメージ受け身不可
static constexpr uintptr_t RVA_EVT_AIR_CTR          = 0x003E28E8; // 空中カウンターダメージ
static constexpr uintptr_t RVA_EVT_STAND_CTR        = 0x003E28EC; // カウンターダメージ
static constexpr uintptr_t RVA_EVT_CROUCH_CTR       = 0x003E28F0; // 屈みカウンターダメージ
static constexpr uintptr_t RVA_EVT_STUN             = 0x003E2904; // ピヨリ
static constexpr uintptr_t RVA_EVT_THROW_HIT        = 0x003E290C; // 投げヒット
static constexpr uintptr_t RVA_EVT_PROJ_GUARD       = 0x003E2930; // 飛び道具ガード
static constexpr uintptr_t RVA_EVT_GUARD_SP         = 0x003E2960; // 必ガード
static constexpr uintptr_t RVA_EVT_GUARD_HVY        = 0x003E2964; // 強ガード
static constexpr uintptr_t RVA_EVT_GUARD_LGT        = 0x003E2968; // 弱ガード
static constexpr uintptr_t RVA_EVT_GUARD_VLGT       = 0x003E296C; // 小弱ガード
static constexpr uintptr_t RVA_EVT_CGUARD_SP        = 0x003E2970; // 屈み必ガード
static constexpr uintptr_t RVA_EVT_CGUARD_HVY       = 0x003E2974; // 屈み強ガード
static constexpr uintptr_t RVA_EVT_CGUARD_LGT       = 0x003E2978; // 屈み弱ガード
static constexpr uintptr_t RVA_EVT_CGUARD_VLGT      = 0x003E297C; // 屈み小弱ガード
static constexpr uintptr_t RVA_EVT_DMG_HEAD         = 0x003E29CC; // 頭ダメージ
static constexpr uintptr_t RVA_EVT_DMG_BODY         = 0x003E29D0; // 体ダメージ
static constexpr uintptr_t RVA_EVT_DMG_CROUCH       = 0x003E29D4; // 屈みダメージ
static constexpr uintptr_t RVA_EVT_DMG_AIR          = 0x003E29D8; // 空中ダメージ
static constexpr uintptr_t RVA_EVT_DMG_AIR_UNTECH   = 0x003E29DC; // 空中ダメージ受け身不可
static constexpr uintptr_t RVA_EVT_DMG_FIRE_HEAD    = 0x003E29E0; // 炎・頭ダメージ
static constexpr uintptr_t RVA_EVT_DMG_FIRE_BODY    = 0x003E29E4; // 炎・体ダメージ
static constexpr uintptr_t RVA_EVT_DMG_FIRE_CROUCH  = 0x003E29E8; // 炎・屈みダメージ
static constexpr uintptr_t RVA_EVT_DMG_FIRE_AIR     = 0x003E29EC; // 炎・空中ダメージ
static constexpr uintptr_t RVA_EVT_DMG_GFIRE_HEAD   = 0x003E29F0; // 緑炎・頭ダメージ
static constexpr uintptr_t RVA_EVT_DMG_GFIRE_BODY   = 0x003E29F4; // 緑炎・体ダメージ
static constexpr uintptr_t RVA_EVT_DMG_GFIRE_CROUCH = 0x003E29F8; // 緑炎・屈みダメージ
static constexpr uintptr_t RVA_EVT_DMG_GFIRE_AIR    = 0x003E29FC; // 緑炎・空中ダメージ
static constexpr uintptr_t RVA_EVT_DMG_ELEC_HEAD    = 0x003E2A00; // 電気・頭ダメージ
static constexpr uintptr_t RVA_EVT_DMG_ELEC_BODY    = 0x003E2A04; // 電気・体ダメージ
static constexpr uintptr_t RVA_EVT_DMG_ELEC_CROUCH  = 0x003E2A08; // 電気・屈みダメージ
static constexpr uintptr_t RVA_EVT_DMG_ELEC_AIR     = 0x003E2A0C; // 電気・空中ダメージ

static constexpr int MAX_TRACKED_PROJS = 8;

struct TrackedProjectile {
    bool    active;
    void*   pMissile;
    int     ownerPid; // 0 = P1, 1 = P2
    float   posX;
    float   posY;
    int32_t missileType;
    bool    sticky;
    DWORD   lastSeenMs;
    DWORD   lastPulseMs;
};

static CRITICAL_SECTION  g_projCs;
static bool              g_projCsInit         = false;
static TrackedProjectile g_projs[MAX_TRACKED_PROJS];
static int               g_projLogCount       = 0;
static int               g_eventLogCount      = 0;
static int               g_stanceLogCount     = 0;
static DWORD             g_lastBlockMs[2]     = {0, 0};
static DWORD             g_lastGuardCrushMs[2]= {0, 0};
static DWORD             g_lastHitMs[2]       = {0, 0};
static DWORD             g_lastThrowMs[2]     = {0, 0};
static DWORD             g_lastStunMs[2]      = {0, 0};

enum GuardStance {
    GUARD_STANCE_NONE   = 0,
    GUARD_STANCE_STAND  = 1,
    GUARD_STANCE_CROUCH = 2
};

struct GuardStanceTracker {
    GuardStance active;
    GuardStance pending;
    DWORD       pendingSinceMs;
};

static GuardStanceTracker g_guardStance[2];

enum FighterPosture {
    POSTURE_STAND  = 0,
    POSTURE_CROUCH = 1,
    POSTURE_AIR    = 2
};

struct FighterSnapshot {
    bool     valid;
    int32_t  curHP;
    int32_t  maxHP;
    float    hpRatio;
    float    guardRatio;
    float    driveRatio;
    bool     hdActive;
    int32_t  powerStocks;
    float    powerSub;
    float    posX;
    float    posY;
    int32_t  stateNo;
    uint32_t aiFlags;
    uint32_t inputBits;
};

struct PlayerHudTracker {
    bool    initialized;
    bool    hit50;
    bool    hit25;
    bool    hitCrit;
    float   lastHpRatio;
    int32_t lastPowerStocks;
    int32_t pendingPowerStocks;
    DWORD   pendingPowerSinceMs;
    float   lastDriveRatio;
    bool    driveHit50;
    bool    driveHit100;
    bool    driveDrop75;
    bool    driveDrop50;
    bool    driveDrop25;
    bool    driveDrop0;
};

enum BattlePlayerRole {
    ROLE_LOCAL_P1  = 0, // Single local player on P1 (offline vs CPU or Online Host) -> radar tracks P2
    ROLE_LOCAL_P2  = 1, // Single local player on P2 (Versus vs CPU or Online Guest) -> radar tracks P1
    ROLE_LOCAL_2P  = 2, // 2 local human players -> radar tick OFF, symmetric projectiles
    ROLE_SPECTATOR = 3  // Replay or CPU vs CPU -> radar tick OFF, symmetric projectiles
};

static volatile LONG     g_battleActive     = 0;
static volatile LONG     g_battlePaused     = 0;
static volatile LONG     g_replayMode       = 0;
static volatile LONG     g_battleRole       = ROLE_LOCAL_P1;
static volatile LONG     g_resetRequested   = 0;
static uintptr_t         g_exeBase          = 0;

static PlayerHudTracker  g_hud[2];
static DWORD             g_gaugeQueueEndMs[2] = {0, 0};
static DWORD             g_lastTickMs       = 0;
static DWORD             g_previewMuteUntil = 0;
static DWORD             g_resumeUnmuteAt   = 0; // 350ms grace window after menu close to prevent stray ticks
static int               g_selectedCat      = 0; // 0=Radar, 1=Vida, 2=Poder, 3=HyperDrive
static float             g_refFullDist     = 0.0f; // Auto-calibrated full-screen distance
static bool              g_loggedBattleHdr = false;
static int               g_stateLogCount   = 0;
static int32_t           g_lastP2StateNo   = -1;
static FighterPosture    g_lastP2Posture   = POSTURE_STAND;

// ============================================================================
// Safe memory read helpers
// ============================================================================
static inline bool IsValidPtr(uintptr_t addr, size_t size) {
    if (addr < 0x00010000u || addr > 0x7FFF0000u) return false;
    return !IsBadReadPtr((const void*)addr, size);
}

static inline float AbsF(float v) { return v < 0.0f ? -v : v; }

static inline float ClampF(float v, float lo, float hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static bool ReadFighterWorldPos(uintptr_t pCore, float* outX, float* outY, int depth = 0) {
    if (depth > 3 || !IsValidPtr(pCore, 0x1F8)) return false;
    float x = *(const float*)(pCore + OFF_CORE_POS_X);
    float y = *(const float*)(pCore + OFF_CORE_POS_Y);

    // Sanity check for NaN / absurd values
    if (!(x > -100000.0f && x < 100000.0f) || !(y > -100000.0f && y < 100000.0f)) {
        return false;
    }

    uint8_t flags = *(const uint8_t*)(pCore + OFF_CORE_FLAGS);
    if ((flags & 0x80) != 0) {
        uintptr_t pParentHolder = *(const uintptr_t*)(pCore + OFF_CORE_PARENT_HOLDER);
        if (IsValidPtr(pParentHolder, 0x10)) {
            uintptr_t pParentCore = *(const uintptr_t*)(pParentHolder + OFF_AVATAR_CORE);
            float px = 0.0f, py = 0.0f;
            if (pParentCore && pParentCore != pCore && ReadFighterWorldPos(pParentCore, &px, &py, depth + 1)) {
                x += px;
                y += py;
            }
        }
    }

    *outX = x;
    *outY = y;
    return true;
}

static bool ReadFighterSnapshot(int pid, FighterSnapshot* out) {
    memset(out, 0, sizeof(*out));
    if (!g_exeBase || (pid != 0 && pid != 1)) return false;

    uintptr_t flagAddr = g_exeBase + RVA_BATTLE_MGR_INIT_FLAG;
    if (!IsValidPtr(flagAddr, 1)) return false;
    if ((*(const uint8_t*)flagAddr & 1) == 0) return false;

    uintptr_t arrAddr = g_exeBase + RVA_PLAYER_CTRL_ARRAY + (uintptr_t)pid * 4;
    if (!IsValidPtr(arrAddr, 4)) return false;
    uintptr_t pPlayer = *(const uintptr_t*)arrAddr;
    if (!IsValidPtr(pPlayer, 0xE8)) return false;

    int32_t curHP = *(const int32_t*)(pPlayer + OFF_PC_CUR_HP);
    int32_t maxHP = *(const int32_t*)(pPlayer + OFF_PC_MAX_HP);
    if (maxHP <= 0 || maxHP > 100000) return false;
    if (curHP < 0) curHP = 0;

    int32_t maxGuard = *(const int32_t*)(pPlayer + OFF_PC_MAX_GUARD);
    float   curGuard = *(const float*)(pPlayer + OFF_PC_CUR_GUARD);
    float   maxCC    = *(const float*)(pPlayer + OFF_PC_MAX_CC);
    float   curCC    = *(const float*)(pPlayer + OFF_PC_CUR_CC);
    uint8_t hdInact  = *(const uint8_t*)(pPlayer + OFF_PC_HD_INACTIVE_FLAG);
    float   powSub   = *(const float*)(pPlayer + OFF_PC_POWER_SUB);
    int32_t powStk   = *(const int32_t*)(pPlayer + OFF_PC_POWER_STOCKS);
    int32_t maxStkM1 = *(const int32_t*)(pPlayer + OFF_PC_POWER_MAX_M1);

    uintptr_t pHolder = *(const uintptr_t*)(pPlayer + OFF_PC_AVATAR_HOLDER);
    if (!IsValidPtr(pHolder, 0x10)) return false;
    uintptr_t pAvatar = *(const uintptr_t*)(pHolder + OFF_HOLDER_AVATAR);
    if (!IsValidPtr(pAvatar, 0x10)) return false;
    uintptr_t pCore   = *(const uintptr_t*)(pAvatar + OFF_AVATAR_CORE);
    if (!IsValidPtr(pCore, 0x1F8)) return false;

    float wx = 0.0f, wy = 0.0f;
    if (!ReadFighterWorldPos(pCore, &wx, &wy)) return false;

    int32_t stateNo = *(const int32_t*)(pCore + OFF_CORE_STATE_NO);

    uint32_t aiFlags = 0;
    uintptr_t aiFlagAddr = g_exeBase + RVA_PLAYER_AI_FLAGS + (uintptr_t)pid * 4;
    if (IsValidPtr(aiFlagAddr, 4)) {
        aiFlags = *(const uint32_t*)aiFlagAddr;
    }

    // Live 8-way directional input bits from PlayerController->InputHistory (+0x3C) (verified from live log):
    //   0x01=Right, 0x02=UpRight, 0x04=Up, 0x08=UpLeft, 0x10=Left, 0x20=DownLeft, 0x40=Down, 0x80=DownRight
    uint32_t inputBits = 0;
    uintptr_t pInputBuf = *(const uintptr_t*)(pPlayer + OFF_PC_INPUT_BUF);
    if (IsValidPtr(pInputBuf + 0x4004u, 4)) {
        uint32_t idx = (*(const uint32_t*)(pInputBuf + 0x4004u)) & 0xFFFu;
        uintptr_t entryAddr = pInputBuf + 4u + (uintptr_t)idx * 4u;
        if (IsValidPtr(entryAddr, 4)) {
            inputBits = *(const uint32_t*)entryAddr;
        }
    }

    int32_t maxStk = maxStkM1 + 1;
    if (maxStk < 1) maxStk = 1;
    if (maxStk > 5) maxStk = 5;
    if (powStk < 0) powStk = 0;
    if (powStk > 5) powStk = 5;
    float clampedSub = ClampF(powSub, 0.0f, 100.0f);
    // Exact KOF XIII formula (GetPlayerPowerValue @0x4EA990):
    //   totalPower = powerBase + (powerSub / 100.0).
    // At MAX (and when set via Practice Menu), powerBase stops at (maxStock - 1) and powerSub == 100.0!
    float totalPower = (float)powStk + (clampedSub * 0.01f);
    int32_t trueStocks = (int32_t)(totalPower + 0.001f);
    if (trueStocks < 0) trueStocks = 0;
    if (trueStocks > maxStk) trueStocks = maxStk;

    out->valid       = true;
    out->curHP       = curHP;
    out->maxHP       = maxHP;
    out->hpRatio     = ClampF((float)curHP / (float)maxHP, 0.0f, 1.0f);
    out->guardRatio  = (maxGuard > 0) ? ClampF(curGuard / (float)maxGuard, 0.0f, 1.0f) : 1.0f;
    out->driveRatio  = (maxCC > 0.0f) ? ClampF(curCC / maxCC, 0.0f, 1.0f) : 0.0f;
    out->hdActive    = (hdInact == 0 && maxCC > 0.0f && curCC > 0.0f);
    out->powerStocks = trueStocks;
    out->powerSub    = clampedSub;
    out->posX        = wx;
    out->posY        = wy;
    out->stateNo     = stateNo;
    out->aiFlags     = aiFlags;
    out->inputBits   = inputBits;
    return true;
}

// ============================================================================
// Musical HUD Audio Cues (Zero screen-reader speech!)
//   P1 = Left HUD (-0.88 / -0.82), P2 = Right HUD (+0.88 / +0.82)
// ============================================================================
static inline AudioWaveType GetActiveTickWave() {
    if (g_config.combatTickWave == 1) return AUDIO_WAVE_CRYSTAL_TICK;
    if (g_config.combatTickWave == 2) return AUDIO_WAVE_WOOD_TICK;
    return AUDIO_WAVE_BRIGHT_TICK;
}

static inline float VolumeToScale(int volPercent) {
    if (volPercent <= 0) return 0.0f;
    if (volPercent >= 200) return 2.0f;
    return (float)volPercent / 100.0f;
}

static void PlayHealthCue(int pid, int level, int delayOffsetMs = 0) {
    // level: 0 = 50%, 1 = 25%, 2 = Critical (~12%, one-hit danger)
    // Sonic Family: Warm/low organic glissandos, minor-chord tension, and heartbeat sub-pulses
    // (completely distinct from bright ticks, musical Power chords, and rising Drive sweeps!)
    float vol = VolumeToScale(g_config.combatHealthVolume);
    if (vol <= 0.001f) return;

    const float pan  = (pid == 0) ? -0.88f : 0.88f;
    const float gain = ((pid == 0) ? 1.00f : 0.85f) * vol;

    if (level == 0) {
        // 50% HP: smooth warm downward fifth glissando ("half-life dip")
        AudioSynthPlayNote(AUDIO_WAVE_HEARTBEAT, 440.00f, 185, pan, gain * 0.72f, delayOffsetMs + 0,  311.13f);
        AudioSynthPlayNote(AUDIO_WAVE_HEARTBEAT, 220.00f, 200, pan, gain * 0.65f, delayOffsetMs + 0,  155.56f);
    } else if (level == 1) {
        // 25% HP: urgent descending minor-chord pulse + deeper low glissando
        AudioSynthPlayNote(AUDIO_WAVE_ALERT,     369.99f, 95,  pan, gain * 0.62f, delayOffsetMs + 0,  0.0f);
        AudioSynthPlayNote(AUDIO_WAVE_ALERT,     440.00f, 95,  pan, gain * 0.56f, delayOffsetMs + 0,  0.0f);
        AudioSynthPlayNote(AUDIO_WAVE_HEARTBEAT, 329.63f, 195, pan, gain * 0.78f, delayOffsetMs + 100, 246.94f);
        AudioSynthPlayNote(AUDIO_WAVE_HEARTBEAT, 220.00f, 205, pan, gain * 0.72f, delayOffsetMs + 100, 164.81f);
    } else {
        // Critical (~12% HP, one hit from KO): unmistakable triple organic heartbeat + tense harmonic accent
        // Beat 1
        AudioSynthPlayNote(AUDIO_WAVE_HEARTBEAT, 155.00f, 95,  pan, gain * 0.90f, delayOffsetMs + 0,   92.00f);
        AudioSynthPlayNote(AUDIO_WAVE_ALERT,     311.13f, 70,  pan, gain * 0.52f, delayOffsetMs + 0,   0.0f);
        // Beat 2
        AudioSynthPlayNote(AUDIO_WAVE_HEARTBEAT, 170.00f, 95,  pan, gain * 0.92f, delayOffsetMs + 100, 100.00f);
        AudioSynthPlayNote(AUDIO_WAVE_ALERT,     349.23f, 70,  pan, gain * 0.56f, delayOffsetMs + 100, 0.0f);
        // Beat 3 (stronger tension dyad)
        AudioSynthPlayNote(AUDIO_WAVE_HEARTBEAT, 190.00f, 130, pan, gain * 0.96f, delayOffsetMs + 200, 105.00f);
        AudioSynthPlayNote(AUDIO_WAVE_ALERT,     369.99f, 125, pan, gain * 0.55f, delayOffsetMs + 200, 0.0f);
        AudioSynthPlayNote(AUDIO_WAVE_ALERT,     392.00f, 125, pan, gain * 0.50f, delayOffsetMs + 200, 0.0f);
    }
}

static void PlayPowerStockCue(int pid, int stock, int delayOffsetMs = 0) {
    // stock in [1..5]: lush harp/bell chords that grow in BOTH pitch and harmonic richness per stock!
    if (stock < 1 || stock > 5) return;
    float vol = VolumeToScale(g_config.combatPowerVolume);
    if (vol <= 0.001f) return;

    const float pan  = (pid == 0) ? -0.82f : 0.82f;
    const float gain = ((pid == 0) ? 0.96f : 0.72f) * vol;

    switch (stock) {
        case 1:
            // Stock 1: crisp root + soft octave harmonic (C5 + C6)
            AudioSynthPlayNote(AUDIO_WAVE_HARP_CHORD, 523.25f, 190, pan, gain * 0.82f, delayOffsetMs + 0);
            AudioSynthPlayNote(AUDIO_WAVE_HARP_CHORD, 1046.50f, 160, pan, gain * 0.32f, delayOffsetMs + 0);
            break;
        case 2:
            // Stock 2: bright rolled fifth chord (D5 + A5)
            AudioSynthPlayNote(AUDIO_WAVE_HARP_CHORD, 587.33f, 195, pan, gain * 0.74f, delayOffsetMs + 0);
            AudioSynthPlayNote(AUDIO_WAVE_HARP_CHORD, 880.00f, 195, pan, gain * 0.62f, delayOffsetMs + 28);
            break;
        case 3:
            // Stock 3: warm ascending major triad chord (E5 + G#5 + B5)
            AudioSynthPlayNote(AUDIO_WAVE_HARP_CHORD, 659.25f, 200, pan, gain * 0.66f, delayOffsetMs + 0);
            AudioSynthPlayNote(AUDIO_WAVE_HARP_CHORD, 830.61f, 200, pan, gain * 0.58f, delayOffsetMs + 26);
            AudioSynthPlayNote(AUDIO_WAVE_HARP_CHORD, 987.77f, 215, pan, gain * 0.56f, delayOffsetMs + 52);
            break;
        case 4:
            // Stock 4: radiant high major triad chord (G5 + B5 + D6)
            AudioSynthPlayNote(AUDIO_WAVE_HARP_CHORD, 783.99f, 205, pan, gain * 0.66f, delayOffsetMs + 0);
            AudioSynthPlayNote(AUDIO_WAVE_HARP_CHORD, 987.77f, 205, pan, gain * 0.58f, delayOffsetMs + 26);
            AudioSynthPlayNote(AUDIO_WAVE_HARP_CHORD, 1174.66f, 230, pan, gain * 0.58f, delayOffsetMs + 52);
            break;
        case 5:
            // Stock 5 (MAX!): sparkling 5-note rolled major-9th fanfare chord (C5-G5-C6-E6-G6)
            AudioSynthPlayNote(AUDIO_WAVE_HARP_CHORD, 523.25f, 250, pan, gain * 0.54f, delayOffsetMs + 0);
            AudioSynthPlayNote(AUDIO_WAVE_HARP_CHORD, 783.99f, 250, pan, gain * 0.50f, delayOffsetMs + 22);
            AudioSynthPlayNote(AUDIO_WAVE_HARP_CHORD, 1046.50f, 260, pan, gain * 0.56f, delayOffsetMs + 44);
            AudioSynthPlayNote(AUDIO_WAVE_HARP_CHORD, 1318.51f, 270, pan, gain * 0.54f, delayOffsetMs + 66);
            AudioSynthPlayNote(AUDIO_WAVE_HARP_CHORD, 1567.98f, 290, pan, gain * 0.48f, delayOffsetMs + 88);
            break;
    }
}

static void PlayPowerStockDownCue(int pid, int remainingStock, int delayOffsetMs = 0) {
    // remainingStock in [0..4]: same harp/bell timbre as rising Power Gauge,
    // distinguished by a subtle downward glissando reflecting the remaining level!
    if (remainingStock < 0 || remainingStock > 4) return;
    float vol = VolumeToScale(g_config.combatPowerVolume);
    if (vol <= 0.001f) return;

    const float pan  = (pid == 0) ? -0.82f : 0.82f;
    const float gain = ((pid == 0) ? 0.90f : 0.68f) * vol;

    switch (remainingStock) {
        case 4:
            // Dropped to 4 stocks: gentle downward glissando on G5->F5 + B5->A5
            AudioSynthPlayNote(AUDIO_WAVE_HARP_CHORD, 783.99f, 170, pan, gain * 0.66f, delayOffsetMs + 0,  698.46f);
            AudioSynthPlayNote(AUDIO_WAVE_HARP_CHORD, 987.77f, 175, pan, gain * 0.52f, delayOffsetMs + 22, 880.00f);
            break;
        case 3:
            // Dropped to 3 stocks: gentle downward glissando on E5->D5 + G#5->F#5
            AudioSynthPlayNote(AUDIO_WAVE_HARP_CHORD, 659.25f, 170, pan, gain * 0.66f, delayOffsetMs + 0,  587.33f);
            AudioSynthPlayNote(AUDIO_WAVE_HARP_CHORD, 830.61f, 175, pan, gain * 0.52f, delayOffsetMs + 22, 739.99f);
            break;
        case 2:
            // Dropped to 2 stocks: gentle downward glissando on D5->C5 + A5->G5
            AudioSynthPlayNote(AUDIO_WAVE_HARP_CHORD, 587.33f, 170, pan, gain * 0.70f, delayOffsetMs + 0,  523.25f);
            AudioSynthPlayNote(AUDIO_WAVE_HARP_CHORD, 880.00f, 175, pan, gain * 0.52f, delayOffsetMs + 22, 783.99f);
            break;
        case 1:
            // Dropped to 1 stock: gentle downward glissando on C5->B4 + soft octave C6->B5
            AudioSynthPlayNote(AUDIO_WAVE_HARP_CHORD, 523.25f, 175, pan, gain * 0.76f, delayOffsetMs + 0,  493.88f);
            AudioSynthPlayNote(AUDIO_WAVE_HARP_CHORD, 1046.50f, 145, pan, gain * 0.28f, delayOffsetMs + 0, 987.77f);
            break;
        case 0:
            // Dropped to 0 stocks (empty): low soft downward glissando A4->F#4 + E4->C#4
            AudioSynthPlayNote(AUDIO_WAVE_HARP_CHORD, 440.00f, 185, pan, gain * 0.72f, delayOffsetMs + 0,  369.99f);
            AudioSynthPlayNote(AUDIO_WAVE_HARP_CHORD, 329.63f, 190, pan, gain * 0.54f, delayOffsetMs + 18, 277.18f);
            break;
    }
}

static void PlayDriveCue(int pid, bool isFullMax, int delayOffsetMs = 0) {
    // Hyper Drive (HD/CC) gauge: expressive rising harmonic ENERGY GLISSANDOS
    // (sounds like energy charging/surging — 0% like harp bells or low health drops!)
    float vol = VolumeToScale(g_config.combatDriveVolume);
    if (vol <= 0.001f) return;

    const float pan  = (pid == 0) ? -0.82f : 0.82f;
    const float gain = ((pid == 0) ? 0.94f : 0.70f) * vol;

    if (!isFullMax) {
        // 50% Drive (Drive Cancel ready): silky dual-harmonic octave glissando up (E4->E5 + B4->B5)
        AudioSynthPlayNote(AUDIO_WAVE_ENERGY_SWEEP, 329.63f, 210, pan, gain * 0.70f, delayOffsetMs + 0, 659.25f);
        AudioSynthPlayNote(AUDIO_WAVE_ENERGY_SWEEP, 493.88f, 210, pan, gain * 0.48f, delayOffsetMs + 0, 987.77f);
    } else {
        // 100% Drive MAX (Hyper Drive / NEO MAX ready): two-stage surging glissando blooming into a bright chord!
        AudioSynthPlayNote(AUDIO_WAVE_ENERGY_SWEEP, 369.99f, 195, pan, gain * 0.64f, delayOffsetMs + 0,   739.99f);
        AudioSynthPlayNote(AUDIO_WAVE_ENERGY_SWEEP, 554.37f, 195, pan, gain * 0.48f, delayOffsetMs + 0,   1108.73f);
        // Bloom chord at the peak of the sweep (F#5->A#5 + C#6 + F#6 shimmer)
        AudioSynthPlayNote(AUDIO_WAVE_ENERGY_SWEEP, 739.99f, 250, pan, gain * 0.56f, delayOffsetMs + 150, 1108.73f);
        AudioSynthPlayNote(AUDIO_WAVE_ENERGY_SWEEP, 1108.73f, 260, pan, gain * 0.48f, delayOffsetMs + 165, 1479.98f);
        AudioSynthPlayNote(AUDIO_WAVE_HARP_CHORD,   1479.98f, 270, pan, gain * 0.36f, delayOffsetMs + 180, 0.0f);
    }
}

static void PlayDriveDownCue(int pid, int tier, int delayOffsetMs = 0) {
    // Hyper Drive draining / spent (tier: 3=75%, 2=50%, 1=25%, 0=0% empty):
    // Same energy-sweep timbre, with a subtle downward glissando stepping lower as remaining bar drops!
    if (tier < 0 || tier > 3) return;
    float vol = VolumeToScale(g_config.combatDriveVolume);
    if (vol <= 0.001f) return;

    const float pan  = (pid == 0) ? -0.82f : 0.82f;
    const float gain = ((pid == 0) ? 0.86f : 0.64f) * vol;

    switch (tier) {
        case 3:
            // 75% remaining: crisp high downward glide (A5->F#5 + E6->C#6)
            AudioSynthPlayNote(AUDIO_WAVE_ENERGY_SWEEP, 880.00f,  145, pan, gain * 0.58f, delayOffsetMs + 0, 739.99f);
            AudioSynthPlayNote(AUDIO_WAVE_ENERGY_SWEEP, 1318.51f, 140, pan, gain * 0.36f, delayOffsetMs + 0, 1108.73f);
            break;
        case 2:
            // 50% remaining: mid downward glide (E5->C#5 + B5->G#5)
            AudioSynthPlayNote(AUDIO_WAVE_ENERGY_SWEEP, 659.25f,  155, pan, gain * 0.62f, delayOffsetMs + 0, 554.37f);
            AudioSynthPlayNote(AUDIO_WAVE_ENERGY_SWEEP, 987.77f,  150, pan, gain * 0.38f, delayOffsetMs + 0, 830.61f);
            break;
        case 1:
            // 25% remaining: low-mid downward glide (B4->G4 + F#5->D5)
            AudioSynthPlayNote(AUDIO_WAVE_ENERGY_SWEEP, 493.88f,  165, pan, gain * 0.66f, delayOffsetMs + 0, 392.00f);
            AudioSynthPlayNote(AUDIO_WAVE_ENERGY_SWEEP, 739.99f,  160, pan, gain * 0.40f, delayOffsetMs + 0, 587.33f);
            break;
        case 0:
            // 0% empty (Hyper Drive ended / fully spent): deeper closing downward glide (F#4->B3 + C#5->F#4)
            AudioSynthPlayNote(AUDIO_WAVE_ENERGY_SWEEP, 369.99f,  195, pan, gain * 0.72f, delayOffsetMs + 0, 246.94f);
            AudioSynthPlayNote(AUDIO_WAVE_ENERGY_SWEEP, 554.37f,  190, pan, gain * 0.44f, delayOffsetMs + 0, 369.99f);
            break;
    }
}

static void PlayRadarTickSample(FighterPosture posture, float heightNorm, float pan, float proximityBoost, int delayOffsetMs = 0) {
    float vol = VolumeToScale(g_config.combatRadarVolume);
    if (vol <= 0.001f) return;

    AudioWaveType wave = GetActiveTickWave();

    // Brighter, crisper pitch register with fuller 32-38ms body so it cuts cleanly through intense combat:
    //   Crouch: 370 Hz (F#4 - unmistakably low yet clear)
    //   Stand:  660 Hz (E5  - bright neutral ping)
    //   Air:    1046 .. 1480 Hz (C6 .. F#6 - sparkling high pitch rising with jump height!)
    float freqHz = 660.0f;
    int   durMs  = (wave == AUDIO_WAVE_CRYSTAL_TICK) ? 38 : 32;
    float gain   = ClampF((0.88f + proximityBoost * 0.12f) * vol, 0.0f, 2.2f);

    if (posture == POSTURE_CROUCH) {
        freqHz = 370.0f;
        durMs  = (wave == AUDIO_WAVE_CRYSTAL_TICK) ? 40 : 35;
        gain   = ClampF(gain * 1.05f, 0.0f, 2.2f);
    } else if (posture == POSTURE_AIR) {
        freqHz = 1046.5f + ClampF(heightNorm, 0.0f, 1.0f) * 430.0f;
        durMs  = (wave == AUDIO_WAVE_CRYSTAL_TICK) ? 35 : 30;
    }

    AudioSynthPlayNote(wave, freqHz, durMs, pan, gain, delayOffsetMs);
}

// ============================================================================
// Block ("tack"), Hit Impact, and Flying Projectile Audio Cues (P1 & P2!)
// ============================================================================
enum BlockCueType {
    BLOCK_CUE_CROUCH        = 0, // Low dry wood/shield "tack" (impact blocked crouching)
    BLOCK_CUE_STAND         = 1, // Mid-high dry wood/shield "tack" (impact blocked standing)
    BLOCK_CUE_AIR           = 2, // High dry "tack" (impact blocked airborne)
    BLOCK_CUE_GUARDCRUSH    = 3, // Metallic shattering crack (guard crushed)
    BLOCK_CUE_STANCE_STAND  = 4, // Holding Back: crisp upward shield-raise latch (stand guard ON)
    BLOCK_CUE_STANCE_CROUCH = 5, // Holding Down-Back: crisp low upward shield-raise latch (crouch guard ON)
    BLOCK_CUE_STANCE_OFF    = 6  // Released Back: crisp downward shield-drop release (guard OFF)
};

enum HitCueType {
    HIT_CUE_GROUND   = 0, // Solid dry physical body impact (grounded hit)
    HIT_CUE_AIR      = 1, // Upward dry launch / juggle / sweep pop (air hit)
    HIT_CUE_THROW    = 2, // Short metallic clamp (throw hit)
    HIT_CUE_STUN     = 3  // Dizzy metallic warble
};

// Spatial side pan for physical combat events (blocks, hits, throws):
// Always matches where the victim actually stands relative to the other fighter
// so Radar, Projectiles, Blocks, and Hits all live in the exact same left<->right space!
static float ComputeCombatSidePan(int victimPid) {
    FighterSnapshot p1, p2;
    if (ReadFighterSnapshot(0, &p1) && ReadFighterSnapshot(1, &p2)) {
        float victimX = (victimPid == 0) ? p1.posX : p2.posX;
        float otherX  = (victimPid == 0) ? p2.posX : p1.posX;
        if (victimX < otherX - 0.5f) return -0.84f; // Victim is on the LEFT
        if (victimX > otherX + 0.5f) return  0.84f; // Victim is on the RIGHT
    }
    return (victimPid == 0) ? -0.84f : 0.84f;
}

static void PlayBlockCue(int pid, BlockCueType btype, float pan, int delayOffsetMs = 0) {
    (void)pid;
    float vol = VolumeToScale(g_config.combatBlockVolume);
    if (vol <= 0.001f) return;

    const float gain = 0.96f * vol;

    switch (btype) {
        case BLOCK_CUE_CROUCH:
            // Low dry "tack" (340 Hz tight resonant noise + short low wood click)
            AudioSynthPlayNote(AUDIO_WAVE_BLOCK_TACK, 340.0f, 36, pan, gain, delayOffsetMs);
            break;
        case BLOCK_CUE_STAND:
            // Mid-high dry "tack" (780 Hz crisp shield/wood knock)
            AudioSynthPlayNote(AUDIO_WAVE_BLOCK_TACK, 780.0f, 32, pan, gain, delayOffsetMs);
            break;
        case BLOCK_CUE_AIR:
            // High dry "tack" (1420 Hz bright crisp knock)
            AudioSynthPlayNote(AUDIO_WAVE_BLOCK_TACK, 1420.0f, 28, pan, gain, delayOffsetMs);
            break;
        case BLOCK_CUE_GUARDCRUSH:
            // Guard Crush: unmistakable shattering metallic descending crack!
            AudioSynthPlayNote(AUDIO_WAVE_METAL_CLASH, 1180.0f, 165, pan, gain,         delayOffsetMs + 0,  340.0f);
            AudioSynthPlayNote(AUDIO_WAVE_BLOCK_TACK,  520.0f,  95,  pan, gain * 0.90f, delayOffsetMs + 30, 180.0f);
            break;
        case BLOCK_CUE_STANCE_STAND:
            // Raising stand guard (holding Back): crisp short upward latch
            AudioSynthPlayNote(AUDIO_WAVE_BLOCK_TACK, 520.0f, 52, pan, gain * 0.72f, delayOffsetMs, 960.0f);
            break;
        case BLOCK_CUE_STANCE_CROUCH:
            // Raising crouch guard (holding Down-Back): crisp short low upward latch
            AudioSynthPlayNote(AUDIO_WAVE_BLOCK_TACK, 250.0f, 55, pan, gain * 0.74f, delayOffsetMs, 460.0f);
            break;
        case BLOCK_CUE_STANCE_OFF:
            // Dropping guard (releasing Back): crisp short downward release click
            AudioSynthPlayNote(AUDIO_WAVE_BLOCK_TACK, 620.0f, 48, pan, gain * 0.62f, delayOffsetMs, 240.0f);
            break;
    }
}

static void PlayHitCue(int pid, HitCueType htype, float pan, bool isCounter = false, int delayOffsetMs = 0) {
    float vol = VolumeToScale(g_config.combatHitVolume);
    if (vol <= 0.001f) return;

    const float gain = ((pid == 0) ? 0.98f : 0.90f) * vol;

    switch (htype) {
        case HIT_CUE_GROUND:
            // Grounded hit: solid dry physical punch 270 -> 95 Hz
            AudioSynthPlayNote(AUDIO_WAVE_HIT_IMPACT, 270.0f, 78, pan, gain * 0.94f, delayOffsetMs, 95.0f);
            break;
        case HIT_CUE_AIR:
            // Air / launch / sweep hit: brief dry upward pop 240 -> 680 Hz
            AudioSynthPlayNote(AUDIO_WAVE_HIT_IMPACT, 240.0f, 85, pan, gain * 0.94f, delayOffsetMs, 680.0f);
            break;
        case HIT_CUE_THROW:
            // Throw hit: distinct short metallic clamp/buzz (two quick pulses)
            AudioSynthPlayNote(AUDIO_WAVE_METAL_CLASH, 420.0f, 70, pan, gain * 0.88f, delayOffsetMs + 0,  310.0f);
            AudioSynthPlayNote(AUDIO_WAVE_METAL_CLASH, 540.0f, 90, pan, gain * 0.92f, delayOffsetMs + 65, 360.0f);
            break;
        case HIT_CUE_STUN:
            // Stun / Dizzy: distinct downward-upward metallic warble
            AudioSynthPlayNote(AUDIO_WAVE_METAL_CLASH, 740.0f, 120, pan, gain * 0.85f, delayOffsetMs + 0,   480.0f);
            AudioSynthPlayNote(AUDIO_WAVE_METAL_CLASH, 520.0f, 140, pan, gain * 0.85f, delayOffsetMs + 110, 780.0f);
            break;
    }

    if (isCounter) {
        // Sharp high metallic counter-hit accent right on top!
        AudioSynthPlayNote(AUDIO_WAVE_METAL_CLASH, 1550.0f, 75, pan, gain * 0.78f, delayOffsetMs + 10, 980.0f);
    }
}

static void PlayProjectilePulse(bool isIncoming, float posY, float pan, float urgency, int delayOffsetMs = 0) {
    float vol = VolumeToScale(g_config.combatProjectileVolume);
    if (vol <= 0.001f) return;

    // Height classification so player knows exact counterplay (jump over low wave vs block standing for air fireball!)
    //   Low / ground wave (Y <= 28):  low aerodynamic rushing sweep (360 -> 500 Hz)
    //   Mid fireball (28 < Y <= 115): mid aerodynamic rushing sweep (740 -> 960 Hz)
    //   Air fireball (Y > 115):       high aerodynamic rushing sweep (1320 -> 1640 Hz)
    float fStart = 740.0f;
    float fEnd   = 960.0f;
    if (posY <= 28.0f) {
        fStart = 360.0f;
        fEnd   = 500.0f;
    } else if (posY > 115.0f) {
        fStart = 1320.0f;
        fEnd   = 1640.0f;
    }

    // Subtle timbre offset so your own outgoing projectile (slightly softer & brighter) is distinguishable from incoming rival fireball!
    float baseGain = isIncoming ? (0.84f + 0.16f * urgency) : (0.64f + 0.14f * urgency);
    if (!isIncoming) {
        fStart *= 1.12f;
        fEnd   *= 1.12f;
    }

    int durMs = (int)(110.0f - urgency * 35.0f); // tighter/faster pulse as it gets closer
    if (durMs < 65) durMs = 65;

    AudioSynthPlayNote(AUDIO_WAVE_PROJ_WHOOSH, fStart, durMs, pan, ClampF(baseGain * vol, 0.0f, 2.2f), delayOffsetMs, fEnd);
}

static void PlayCategoryPreview(int cat) {
    if (!AudioSynthIsReady()) return;
    AudioSynthStopAll();

    // Pause live radar ticks briefly so the preview sounds are crystal clear even mid-match
    int previewDurationMs = 950;
    if (cat == 0) {
        // Radar del rival: 3 postures on the tracked rival's side (Agachado -> De pie -> Saltando)
        LONG role = InterlockedCompareExchange(&g_battleRole, 0, 0);
        float pan = (role == ROLE_LOCAL_P2) ? -0.85f : 0.85f;
        PlayRadarTickSample(POSTURE_CROUCH, 0.0f, pan, 0.5f, 0);
        PlayRadarTickSample(POSTURE_STAND,  0.0f, pan, 0.5f, 250);
        PlayRadarTickSample(POSTURE_AIR,    0.6f, pan, 0.5f, 500);
        previewDurationMs = 800;
    } else if (cat == 1) {
        // Barras de vida: all 3 alerts (50% glissando -> 25% minor drop -> Critico triple heartbeat)
        PlayHealthCue(0, 0, 0);
        PlayHealthCue(0, 1, 380);
        PlayHealthCue(0, 2, 820);
        previewDurationMs = 1300;
    } else if (cat == 2) {
        // Barra de poder: all 5 ascending harp chords (1 -> 2 -> 3 -> 4 -> 5 MAX)
        PlayPowerStockCue(0, 1, 0);
        PlayPowerStockCue(0, 2, 260);
        PlayPowerStockCue(0, 3, 540);
        PlayPowerStockCue(0, 4, 860);
        PlayPowerStockCue(0, 5, 1180);
        previewDurationMs = 1650;
    } else if (cat == 3) {
        // Barra Hyper Drive: both rising energy glissandos (50% -> 100% MAX)
        PlayDriveCue(0, false, 0);
        PlayDriveCue(0, true,  390);
        previewDurationMs = 1000;
    } else if (cat == 4) {
        // Proyectiles: low ground wave flying right->center, mid fireball right->center, air fireball right->left!
        PlayProjectilePulse(true, 5.0f,   0.90f, 0.3f, 0);
        PlayProjectilePulse(true, 5.0f,   0.35f, 0.8f, 130);
        PlayProjectilePulse(true, 65.0f,  0.85f, 0.4f, 380);
        PlayProjectilePulse(true, 65.0f,  0.20f, 0.9f, 510);
        PlayProjectilePulse(true, 160.0f, 0.80f, 0.5f, 760);
        PlayProjectilePulse(true, 160.0f, -0.20f, 0.9f, 890);
        previewDurationMs = 1150;
    } else if (cat == 5) {
        // Bloqueos:
        //   Left (J1): crouch guard ON -> stand guard ON -> guard OFF
        //   Right (J2): crouch tack -> stand tack -> air tack -> Guard Crush
        PlayBlockCue(0, BLOCK_CUE_STANCE_CROUCH, -0.84f, 0);
        PlayBlockCue(0, BLOCK_CUE_STANCE_STAND,  -0.84f, 220);
        PlayBlockCue(0, BLOCK_CUE_STANCE_OFF,    -0.84f, 440);
        PlayBlockCue(1, BLOCK_CUE_CROUCH,         0.84f, 700);
        PlayBlockCue(1, BLOCK_CUE_STAND,          0.84f, 920);
        PlayBlockCue(1, BLOCK_CUE_AIR,            0.84f, 1140);
        PlayBlockCue(1, BLOCK_CUE_GUARDCRUSH,     0.84f, 1380);
        previewDurationMs = 1700;
    } else if (cat == 6) {
        // Golpes: ground hit -> air/launch hit -> throw -> counter hit (on left side)
        PlayHitCue(0, HIT_CUE_GROUND, -0.84f, false, 0);
        PlayHitCue(0, HIT_CUE_AIR,    -0.84f, false, 240);
        PlayHitCue(0, HIT_CUE_THROW,  -0.84f, false, 500);
        PlayHitCue(0, HIT_CUE_GROUND, -0.84f, true,  780);
        previewDurationMs = 1100;
    }
    g_previewMuteUntil = GetTickCount() + (DWORD)previewDurationMs;
}

static void ResetTrackers() {
    memset(g_hud, 0, sizeof(g_hud));
    g_lastTickMs      = 0;
    g_refFullDist     = 0.0f;
    g_loggedBattleHdr = false;
    g_stateLogCount   = 0;
    g_projLogCount        = 0;
    g_eventLogCount       = 0;
    g_stanceLogCount      = 0;
    g_lastP2StateNo       = -1;
    g_lastP2Posture       = POSTURE_STAND;
    g_lastBlockMs[0]      = g_lastBlockMs[1]      = 0;
    g_lastGuardCrushMs[0] = g_lastGuardCrushMs[1] = 0;
    g_lastHitMs[0]        = g_lastHitMs[1]        = 0;
    g_lastThrowMs[0]      = g_lastThrowMs[1]      = 0;
    g_lastStunMs[0]       = g_lastStunMs[1]       = 0;
    g_gaugeQueueEndMs[0]  = g_gaugeQueueEndMs[1]  = 0;
    memset(g_guardStance, 0, sizeof(g_guardStance));
    if (g_projCsInit) {
        EnterCriticalSection(&g_projCs);
        memset(g_projs, 0, sizeof(g_projs));
        LeaveCriticalSection(&g_projCs);
    }
}

static inline uint32_t ReadGlobalEventId(uintptr_t rva) {
    if (!g_exeBase) return 0;
    uintptr_t addr = g_exeBase + rva;
    if (!IsValidPtr(addr, 4)) return 0;
    return *(const uint32_t*)addr;
}

static int ResolveAvatarOwnerPid(void* pAvatar) {
    if (!pAvatar || !g_exeBase) return -1;
    uintptr_t flagAddr = g_exeBase + RVA_BATTLE_MGR_INIT_FLAG;
    if (!IsValidPtr(flagAddr, 1) || ((*(const uint8_t*)flagAddr) & 1) == 0) return -1;

    for (int pid = 0; pid < 2; ++pid) {
        uintptr_t arrAddr = g_exeBase + RVA_PLAYER_CTRL_ARRAY + (uintptr_t)pid * 4;
        if (!IsValidPtr(arrAddr, 4)) continue;
        uintptr_t pPlayer = *(const uintptr_t*)arrAddr;
        if (!IsValidPtr(pPlayer, 0x40)) continue;
        uintptr_t pHolder = *(const uintptr_t*)(pPlayer + OFF_PC_AVATAR_HOLDER);
        if (!IsValidPtr(pHolder, 0x10)) continue;
        void* pAv = *(void* const*)(pHolder + OFF_HOLDER_AVATAR);
        if (pAv == pAvatar) return pid;
    }
    return -1;
}

static void UpdateTrackedProjectilesAudio(const FighterSnapshot& p1, const FighterSnapshot& p2, DWORD now) {
    if (!g_projCsInit || g_config.combatProjectileVolume <= 0) return;
    if (p1.curHP <= 0 || p2.curHP <= 0) return;
    if (g_previewMuteUntil != 0 && (int32_t)(now - g_previewMuteUntil) < 0) return;
    if (g_resumeUnmuteAt   != 0 && (int32_t)(now - g_resumeUnmuteAt)   < 0) return;

    float refHalf = (g_refFullDist > 1.0f) ? (g_refFullDist * 0.55f) : 450.0f;

    EnterCriticalSection(&g_projCs);
    for (int i = 0; i < MAX_TRACKED_PROJS; ++i) {
        TrackedProjectile& pr = g_projs[i];
        if (!pr.active) continue;

        // Expire projectiles that stopped updating (hit, blocked, or left stage)
        if ((now - pr.lastSeenMs) > 95) {
            pr.active = false;
            continue;
        }

        // Spatial stereo position adapts automatically to your role:
        //   - Local P1 / Online Host:  relative to P1 (incoming P2 fireballs emphasized)
        //   - Local P2 / Online Guest: relative to P2 (incoming P1 fireballs emphasized)
        //   - Local 2P / Spectator:    symmetric around midpoint between P1 and P2 (equal clarity for both)
        LONG role = InterlockedCompareExchange(&g_battleRole, 0, 0);
        float refX = 0.5f * (p1.posX + p2.posX);
        bool isIncoming = true;
        if (role == ROLE_LOCAL_P1) {
            refX = p1.posX;
            isIncoming = (pr.ownerPid != 0);
        } else if (role == ROLE_LOCAL_P2) {
            refX = p2.posX;
            isIncoming = (pr.ownerPid != 1);
        }
        float pan = ClampF((pr.posX - refX) / refHalf, -0.96f, 0.96f);

        // Urgency based on distance to target fighter (P2's fireball -> P1; P1's fireball -> P2)
        float targetX = (pr.ownerPid == 1) ? p1.posX : p2.posX;
        float dist    = AbsF(pr.posX - targetX);
        float normD   = ClampF(dist / (refHalf * 1.6f), 0.0f, 1.0f);
        float urgency = 1.0f - normD;

        DWORD intervalMs = isIncoming
            ? (DWORD)(150.0f - urgency * 75.0f)  // Incoming / symmetric projectile: 150ms far -> 75ms point-blank
            : (DWORD)(155.0f - urgency * 60.0f); // Your outgoing projectile: 155ms -> 95ms

        if (pr.lastPulseMs == 0 || (now - pr.lastPulseMs) >= intervalMs) {
            pr.lastPulseMs = now;
            PlayProjectilePulse(isIncoming, pr.posY, pan, urgency, 0);
        }
    }
    LeaveCriticalSection(&g_projCs);
}

static int ScheduleGaugeSlot(int pid, DWORD now, int cueDurMs) {
    if (pid < 0 || pid > 1) return 0;
    int delayMs = 0;
    if (g_gaugeQueueEndMs[pid] != 0 && (int32_t)(g_gaugeQueueEndMs[pid] - now) > 0) {
        delayMs = (int)(g_gaugeQueueEndMs[pid] - now);
        if (delayMs > 650) delayMs = 650;
    }
    g_gaugeQueueEndMs[pid] = now + (DWORD)delayMs + (DWORD)cueDurMs + 35u;
    return delayMs;
}

static int GetPowerUpCueDurationMs(int stock) {
    switch (stock) {
        case 1: return 190;
        case 2: return 225;
        case 3: return 265;
        case 4: return 280;
        case 5: return 360;
        default: return 200;
    }
}

static void UpdateHudCuesForPlayer(int pid, const FighterSnapshot& s, DWORD now) {
    PlayerHudTracker& tr = g_hud[pid];

    if (!tr.initialized) {
        tr.initialized         = true;
        tr.lastHpRatio         = s.hpRatio;
        tr.hit50               = (s.hpRatio <= 0.50f);
        tr.hit25               = (s.hpRatio <= 0.25f);
        tr.hitCrit             = (s.hpRatio <= 0.12f);
        tr.lastPowerStocks     = s.powerStocks;
        tr.pendingPowerStocks  = s.powerStocks;
        tr.pendingPowerSinceMs = 0;
        tr.lastDriveRatio      = s.driveRatio;
        tr.driveHit50          = (s.driveRatio >= 0.50f);
        tr.driveHit100         = (s.driveRatio >= 0.995f);
        tr.driveDrop75         = (s.driveRatio <= 0.75f);
        tr.driveDrop50         = (s.driveRatio <= 0.50f);
        tr.driveDrop25         = (s.driveRatio <= 0.25f);
        tr.driveDrop0          = (s.driveRatio <= 0.01f);
        return;
    }

    // Priority 1: Power Gauge stocks (1..5 rising = normal chords; 4..0 falling = subtle downward glissando).
    // 45ms stability debounce silently filters Practice Mode's 1-frame (16ms) INFINITE gauge dip+refill
    // while remaining imperceptible on real stock gains/spends!
    if (s.powerStocks == tr.lastPowerStocks) {
        tr.pendingPowerStocks  = s.powerStocks;
        tr.pendingPowerSinceMs = 0;
    } else {
        if (s.powerStocks != tr.pendingPowerStocks || tr.pendingPowerSinceMs == 0) {
            tr.pendingPowerStocks  = s.powerStocks;
            tr.pendingPowerSinceMs = now;
        }
        if ((now - tr.pendingPowerSinceMs) >= 45) {
            if (s.powerStocks > tr.lastPowerStocks && s.powerStocks >= 1 && s.powerStocks <= 5) {
                int delay = (g_config.combatPowerVolume > 0)
                    ? ScheduleGaugeSlot(pid, now, GetPowerUpCueDurationMs(s.powerStocks))
                    : 0;
                PlayPowerStockCue(pid, s.powerStocks, delay);
                LogEvent("COMBAT", "P%d Power stock=%d%s", pid + 1, (int)s.powerStocks,
                         delay > 0 ? " (queued)" : "");
            } else if (s.powerStocks < tr.lastPowerStocks && s.powerStocks >= 0 && s.powerStocks <= 4) {
                int delay = (g_config.combatPowerVolume > 0)
                    ? ScheduleGaugeSlot(pid, now, 205)
                    : 0;
                PlayPowerStockDownCue(pid, s.powerStocks, delay);
                LogEvent("COMBAT", "P%d Power stock DOWN=%d%s", pid + 1, (int)s.powerStocks,
                         delay > 0 ? " (queued)" : "");
            }
            tr.lastPowerStocks     = s.powerStocks;
            tr.pendingPowerStocks  = s.powerStocks;
            tr.pendingPowerSinceMs = 0;
        }
    }

    // Priority 2: Health bar thresholds (reset cleanly if HP regenerates in Practice or next fighter enters)
    if (s.hpRatio > tr.lastHpRatio + 0.08f) {
        if (s.hpRatio > 0.55f) tr.hit50   = false;
        if (s.hpRatio > 0.30f) tr.hit25   = false;
        if (s.hpRatio > 0.16f) tr.hitCrit = false;
    }

    if (s.curHP > 0) {
        // Trigger ONLY the most urgent newly crossed threshold to avoid overlapping chimes on big combos
        int newlyCrossed = -1;
        if (!tr.hitCrit && s.hpRatio <= 0.12f) {
            tr.hitCrit = true;
            tr.hit25   = true;
            tr.hit50   = true;
            newlyCrossed = 2;
        } else if (!tr.hit25 && s.hpRatio <= 0.25f) {
            tr.hit25 = true;
            tr.hit50 = true;
            newlyCrossed = 1;
        } else if (!tr.hit50 && s.hpRatio <= 0.50f) {
            tr.hit50 = true;
            newlyCrossed = 0;
        }
        if (newlyCrossed >= 0) {
            int hpDur = (newlyCrossed == 2) ? 330 : (newlyCrossed == 1 ? 305 : 200);
            int delay = (g_config.combatHealthVolume > 0)
                ? ScheduleGaugeSlot(pid, now, hpDur)
                : 0;
            PlayHealthCue(pid, newlyCrossed, delay);
            LogEvent("COMBAT", "P%d HP alert=%s (hp=%d/%d %.0f%%)",
                     pid + 1,
                     newlyCrossed == 2 ? "CRIT_1HIT" : (newlyCrossed == 1 ? "25%" : "50%"),
                     (int)s.curHP, (int)s.maxHP, (double)(s.hpRatio * 100.0f));
        }
    }
    tr.lastHpRatio = s.hpRatio;

    // Priority 3: Hyper Drive (HD/CC) Gauge:
    //    - Rising: 50% & 100% normal upward energy sweeps
    //    - Falling (Drive Cancel spend or active Hyper Drive continuous drain):
    //      75% -> 50% -> 25% -> 0% subtle downward glissandos so you hear remaining bar in real time!
    // If Power Gauge is currently in its 45ms stability debounce window, hold Hyper Drive evaluation
    // until Power settles so Power Gauge ALWAYS wins priority when both change together!
    if (tr.pendingPowerSinceMs != 0) {
        return;
    }

    if (s.driveRatio < 0.42f) tr.driveHit50  = false;
    if (s.driveRatio < 0.90f) tr.driveHit100 = false;

    if (s.driveRatio > 0.79f) tr.driveDrop75 = false;
    if (s.driveRatio > 0.54f) tr.driveDrop50 = false;
    if (s.driveRatio > 0.29f) tr.driveDrop25 = false;
    if (s.driveRatio > 0.05f) tr.driveDrop0  = false;

    if (s.driveRatio > tr.lastDriveRatio + 0.0005f) {
        if (!tr.driveHit100 && s.driveRatio >= 0.995f) {
            tr.driveHit100 = true;
            tr.driveHit50  = true;
            int delay = (g_config.combatDriveVolume > 0)
                ? ScheduleGaugeSlot(pid, now, 410)
                : 0;
            PlayDriveCue(pid, true, delay);
            LogEvent("COMBAT", "P%d HyperDrive=100%% (MAX)%s", pid + 1, delay > 0 ? " (queued)" : "");
        } else if (!tr.driveHit50 && s.driveRatio >= 0.50f) {
            tr.driveHit50 = true;
            int delay = (g_config.combatDriveVolume > 0)
                ? ScheduleGaugeSlot(pid, now, 210)
                : 0;
            PlayDriveCue(pid, false, delay);
            LogEvent("COMBAT", "P%d HyperDrive=50%%%s", pid + 1, delay > 0 ? " (queued)" : "");
        }
    } else if (s.driveRatio < tr.lastDriveRatio - 0.0005f) {
        // Trigger ONLY the lowest newly crossed threshold in this tick so sudden drops (e.g. 100%->50%) play once cleanly
        int droppedTier = -1;
        if (!tr.driveDrop0 && s.driveRatio <= 0.01f) {
            tr.driveDrop0 = tr.driveDrop25 = tr.driveDrop50 = tr.driveDrop75 = true;
            droppedTier = 0;
        } else if (!tr.driveDrop25 && s.driveRatio <= 0.25f) {
            tr.driveDrop25 = tr.driveDrop50 = tr.driveDrop75 = true;
            droppedTier = 1;
        } else if (!tr.driveDrop50 && s.driveRatio <= 0.50f) {
            tr.driveDrop50 = tr.driveDrop75 = true;
            droppedTier = 2;
        } else if (!tr.driveDrop75 && s.driveRatio <= 0.75f) {
            tr.driveDrop75 = true;
            droppedTier = 3;
        }
        if (droppedTier >= 0) {
            int hdDur = (droppedTier == 0) ? 195 : 165;
            int delay = (g_config.combatDriveVolume > 0)
                ? ScheduleGaugeSlot(pid, now, hdDur)
                : 0;
            PlayDriveDownCue(pid, droppedTier, delay);
            static const int kDropPct[4] = { 0, 25, 50, 75 };
            LogEvent("COMBAT", "P%d HyperDrive DOWN=%d%% (hdActive=%d)%s",
                     pid + 1, kDropPct[droppedTier], s.hdActive ? 1 : 0, delay > 0 ? " (queued)" : "");
        }
    }
    tr.lastDriveRatio = s.driveRatio;
}

static FighterPosture ClassifyPosture(const FighterSnapshot& s, float airThreshold) {
    // 1. Airborne / Jumping (posY strictly above ground OR explicit jump stateNos 19..32)
    if (s.posY > airThreshold) {
        return POSTURE_AIR;
    }
    if (s.stateNo >= 19 && s.stateNo <= 32) {
        return POSTURE_AIR;
    }

    // 2. Crouching (Tutorial.lua verified stateNo 2 = crouch, 3/4 = crouch transitions,
    //    plus AI OpponentCrouchGuard bit 0x02 in 0x7EA798[pid])
    if (s.stateNo == 2 || s.stateNo == 3 || s.stateNo == 4 || (s.aiFlags & 0x02u) != 0) {
        return POSTURE_CROUCH;
    }

    return POSTURE_STAND;
}

static void UpdateOpponentRadarTick(const FighterSnapshot& me, const FighterSnapshot& opp, int oppNum, DWORD now) {
    // Stop radar tick if either fighter is already KO'd, muted, in menu-resume grace window, or previewing
    if (me.curHP <= 0 || opp.curHP <= 0) return;
    if (g_config.combatRadarVolume <= 0) return;
    if (g_previewMuteUntil != 0 && (int32_t)(now - g_previewMuteUntil) < 0) return;
    if (g_resumeUnmuteAt   != 0 && (int32_t)(now - g_resumeUnmuteAt)   < 0) return;

    float dx   = opp.posX - me.posX;
    float dist = AbsF(dx);

    // Auto-calibrate stage coordinate scale on the fly (works whether units are pixels ~800 or meters ~8)
    if (g_refFullDist <= 0.001f) {
        // Typical round start spacing is ~42% of full screen width
        g_refFullDist = (dist > 0.5f) ? (dist * 2.2f) : 900.0f;
    } else if (dist > g_refFullDist) {
        g_refFullDist = dist;
    }

    float closeDist    = g_refFullDist * 0.14f;
    float farDist      = g_refFullDist * 0.95f;
    float airThreshold = g_refFullDist * 0.012f; // ~10px on 900px stage, ~0.1 on 8-unit stage
    if (airThreshold < 0.02f) airThreshold = 0.02f;

    float normDist = 0.5f;
    if (farDist > closeDist + 0.001f) {
        normDist = ClampF((dist - closeDist) / (farDist - closeDist), 0.0f, 1.0f);
    }

    // Distance -> Tick interval: 90ms (point-blank) .. 400ms (full screen)
    DWORD intervalMs = (DWORD)(90.0f + normDist * 310.0f);

    // Classify opponent posture & log initial transitions for diagnostics
    FighterPosture posture = ClassifyPosture(opp, airThreshold);
    if (opp.stateNo != g_lastP2StateNo || posture != g_lastP2Posture) {
        if (g_stateLogCount < 25) {
            LogEvent("COMBAT", "P%d state=%d posture=%s pos=(%.1f,%.1f) dx=%.1f aiFlags=0x%X",
                     oppNum, (int)opp.stateNo,
                     posture == POSTURE_AIR ? "AIR" : (posture == POSTURE_CROUCH ? "CROUCH" : "STAND"),
                     (double)opp.posX, (double)opp.posY, (double)dx, (unsigned)opp.aiFlags);
            g_stateLogCount++;
        }
        g_lastP2StateNo = opp.stateNo;
        g_lastP2Posture = posture;
    }

    if (g_lastTickMs != 0 && (now - g_lastTickMs) < intervalMs) {
        return;
    }
    g_lastTickMs = now;

    // Stereo Pan: ALWAYS clearly on the opponent's side relative to YOU!
    // Right of you -> [+0.55 .. +0.96], Left of you -> [-0.96 .. -0.55].
    // Smoothly sweeps across center only when literally overlapping (cross-up overhead).
    float deadzone = g_refFullDist * 0.035f;
    float pan = 0.0f;
    if (dx > deadzone) {
        pan = 0.55f + 0.41f * normDist;
    } else if (dx < -deadzone) {
        pan = -(0.55f + 0.41f * normDist);
    } else if (deadzone > 0.0001f) {
        pan = (dx / deadzone) * 0.55f;
    }

    float maxJumpH = g_refFullDist * 0.28f;
    float hNorm = (posture == POSTURE_AIR && maxJumpH > 0.01f)
                  ? ClampF(opp.posY / maxJumpH, 0.0f, 1.0f)
                  : 0.0f;
    PlayRadarTickSample(posture, hNorm, pan, 1.0f - normDist, 0);
}

static BattlePlayerRole DetectAndStoreBattleRole(bool forceLog) {
    bool replay = (InterlockedCompareExchange(&g_replayMode, 1, 1) == 1);
    int  p1Human = -1, p2Human = -1;
    int  p1Uid = -99, p2Uid = -99;
    bool onlineInGame = false;
    bool onlineIsHost = false;

    if (g_exeBase) {
        // 1. Read P1/P2 IsHuman & InputNode userId from verified GameData PlayerSlot structs
        uintptr_t gdFlag = g_exeBase + RVA_GAMEDATA_INIT_FLAG;
        if (IsValidPtr(gdFlag, 1) && ((*(const uint8_t*)gdFlag) & 1) != 0) {
            for (int pid = 0; pid < 2; ++pid) {
                uintptr_t slotAddr = g_exeBase + RVA_PLAYER_SLOT_BASE + (uintptr_t)pid * STRIDE_PLAYER_SLOT;
                if (IsValidPtr(slotAddr, 0x14)) {
                    int32_t h = *(const int32_t*)(slotAddr + OFF_SLOT_IS_HUMAN);
                    int32_t uid = -1;
                    uintptr_t pNode = *(const uintptr_t*)(slotAddr + OFF_SLOT_INPUT_NODE);
                    if (IsValidPtr(pNode, 0x10)) {
                        uid = *(const int32_t*)(pNode + 0x04);
                    }
                    if (pid == 0) { p1Human = (h == 1) ? 1 : 0; p1Uid = uid; }
                    else          { p2Human = (h == 1) ? 1 : 0; p2Uid = uid; }
                }
            }
        }

        // 2. Check OnlineMatchingImpl singleton (exact MatchIsInGame & MatchIsHost logic)
        uintptr_t omFlag = g_exeBase + RVA_ONLINE_MATCH_INIT;
        uintptr_t om     = g_exeBase + RVA_ONLINE_MATCH_OBJ;
        if (IsValidPtr(omFlag, 1) && ((*(const uint8_t*)omFlag) & 1) != 0 && IsValidPtr(om, 0x1E00)) {
            uintptr_t vt = *(const uintptr_t*)om;
            bool isIdle     = (*(const uint8_t*)(om + OFF_OM_IS_IDLE)) != 0;
            bool hasMembers = ((*(const uint8_t*)(om + OFF_OM_SLOT0_ACTIVE)) != 0) ||
                              ((*(const uint8_t*)(om + OFF_OM_SLOT1_ACTIVE)) != 0);
            bool inGame     = ((*(const uint8_t*)(om + OFF_OM_INGAME_FLAG)) != 0) ||
                              ((*(const uint32_t*)(om + OFF_OM_INGAME_STATE)) != 0);
            if (!isIdle && hasMembers && inGame && vt == (g_exeBase + RVA_ONLINE_MATCH_VTABLE)) {
                onlineInGame = true;
                // vtable[0x5C] = MatchIsHost() (safe on game main thread, read-only Steam lobby owner check)
                if (IsValidPtr(vt + 0x5C, 4)) {
                    typedef bool (__thiscall *MatchIsHostFn)(void*);
                    MatchIsHostFn fnIsHost = *(const MatchIsHostFn*)(vt + 0x5C);
                    if (fnIsHost) {
                        onlineIsHost = fnIsHost((void*)om);
                    }
                }
            }
        }
    }

    BattlePlayerRole role = ROLE_LOCAL_P1;
    if (replay) {
        role = ROLE_SPECTATOR;
    } else if (onlineInGame) {
        // KOF XIII Steam Edition Online: Host = 1P (slot 0), Guest = 2P (slot 1)
        role = onlineIsHost ? ROLE_LOCAL_P1 : ROLE_LOCAL_P2;
    } else if (p1Human >= 0 && p2Human >= 0) {
        if (p1Human == 1 && p2Human == 0)      role = ROLE_LOCAL_P1;
        else if (p1Human == 0 && p2Human == 1) role = ROLE_LOCAL_P2;
        else if (p1Human == 1 && p2Human == 1) role = ROLE_LOCAL_2P;
        else                                   role = ROLE_SPECTATOR;
    }

    LONG prevRole = InterlockedExchange(&g_battleRole, (LONG)role);
    if (forceLog || prevRole != (LONG)role) {
        static const char* const kRoleNames[4] = { "LOCAL_P1", "LOCAL_P2", "LOCAL_2P", "SPECTATOR" };
        LogEvent("COMBAT", "Auto-role=%s (p1Human=%d p2Human=%d p1Uid=%d p2Uid=%d online=%d isHost=%d replay=%d)",
                 kRoleNames[(int)role], p1Human, p2Human, p1Uid, p2Uid,
                 onlineInGame ? 1 : 0, onlineIsHost ? 1 : 0, replay ? 1 : 0);
    }
    return role;
}

} // namespace

void CombatRadarInit() {
    g_exeBase = (uintptr_t)GetModuleHandleW(nullptr);
    if (!g_projCsInit) {
        InitializeCriticalSection(&g_projCs);
        g_projCsInit = true;
    }
    ResetTrackers();
    InterlockedExchange(&g_battleActive, 0);
    InterlockedExchange(&g_battlePaused, 0);
    InterlockedExchange(&g_replayMode, 0);
    InterlockedExchange(&g_battleRole, ROLE_LOCAL_P1);
    InterlockedExchange(&g_resetRequested, 0);

    if (g_config.combatAudioEnabled) {
        AudioSynthSetVolume(g_config.combatAudioVolume);
        AudioSynthInit();
    } else {
        LogInfo("[COMBAT] Combat audio cues disabled in kof13_a11y.ini (CombatAudio.Enabled=0).");
    }
}

void CombatRadarShutdown() {
    InterlockedExchange(&g_battleActive, 0);
    AudioSynthShutdown();
    if (g_projCsInit) {
        DeleteCriticalSection(&g_projCs);
        g_projCsInit = false;
    }
}

void CombatRadarSetReplayMode(bool replay) {
    LONG prev = InterlockedExchange(&g_replayMode, replay ? 1 : 0);
    if (prev != (replay ? 1 : 0)) {
        LogEvent("COMBAT", "Replay mode=%d", replay ? 1 : 0);
        if (replay) {
            InterlockedExchange(&g_battleRole, ROLE_SPECTATOR);
        }
    }
}

void CombatRadarSetBattleActive(bool active) {
    LONG prev = InterlockedExchange(&g_battleActive, active ? 1 : 0);
    if (active) {
        InterlockedExchange(&g_battlePaused, 0);
        g_resumeUnmuteAt = 0;
        DetectAndStoreBattleRole(prev == 0);
        if (prev == 0) {
            InterlockedExchange(&g_resetRequested, 1);
            LogEvent("COMBAT", "Combat audio ACTIVE");
        }
    } else {
        if (prev == 1) {
            DWORD now = GetTickCount();
            if (g_previewMuteUntil == 0 || (int32_t)(now - g_previewMuteUntil) >= 0) {
                AudioSynthStopAll();
            }
            LogEvent("COMBAT", "Combat audio STOPPED");
        }
    }
}

void CombatRadarSetPaused(bool paused) {
    LONG prev = InterlockedExchange(&g_battlePaused, paused ? 1 : 0);
    if (paused) {
        DWORD now = GetTickCount();
        if (g_previewMuteUntil == 0 || (int32_t)(now - g_previewMuteUntil) >= 0) {
            AudioSynthStopAll();
        }
    } else {
        // 350ms grace delay prevents stray ticks during Practice Menu <-> Command List transitions (~210-285ms)
        g_resumeUnmuteAt = GetTickCount() + 350;
    }
    if (prev != (paused ? 1 : 0)) {
        LogEvent("COMBAT", "Combat audio %s", paused ? "PAUSED" : "RESUMED");
    }
}

void CombatRadarOnNewRound() {
    DetectAndStoreBattleRole(false);
    InterlockedExchange(&g_resetRequested, 1);
}

static void UpdateGuardStanceForPlayer(int pid, const FighterSnapshot& me, const FighterSnapshot& other, DWORD now) {
    if (g_config.combatBlockVolume <= 0) return;
    if (g_previewMuteUntil != 0 && (int32_t)(now - g_previewMuteUntil) < 0) return;
    if (g_resumeUnmuteAt   != 0 && (int32_t)(now - g_resumeUnmuteAt)   < 0) return;

    GuardStanceTracker& st = g_guardStance[pid];

    if (me.curHP <= 0 || other.curHP <= 0) {
        st.active = GUARD_STANCE_NONE;
        st.pending = GUARD_STANCE_NONE;
        return;
    }

    // If hit/thrown/knocked down, silently clear guard without playing voluntary Guard OFF over the hit cue
    bool inHurtOrKnockdown = (me.stateNo >= 110 && me.stateNo <= 135);
    if (inHurtOrKnockdown) {
        st.active = GUARD_STANCE_NONE;
        st.pending = GUARD_STANCE_NONE;
        return;
    }

    // Determine facing relative to opponent & live Back / Down-Back inputs + SNK guard bits
    // Verified live: 0x01=Right, 0x10=Left, 0x20=Down-Left, 0x40=Down, 0x80=Down-Right
    bool facingRight = (me.posX <= other.posX);
    uint32_t backBit     = facingRight ? 0x10u : 0x01u; // Left (4) if facing right, Right (6) if facing left
    uint32_t downBackBit = facingRight ? 0x20u : 0x80u; // Down-Left (1) if facing right, Down-Right (3) if facing left

    bool attacking = ((me.aiFlags & 0x10u) != 0);
    bool grounded  = (me.posY <= 12.0f);

    GuardStance desired = GUARD_STANCE_NONE;
    if (grounded && !attacking) {
        if ((me.inputBits & downBackBit) != 0 || (me.aiFlags & 0x02u) != 0) {
            desired = GUARD_STANCE_CROUCH;
        } else if ((me.inputBits & backBit) != 0 || (me.aiFlags & 0x01u) != 0) {
            desired = GUARD_STANCE_STAND;
        }
    }

    if (desired == st.active) {
        st.pending = desired;
        return;
    }

    if (desired != st.pending) {
        st.pending = desired;
        st.pendingSinceMs = now;
        return;
    }

    // 35ms confirm to enter/switch guard (avoids accidental 1-frame triggers during 214 motions),
    // 50ms confirm to exit guard (prevents chatter when sliding Stand <-> Crouch guard!)
    DWORD holdNeedMs = (desired == GUARD_STANCE_NONE) ? 50u : 35u;
    if ((now - st.pendingSinceMs) < holdNeedMs) {
        return;
    }

    st.active = desired;
    float pan = (me.posX < other.posX - 0.5f) ? -0.84f : ((me.posX > other.posX + 0.5f) ? 0.84f : (pid == 0 ? -0.84f : 0.84f));

    if (desired == GUARD_STANCE_STAND) {
        PlayBlockCue(pid, BLOCK_CUE_STANCE_STAND, pan);
        if (g_stanceLogCount < 40) {
            LogEvent("COMBAT", "P%d GUARD_STANCE=STAND_ON (inp=0x%X st=%d ai=0x%X pan=%.2f)",
                     pid + 1, (unsigned)me.inputBits, (int)me.stateNo, (unsigned)me.aiFlags, (double)pan);
            g_stanceLogCount++;
        }
    } else if (desired == GUARD_STANCE_CROUCH) {
        PlayBlockCue(pid, BLOCK_CUE_STANCE_CROUCH, pan);
        if (g_stanceLogCount < 40) {
            LogEvent("COMBAT", "P%d GUARD_STANCE=CROUCH_ON (inp=0x%X st=%d ai=0x%X pan=%.2f)",
                     pid + 1, (unsigned)me.inputBits, (int)me.stateNo, (unsigned)me.aiFlags, (double)pan);
            g_stanceLogCount++;
        }
    } else {
        PlayBlockCue(pid, BLOCK_CUE_STANCE_OFF, pan);
        if (g_stanceLogCount < 40) {
            LogEvent("COMBAT", "P%d GUARD_STANCE=OFF (inp=0x%X st=%d ai=0x%X pan=%.2f)",
                     pid + 1, (unsigned)me.inputBits, (int)me.stateNo, (unsigned)me.aiFlags, (double)pan);
            g_stanceLogCount++;
        }
    }
}

void CombatRadarTick() {
    if (!g_config.combatAudioEnabled || !AudioSynthIsReady()) return;
    if (InterlockedCompareExchange(&g_battleActive, 1, 1) != 1) return;
    if (InterlockedCompareExchange(&g_battlePaused, 1, 1) == 1) return;

    if (InterlockedExchange(&g_resetRequested, 0) == 1) {
        ResetTrackers();
    }

    FighterSnapshot p1, p2;
    if (!ReadFighterSnapshot(0, &p1) || !ReadFighterSnapshot(1, &p2)) {
        return;
    }

    if (!g_loggedBattleHdr) {
        g_loggedBattleHdr = true;
        LogEvent("COMBAT",
                 "Snapshot P1=(%.1f,%.1f st=%d hp=%d/%d pow=%d cc=%.2f) P2=(%.1f,%.1f st=%d hp=%d/%d pow=%d cc=%.2f)",
                 (double)p1.posX, (double)p1.posY, (int)p1.stateNo, (int)p1.curHP, (int)p1.maxHP,
                 (int)p1.powerStocks, (double)p1.driveRatio,
                 (double)p2.posX, (double)p2.posY, (int)p2.stateNo, (int)p2.curHP, (int)p2.maxHP,
                 (int)p2.powerStocks, (double)p2.driveRatio);
    }

    DWORD now = GetTickCount();
    if (g_config.combatHudCues) {
        UpdateHudCuesForPlayer(0, p1, now);
        UpdateHudCuesForPlayer(1, p2, now);
    }

    UpdateGuardStanceForPlayer(0, p1, p2, now);
    UpdateGuardStanceForPlayer(1, p2, p1, now);

    UpdateTrackedProjectilesAudio(p1, p2, now);

    if (g_config.combatRadarTick) {
        LONG role = InterlockedCompareExchange(&g_battleRole, 0, 0);
        if (role == ROLE_LOCAL_P1) {
            UpdateOpponentRadarTick(p1, p2, 2, now);
        } else if (role == ROLE_LOCAL_P2) {
            UpdateOpponentRadarTick(p2, p1, 1, now);
        }
        // ROLE_LOCAL_2P and ROLE_SPECTATOR: opponent radar tick is automatically suppressed!
    }
}

// ============================================================================
// Game-Thread Real-Time Hooks: Combat Judge Events (Blocks & Hits) & Projectiles
// ============================================================================
void CombatRadarOnCombatEvent(void* pAvatar, unsigned int eventId) {
    if (!eventId || !g_config.combatAudioEnabled || !AudioSynthIsReady()) return;
    if (InterlockedCompareExchange(&g_battleActive, 1, 1) != 1) return;
    if (InterlockedCompareExchange(&g_battlePaused, 1, 1) == 1) return;

    int pid = ResolveAvatarOwnerPid(pAvatar);
    if (pid < 0 || pid > 1) return;

    DWORD now = GetTickCount();
    if (g_previewMuteUntil != 0 && (int32_t)(now - g_previewMuteUntil) < 0) return;

    // Check defender airborne state for air-guard distinction
    float posY = 0.0f;
    if (IsValidPtr((uintptr_t)pAvatar, 0x10)) {
        uintptr_t pCore = *(const uintptr_t*)((uintptr_t)pAvatar + OFF_AVATAR_CORE);
        if (IsValidPtr(pCore, 0x130)) {
            posY = *(const float*)(pCore + OFF_CORE_POS_Y);
        }
    }

    auto Match = [eventId](uintptr_t rva) -> bool {
        uint32_t v = ReadGlobalEventId(rva);
        return v != 0 && v == eventId;
    };

    // 1. Guard / Block Events (BOTH P1 & P2!)
    bool isBlock = false;
    BlockCueType btype = BLOCK_CUE_STAND;
    const char* bname = nullptr;

    if (Match(RVA_EVT_GUARD_CRUSH)) {
        isBlock = true; btype = BLOCK_CUE_GUARDCRUSH; bname = "GUARD_CRUSH";
    } else if (Match(RVA_EVT_CGUARD_SP) || Match(RVA_EVT_CGUARD_HVY) ||
               Match(RVA_EVT_CGUARD_LGT) || Match(RVA_EVT_CGUARD_VLGT)) {
        isBlock = true; btype = BLOCK_CUE_CROUCH; bname = "CROUCH_GUARD";
    } else if (Match(RVA_EVT_GUARD_SP) || Match(RVA_EVT_GUARD_HVY) ||
               Match(RVA_EVT_GUARD_LGT) || Match(RVA_EVT_GUARD_VLGT)) {
        isBlock = true;
        btype = (posY > 12.0f) ? BLOCK_CUE_AIR : BLOCK_CUE_STAND;
        bname = (posY > 12.0f) ? "AIR_GUARD" : "STAND_GUARD";
    } else if (Match(RVA_EVT_PROJ_GUARD)) {
        isBlock = true;
        // Check crouch state via FighterCore stateNo if available
        bool crouching = false;
        if (IsValidPtr((uintptr_t)pAvatar, 0x10)) {
            uintptr_t pCore = *(const uintptr_t*)((uintptr_t)pAvatar + OFF_AVATAR_CORE);
            if (IsValidPtr(pCore, 0xB0)) {
                int32_t st = *(const int32_t*)(pCore + OFF_CORE_STATE_NO);
                crouching = (st == 2 || st == 3 || st == 4);
            }
        }
        btype = (posY > 12.0f) ? BLOCK_CUE_AIR : (crouching ? BLOCK_CUE_CROUCH : BLOCK_CUE_STAND);
        bname = "PROJ_GUARD";
    }

    if (isBlock) {
        bool allow = false;
        if (btype == BLOCK_CUE_GUARDCRUSH) {
            if ((now - g_lastGuardCrushMs[pid]) >= 250) {
                g_lastGuardCrushMs[pid] = now;
                allow = true;
            }
        } else if ((now - g_lastBlockMs[pid]) >= 50) {
            g_lastBlockMs[pid] = now;
            allow = true;
        }
        if (allow) {
            float pan = ComputeCombatSidePan(pid);
            PlayBlockCue(pid, btype, pan);
            if (g_eventLogCount < 150) {
                LogEvent("COMBAT", "P%d BLOCK=%s (evt=0x%X y=%.1f pan=%.2f)", pid + 1, bname, eventId, (double)posY, (double)pan);
                g_eventLogCount++;
            }
        }
        return;
    }

    // 2. Hit / Damage / Throw / Stun Events (BOTH P1 & P2!)
    bool isHit = false;
    bool isCounter = false;
    int  victimPid = pid;
    HitCueType htype = HIT_CUE_GROUND;
    const char* hname = nullptr;

    if (Match(RVA_EVT_THROW_HIT)) {
        // SNK posts THROW_HIT to the attacker's avatar -> flip so it plays on the victim's actual side!
        victimPid = 1 - pid;
        isHit = true; htype = HIT_CUE_THROW; hname = "THROW";
    } else if (Match(RVA_EVT_STUN)) {
        isHit = true; htype = HIT_CUE_STUN; hname = "STUN";
    } else if (Match(RVA_EVT_DMG_AIR) || Match(RVA_EVT_DMG_AIR_UNTECH) ||
               Match(RVA_EVT_DMG_FIRE_AIR) || Match(RVA_EVT_DMG_GFIRE_AIR) ||
               Match(RVA_EVT_DMG_ELEC_AIR)) {
        isHit = true; htype = HIT_CUE_AIR; hname = "AIR";
    } else if (Match(RVA_EVT_AIR_CTR) || Match(RVA_EVT_AIR_CTR_UNTECH)) {
        isHit = true; isCounter = true; htype = HIT_CUE_AIR; hname = "AIR_COUNTER";
    } else if (Match(RVA_EVT_DMG_CROUCH) || Match(RVA_EVT_DMG_FIRE_CROUCH) ||
               Match(RVA_EVT_DMG_GFIRE_CROUCH) || Match(RVA_EVT_DMG_ELEC_CROUCH) ||
               Match(RVA_EVT_DMG_HEAD) || Match(RVA_EVT_DMG_FIRE_HEAD) ||
               Match(RVA_EVT_DMG_GFIRE_HEAD) || Match(RVA_EVT_DMG_ELEC_HEAD) ||
               Match(RVA_EVT_DMG_BODY) || Match(RVA_EVT_DMG_FIRE_BODY) ||
               Match(RVA_EVT_DMG_GFIRE_BODY) || Match(RVA_EVT_DMG_ELEC_BODY)) {
        isHit = true; htype = HIT_CUE_GROUND; hname = "GROUND";
    } else if (Match(RVA_EVT_STAND_CTR) || Match(RVA_EVT_CROUCH_CTR)) {
        isHit = true; isCounter = true; htype = HIT_CUE_GROUND; hname = "GROUND_COUNTER";
    }

    if (isHit) {
        bool allow = false;
        if (htype == HIT_CUE_STUN) {
            if ((now - g_lastStunMs[victimPid]) >= 400) {
                g_lastStunMs[victimPid] = now;
                allow = true;
            }
        } else if (htype == HIT_CUE_THROW) {
            if ((now - g_lastThrowMs[victimPid]) >= 120) {
                g_lastThrowMs[victimPid] = now;
                allow = true;
            }
        } else if ((now - g_lastHitMs[victimPid]) >= 50) {
            g_lastHitMs[victimPid] = now;
            allow = true;
        }
        if (allow) {
            float pan = ComputeCombatSidePan(victimPid);
            PlayHitCue(victimPid, htype, pan, isCounter);
            if (g_eventLogCount < 150) {
                LogEvent("COMBAT", "P%d HIT=%s (evt=0x%X pan=%.2f)", victimPid + 1, hname, eventId, (double)pan);
                g_eventLogCount++;
            }
        }
    }
}

void CombatRadarOnMissileUpdate(void* pMissile, void* pCore) {
    if (!pMissile || !pCore || !g_projCsInit) return;
    if (!g_config.combatAudioEnabled || !AudioSynthIsReady()) return;
    if (InterlockedCompareExchange(&g_battleActive, 1, 1) != 1) return;
    if (InterlockedCompareExchange(&g_battlePaused, 1, 1) == 1) return;

    if (!IsValidPtr((uintptr_t)pMissile, 0x34) || !IsValidPtr((uintptr_t)pCore, 0x1D0)) return;
    uint8_t inactive = *(const uint8_t*)((uintptr_t)pMissile + OFF_MISSILE_INACTIVE);
    if (inactive != 0) return;

    float mx = 0.0f, my = 0.0f;
    if (!ReadFighterWorldPos((uintptr_t)pCore, &mx, &my)) return;

    int32_t ownerPid    = (*(const int32_t*)((uintptr_t)pCore + OFF_CORE_OWNER_PID)) & 1;
    int32_t missileType = *(const int32_t*)((uintptr_t)pMissile + OFF_MISSILE_TYPE);
    bool    sticky      = (*(const uint8_t*)((uintptr_t)pMissile + OFF_MISSILE_STICKY)) != 0;
    DWORD   now         = GetTickCount();

    EnterCriticalSection(&g_projCs);
    int slot = -1;
    int freeSlot = -1;
    for (int i = 0; i < MAX_TRACKED_PROJS; ++i) {
        if (g_projs[i].active && g_projs[i].pMissile == pMissile) {
            slot = i;
            break;
        }
        if (!g_projs[i].active && freeSlot < 0) {
            freeSlot = i;
        }
    }

    bool isNew = false;
    if (slot < 0) {
        slot = (freeSlot >= 0) ? freeSlot : 0;
        isNew = true;
        memset(&g_projs[slot], 0, sizeof(TrackedProjectile));
    }

    g_projs[slot].active      = true;
    g_projs[slot].pMissile    = pMissile;
    g_projs[slot].ownerPid    = ownerPid;
    g_projs[slot].posX        = mx;
    g_projs[slot].posY        = my;
    g_projs[slot].missileType = missileType;
    g_projs[slot].sticky      = sticky;
    g_projs[slot].lastSeenMs  = now;
    LeaveCriticalSection(&g_projCs);

    if (isNew && g_projLogCount < 20) {
        LogEvent("COMBAT", "Projectile NEW owner=P%d pos=(%.1f,%.1f) type=%d sticky=%d",
                 ownerPid + 1, (double)mx, (double)my, (int)missileType, sticky ? 1 : 0);
        g_projLogCount++;
    }
}

// ============================================================================
// Interactive Per-Category Volume & Timbre Controls (F2 / F3 / F4 / F5)
// ============================================================================
static constexpr int kNumAudioCategories = 7;

static const char* GetCategoryName(int cat) {
    static const StrId kIds[kNumAudioCategories] = {
        STR_CAT_RADAR, STR_CAT_HEALTH, STR_CAT_POWER, STR_CAT_DRIVE,
        STR_CAT_PROJECTILES, STR_CAT_BLOCK, STR_CAT_HIT
    };
    if (cat < 0 || cat >= kNumAudioCategories) cat = 0;
    return T(kIds[cat]);
}

static const char* GetWaveName(int wave) {
    static const StrId kIds[3] = { STR_WAVE_BRIGHT, STR_WAVE_CRYSTAL, STR_WAVE_WOOD };
    if (wave < 0 || wave > 2) wave = 0;
    return T(kIds[wave]);
}

static int* GetCategoryVolumePtr(int cat) {
    switch (cat) {
        case 0:  return &g_config.combatRadarVolume;
        case 1:  return &g_config.combatHealthVolume;
        case 2:  return &g_config.combatPowerVolume;
        case 3:  return &g_config.combatDriveVolume;
        case 4:  return &g_config.combatProjectileVolume;
        case 5:  return &g_config.combatBlockVolume;
        default: return &g_config.combatHitVolume;
    }
}

void CombatAudioCycleCategory() {
    g_selectedCat = (g_selectedCat + 1) % kNumAudioCategories;
    int vol = *GetCategoryVolumePtr(g_selectedCat);
    const char* catName = GetCategoryName(g_selectedCat);

    char msg[128];
    if (vol <= 0) {
        _snprintf(msg, sizeof(msg) - 1, T(STR_AUDIO_MUTED_FMT), catName);
    } else {
        _snprintf(msg, sizeof(msg) - 1, T(STR_AUDIO_PCT_FMT), catName, vol);
    }
    msg[sizeof(msg) - 1] = '\0';
    LogEvent("COMBAT", "Hotkey F2 category=%s vol=%d%%", catName, vol);
    SpeechSpeakUtf8(msg, true);
    PlayCategoryPreview(g_selectedCat);
}

void CombatAudioAdjustVolume(int deltaPercent) {
    int* pVol = GetCategoryVolumePtr(g_selectedCat);
    int next = *pVol + deltaPercent;
    if (next < 0) next = 0;
    if (next > 200) next = 200;
    *pVol = next;
    SaveCombatAudioConfig();
    const char* catName = GetCategoryName(g_selectedCat);

    char msg[128];
    if (next <= 0) {
        _snprintf(msg, sizeof(msg) - 1, T(STR_AUDIO_MUTED_FMT), catName);
    } else {
        _snprintf(msg, sizeof(msg) - 1, T(STR_AUDIO_PCT_FMT), catName, next);
    }
    msg[sizeof(msg) - 1] = '\0';
    LogEvent("COMBAT", "Hotkey vol adjust %s=%d%%", catName, next);
    SpeechSpeakUtf8(msg, true);
    PlayCategoryPreview(g_selectedCat);
}

void CombatAudioPreviewCurrent() {
    int vol = *GetCategoryVolumePtr(g_selectedCat);
    const char* catName = GetCategoryName(g_selectedCat);
    LogEvent("COMBAT", "Hotkey F5 preview %s vol=%d%%", catName, vol);
    if (vol <= 0) {
        char msg[128];
        _snprintf(msg, sizeof(msg) - 1, T(STR_AUDIO_IS_MUTED_FMT), catName);
        msg[sizeof(msg) - 1] = '\0';
        SpeechSpeakUtf8(msg, true);
        return;
    }
    PlayCategoryPreview(g_selectedCat);
}

void CombatAudioCycleTickWave() {
    g_config.combatTickWave = (g_config.combatTickWave + 1) % 3;
    SaveCombatAudioConfig();
    const char* waveName = GetWaveName(g_config.combatTickWave);

    char msg[128];
    _snprintf(msg, sizeof(msg) - 1, T(STR_RADAR_WAVE_FMT), waveName);
    msg[sizeof(msg) - 1] = '\0';
    LogEvent("COMBAT", "Hotkey Shift+F5 tickWave=%d (%s)", g_config.combatTickWave, waveName);
    SpeechSpeakUtf8(msg, true);
    PlayCategoryPreview(0);
}
