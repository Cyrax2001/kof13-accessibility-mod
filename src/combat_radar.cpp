#include "combat_radar.h"
#include "kof_edition.h"
#include "audio_synth.h"
#include "speech.h"
#include "config.h"
#include "i18n.h"
#include "logger.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>

namespace {

// Edition-specific OnlineMatchingImpl field offsets (Steam Edition vs Global Match)
static constexpr uintptr_t OFF_OM_SE_IS_IDLE        = 0x1BFC; // uint8_t (vtable[0x48])
static constexpr uintptr_t OFF_OM_SE_SLOT0_ACTIVE   = 0x1D38; // uint8_t (vtable[0x54])
static constexpr uintptr_t OFF_OM_SE_SLOT1_ACTIVE   = 0x1DE8; // uint8_t (vtable[0x54])
static constexpr uintptr_t OFF_OM_SE_INGAME_FLAG    = 0x1DF4; // uint8_t (vtable[0x60])
static constexpr uintptr_t OFF_OM_SE_INGAME_STATE   = 0x1DF8; // uint32_t (vtable[0x60])
static constexpr uintptr_t VT_OM_SE_IS_HOST         = 0x5C;

static constexpr uintptr_t OFF_OM_GM_IS_IDLE        = 0x1C3C; // uint8_t != 0 when idle (vtable[0x98])
static constexpr uintptr_t OFF_OM_GM_NOT_LOBBY      = 0x1CAC; // int32_t == 0 when not in lobby mode (vtable[0xE4])
static constexpr uintptr_t OFF_OM_GM_IN_SESSION     = 0x1CF0; // uint8_t != 0 while in online match session (vtable[0xB0])
static constexpr uintptr_t OFF_OM_GM_MATCH_STATE    = 0x8F68; // uint8_t == 2 when in-game (vtable[0xB8])
static constexpr uintptr_t VT_OM_GM_IS_HOST         = 0xAC;
// Global Match local online player-side singleton (verified @0x4D4150 / @0x50F050):
//   singleton at 0xDA7918 (init guard 0xDA7998), byte at +0x14 (0xDA792C): 0 = local is P1, non-zero = local is P2
static constexpr uintptr_t RVA_GM_ONLINE_SIDE_INIT  = 0x009A7998;
static constexpr uintptr_t RVA_GM_ONLINE_SIDE_IS_P2 = 0x009A792C;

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
static float             g_stageWallHalfWidth = 789.0f; // Verified symmetric fighter corner limit across KOF XIII stages
static bool              g_wallCornerLatched[2] = { false, false }; // [0]=left wall, [1]=right wall corner-touch hysteresis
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
    const KofOffsets& off = KofGetOffsets();
    if (depth > 3 || !IsValidPtr(pCore, off.offCoreFlags + 4u)) return false;
    float x = *(const float*)(pCore + off.offCorePosX);
    float y = *(const float*)(pCore + off.offCorePosY);

    // Sanity check for NaN / absurd values
    if (!(x > -100000.0f && x < 100000.0f) || !(y > -100000.0f && y < 100000.0f)) {
        return false;
    }

    uint8_t flags = *(const uint8_t*)(pCore + off.offCoreFlags);
    if ((flags & 0x80) != 0) {
        uintptr_t pParentHolder = *(const uintptr_t*)(pCore + off.offCoreParentHolder);
        if (IsValidPtr(pParentHolder, 0x10)) {
            uintptr_t pParentCore = *(const uintptr_t*)(pParentHolder + off.offAvatarCore);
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

    const KofOffsets& off = KofGetOffsets();
    if (!KofIsStaticInitialized(g_exeBase, off.rvaBattleMgrInitFlag)) return false;

    uintptr_t arrAddr = g_exeBase + off.rvaPlayerCtrlArray + (uintptr_t)pid * 4;
    if (!IsValidPtr(arrAddr, 4)) return false;
    uintptr_t pPlayer = *(const uintptr_t*)arrAddr;
    if (!IsValidPtr(pPlayer, off.offPcPowerMaxM1 + 8u)) return false;

    int32_t curHP = *(const int32_t*)(pPlayer + off.offPcCurHp);
    int32_t maxHP = *(const int32_t*)(pPlayer + off.offPcMaxHp);
    if (maxHP <= 0 || maxHP > 100000) return false;
    if (curHP < 0) curHP = 0;

    int32_t maxGuard = *(const int32_t*)(pPlayer + off.offPcMaxGuard);
    float   curGuard = *(const float*)(pPlayer + off.offPcCurGuard);
    float   maxCC    = *(const float*)(pPlayer + off.offPcMaxCc);
    float   curCC    = *(const float*)(pPlayer + off.offPcCurCc);
    uint8_t hdInact  = *(const uint8_t*)(pPlayer + off.offPcHdInactive);
    float   powSub   = *(const float*)(pPlayer + off.offPcPowerSub);
    int32_t powStk   = *(const int32_t*)(pPlayer + off.offPcPowerStocks);
    int32_t maxStkM1 = *(const int32_t*)(pPlayer + off.offPcPowerMaxM1);

    uintptr_t pHolder = *(const uintptr_t*)(pPlayer + off.offPcAvatarHolder);
    if (!IsValidPtr(pHolder, 0x10)) return false;
    uintptr_t pAvatar = *(const uintptr_t*)(pHolder + off.offHolderAvatar);
    if (!IsValidPtr(pAvatar, 0x10)) return false;
    uintptr_t pCore   = *(const uintptr_t*)(pAvatar + off.offAvatarCore);
    if (!IsValidPtr(pCore, off.offCoreFlags + 4u)) return false;

    float wx = 0.0f, wy = 0.0f;
    if (!ReadFighterWorldPos(pCore, &wx, &wy)) return false;

    int32_t stateNo = *(const int32_t*)(pCore + off.offCoreStateNo);

    uint32_t aiFlags = 0;
    uintptr_t aiFlagAddr = g_exeBase + off.rvaPlayerAiFlags + (uintptr_t)pid * 4;
    if (IsValidPtr(aiFlagAddr, 4)) {
        aiFlags = *(const uint32_t*)aiFlagAddr;
    }

    // Live 8-way directional input bits from PlayerController->InputHistory (verified SE & GM):
    //   0x01=Right, 0x02=UpRight, 0x04=Up, 0x08=UpLeft, 0x10=Left, 0x20=DownLeft, 0x40=Down, 0x80=DownRight
    uint32_t inputBits = 0;
    uintptr_t pInputBuf = *(const uintptr_t*)(pPlayer + off.offPcInputBuf);
    if (IsValidPtr(pInputBuf + off.offInputBufIdx, 4)) {
        uint32_t idx = (*(const uint32_t*)(pInputBuf + off.offInputBufIdx)) & 0xFFFu;
        uintptr_t entryAddr = pInputBuf + off.offInputBufArr + (uintptr_t)idx * 4u;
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
    } else if (cat == 7) {
        // Paredes del escenario: blooming Gmaj9 harmonic pad gliding inward (-1.0 -> -0.20 left, +1.0 -> +0.20 right)
        // with delicate crystal corner-touch shimmer at the edge!
        float vol = ClampF((float)g_config.combatWallVolume * 0.01f, 0.0f, 2.0f);
        if (vol > 0.001f) {
            auto PlayWallSweep = [vol](float sign, int t0) {
                // Stage 1 (far): warm root + fifth hard-panned on wall ear
                AudioSynthPlayNote(AUDIO_WAVE_SINGING_BOWL, 196.00f, 440, sign * 1.00f, ClampF(0.24f * vol, 0.0f, 1.5f), t0 +   0);
                AudioSynthPlayNote(AUDIO_WAVE_SINGING_BOWL, 293.66f, 440, sign * 1.00f, ClampF(0.18f * vol, 0.0f, 1.5f), t0 +  30);
                // Stage 2 (mid): glides inward to +-0.58 while 9th (A4) & maj3rd (B4) bloom
                AudioSynthPlayNote(AUDIO_WAVE_SINGING_BOWL, 196.00f, 460, sign * 0.58f, ClampF(0.26f * vol, 0.0f, 1.5f), t0 + 260);
                AudioSynthPlayNote(AUDIO_WAVE_SINGING_BOWL, 440.00f, 460, sign * 0.58f, ClampF(0.20f * vol, 0.0f, 1.5f), t0 + 290);
                AudioSynthPlayNote(AUDIO_WAVE_SINGING_BOWL, 493.88f, 460, sign * 0.52f, ClampF(0.17f * vol, 0.0f, 1.5f), t0 + 330);
                // Stage 3 (corner): settles at +-0.20 with full chord + crystalline corner-touch shimmer (B4->D5->G5)
                AudioSynthPlayNote(AUDIO_WAVE_SINGING_BOWL, 293.66f, 520, sign * 0.20f, ClampF(0.26f * vol, 0.0f, 1.5f), t0 + 540);
                AudioSynthPlayNote(AUDIO_WAVE_HARP_CHORD,         493.88f, 260, sign * 0.22f, ClampF(0.18f * vol, 0.0f, 1.5f), t0 + 580);
                AudioSynthPlayNote(AUDIO_WAVE_HARP_CHORD,         587.33f, 300, sign * 0.20f, ClampF(0.22f * vol, 0.0f, 1.5f), t0 + 635);
                AudioSynthPlayNote(AUDIO_WAVE_HARP_CHORD,         783.99f, 380, sign * 0.18f, ClampF(0.20f * vol, 0.0f, 1.5f), t0 + 695);
            };
            PlayWallSweep(-1.0f,    0);
            PlayWallSweep( 1.0f, 1180);
        }
        previewDurationMs = 2350;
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
    g_wallCornerLatched[0] = g_wallCornerLatched[1] = false;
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
    const KofOffsets& off = KofGetOffsets();
    if (!KofIsStaticInitialized(g_exeBase, off.rvaBattleMgrInitFlag)) return -1;

    for (int pid = 0; pid < 2; ++pid) {
        uintptr_t arrAddr = g_exeBase + off.rvaPlayerCtrlArray + (uintptr_t)pid * 4;
        if (!IsValidPtr(arrAddr, 4)) continue;
        uintptr_t pPlayer = *(const uintptr_t*)arrAddr;
        if (!IsValidPtr(pPlayer, 0x40)) continue;
        uintptr_t pHolder = *(const uintptr_t*)(pPlayer + off.offPcAvatarHolder);
        if (!IsValidPtr(pHolder, 0x10)) continue;
        void* pAv = *(void* const*)(pHolder + off.offHolderAvatar);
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

// Shared online session & local side query (verified for both Steam Edition 2013 & Global Match 2025).
// Works across Character Select, Order Select, Battle, and Post-Match Result screens!
static void QueryOnlineSessionState(bool* outInSession, bool* outInBattle, int* outLocalPid, bool* outIsHost) {
    bool inSession = false;
    bool inBattle  = false;
    int  localPid  = -1;
    bool isHost    = false;

    if (!g_exeBase) g_exeBase = (uintptr_t)GetModuleHandleW(nullptr);
    if (g_exeBase) {
        const KofOffsets& off = KofGetOffsets();
        uintptr_t om = g_exeBase + off.rvaOnlineMatchObj;
        if (KofIsStaticInitialized(g_exeBase, off.rvaOnlineMatchInit)) {
            if (KofIsGlobalMatch()) {
                if (IsValidPtr(om, OFF_OM_GM_MATCH_STATE + 4u)) {
                    uintptr_t vt = *(const uintptr_t*)om;
                    if (vt == (g_exeBase + off.rvaOnlineMatchVtable)) {
                        // Exact game.exe online check (@0x448CAA, @0x48D899, @0x48DA6D):
                        //   if (isNotLobby && isIdle) -> NOT online
                        bool isNotLobby = (*(const int32_t*)(om + OFF_OM_GM_NOT_LOBBY)) == 0;
                        bool isIdle     = (*(const uint8_t*)(om + OFF_OM_GM_IS_IDLE)) != 0;
                        bool sessFlag   = (*(const uint8_t*)(om + OFF_OM_GM_IN_SESSION)) != 0;
                        bool battleFlag = (*(const uint8_t*)(om + OFF_OM_GM_MATCH_STATE)) == 2;
                        if (!(isNotLobby && isIdle) && (sessFlag || battleFlag)) {
                            inSession = true;
                            inBattle  = battleFlag;
                            // Primary local side check: pure read-only byte from game.exe @0x4D4150 (0xDA792C)
                            if (KofIsStaticInitialized(g_exeBase, RVA_GM_ONLINE_SIDE_INIT) &&
                                IsValidPtr(g_exeBase + RVA_GM_ONLINE_SIDE_IS_P2, 1)) {
                                uint8_t isP2Byte = *(const uint8_t*)(g_exeBase + RVA_GM_ONLINE_SIDE_IS_P2);
                                localPid = (isP2Byte != 0) ? 1 : 0;
                                isHost   = (localPid == 0);
                            } else if (IsValidPtr(vt + VT_OM_GM_IS_HOST, 4)) {
                                typedef bool (__thiscall *MatchIsHostFn)(void*);
                                MatchIsHostFn fnIsHost = *(const MatchIsHostFn*)(vt + VT_OM_GM_IS_HOST);
                                if (fnIsHost) {
                                    isHost   = fnIsHost((void*)om);
                                    localPid = isHost ? 0 : 1;
                                }
                            }
                        }
                    }
                }
            } else if (IsValidPtr(om, 0x1E00)) {
                uintptr_t vt = *(const uintptr_t*)om;
                bool isIdle     = (*(const uint8_t*)(om + OFF_OM_SE_IS_IDLE)) != 0;
                bool hasMembers = ((*(const uint8_t*)(om + OFF_OM_SE_SLOT0_ACTIVE)) != 0) ||
                                  ((*(const uint8_t*)(om + OFF_OM_SE_SLOT1_ACTIVE)) != 0);
                bool inGame     = ((*(const uint8_t*)(om + OFF_OM_SE_INGAME_FLAG)) != 0) ||
                                  ((*(const uint32_t*)(om + OFF_OM_SE_INGAME_STATE)) != 0);
                if (!isIdle && hasMembers && vt == (g_exeBase + off.rvaOnlineMatchVtable)) {
                    inSession = true;
                    inBattle  = inGame;
                    if (IsValidPtr(vt + VT_OM_SE_IS_HOST, 4)) {
                        typedef bool (__thiscall *MatchIsHostFn)(void*);
                        MatchIsHostFn fnIsHost = *(const MatchIsHostFn*)(vt + VT_OM_SE_IS_HOST);
                        if (fnIsHost) {
                            isHost   = fnIsHost((void*)om);
                            localPid = isHost ? 0 : 1;
                        }
                    }
                }
            }
        }
    }

    if (outInSession) *outInSession = inSession;
    if (outInBattle)  *outInBattle  = inBattle;
    if (outLocalPid)  *outLocalPid  = localPid;
    if (outIsHost)    *outIsHost    = isHost;
}

static BattlePlayerRole DetectAndStoreBattleRole(bool forceLog) {
    bool replay = (InterlockedCompareExchange(&g_replayMode, 1, 1) == 1);
    int  p1Human = -1, p2Human = -1;
    int  p1Uid = -99, p2Uid = -99;
    bool onlineInSession = false;
    bool onlineInGame    = false;
    int  onlineLocalPid  = -1;
    bool onlineIsHost    = false;

    if (g_exeBase) {
        const KofOffsets& off = KofGetOffsets();
        // 1. Read P1/P2 IsHuman & InputNode userId from verified GameData PlayerSlot structs
        if (KofIsStaticInitialized(g_exeBase, off.rvaGameDataInitFlag)) {
            for (int pid = 0; pid < 2; ++pid) {
                uintptr_t slotAddr = g_exeBase + off.rvaPlayerSlotBase + (uintptr_t)pid * off.stridePlayerSlot;
                if (IsValidPtr(slotAddr, 0x14)) {
                    int32_t h = *(const int32_t*)(slotAddr + off.offSlotIsHuman);
                    int32_t uid = -1;
                    uintptr_t pNode = *(const uintptr_t*)(slotAddr + off.offSlotInputNode);
                    if (IsValidPtr(pNode, off.offInputNodeUserId + 4u)) {
                        uid = *(const int32_t*)(pNode + off.offInputNodeUserId);
                    }
                    if (pid == 0) { p1Human = (h == 1) ? 1 : 0; p1Uid = uid; }
                    else          { p2Human = (h == 1) ? 1 : 0; p2Uid = uid; }
                }
            }
        }

        // 2. Query OnlineMatchingImpl + GM local-player-side singleton
        QueryOnlineSessionState(&onlineInSession, &onlineInGame, &onlineLocalPid, &onlineIsHost);

        // 3. Global Match safety net: Online rollback InputNodes ALWAYS have p1Uid == -2 && p2Uid == -3
        //    (verified @0x4D45B5 / @0x4D45E5). Never fall back to LOCAL_2P during an online match!
        if (!onlineInGame && KofIsGlobalMatch() && p1Uid == -2 && p2Uid == -3) {
            onlineInGame = true;
            if (onlineLocalPid < 0 &&
                KofIsStaticInitialized(g_exeBase, RVA_GM_ONLINE_SIDE_INIT) &&
                IsValidPtr(g_exeBase + RVA_GM_ONLINE_SIDE_IS_P2, 1)) {
                onlineLocalPid = (*(const uint8_t*)(g_exeBase + RVA_GM_ONLINE_SIDE_IS_P2) != 0) ? 1 : 0;
                onlineIsHost   = (onlineLocalPid == 0);
            }
        }
    }

    BattlePlayerRole role = ROLE_LOCAL_P1;
    if (replay) {
        role = ROLE_SPECTATOR;
    } else if (onlineInGame || (onlineInSession && p1Human == 1 && p2Human == 1)) {
        if (onlineLocalPid == 1)      role = ROLE_LOCAL_P2;
        else if (onlineLocalPid == 0) role = ROLE_LOCAL_P1;
        else                          role = onlineIsHost ? ROLE_LOCAL_P1 : ROLE_LOCAL_P2;
    } else if (p1Human >= 0 && p2Human >= 0) {
        if (p1Human == 1 && p2Human == 0)      role = ROLE_LOCAL_P1;
        else if (p1Human == 0 && p2Human == 1) role = ROLE_LOCAL_P2;
        else if (p1Human == 1 && p2Human == 1) role = ROLE_LOCAL_2P;
        else                                   role = ROLE_SPECTATOR;
    }

    LONG prevRole = InterlockedExchange(&g_battleRole, (LONG)role);
    if (forceLog || prevRole != (LONG)role) {
        static const char* const kRoleNames[4] = { "LOCAL_P1", "LOCAL_P2", "LOCAL_2P", "SPECTATOR" };
        LogEvent("COMBAT", "Auto-role=%s (p1Human=%d p2Human=%d p1Uid=%d p2Uid=%d online=%d localPid=%d isHost=%d replay=%d)",
                 kRoleNames[(int)role], p1Human, p2Human, p1Uid, p2Uid,
                 (onlineInGame || onlineInSession) ? 1 : 0, onlineLocalPid, onlineIsHost ? 1 : 0, replay ? 1 : 0);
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
        // 500ms grace delay prevents stray ticks during Practice Menu <-> Command List / Backspace hide transitions
        g_resumeUnmuteAt = GetTickCount() + 500;
    }
    if (prev != (paused ? 1 : 0)) {
        LogEvent("COMBAT", "Combat audio %s", paused ? "PAUSED" : "RESUMED");
    }
}

void CombatRadarOnNewRound() {
    DetectAndStoreBattleRole(false);
    InterlockedExchange(&g_resetRequested, 1);
    AudioSynthSetWallAmbience(0.0f, 0.0f, 0.0f);
}

bool CombatRadarIsSceneAdvanceLocked() {
    if (!g_exeBase) g_exeBase = (uintptr_t)GetModuleHandleW(nullptr);
    if (!g_exeBase) return false;
    const KofOffsets& off = KofGetOffsets();
    if (!KofIsStaticInitialized(g_exeBase, off.rvaSceneAdvInitFlag)) return false;
    uintptr_t lockAddr = g_exeBase + off.rvaSceneAdvanceLock;
    if (!IsValidPtr(lockAddr, 1)) return false;
    return (*(const uint8_t*)lockAddr) != 0;
}

int CombatRadarGetOnlineLocalPid() {
    bool inSession = false, inBattle = false;
    int localPid = -1;
    QueryOnlineSessionState(&inSession, &inBattle, &localPid, nullptr);
    if (inSession || inBattle) {
        return (localPid == 1) ? 1 : 0;
    }
    // Global Match fallback: check if Rollback online InputNodes (-2 / -3) are active in GameData
    if (g_exeBase && KofIsGlobalMatch()) {
        const KofOffsets& off = KofGetOffsets();
        if (KofIsStaticInitialized(g_exeBase, off.rvaGameDataInitFlag)) {
            int uids[2] = { -1, -1 };
            for (int pid = 0; pid < 2; ++pid) {
                uintptr_t slotAddr = g_exeBase + off.rvaPlayerSlotBase + (uintptr_t)pid * off.stridePlayerSlot;
                if (IsValidPtr(slotAddr, 0x14)) {
                    uintptr_t pNode = *(const uintptr_t*)(slotAddr + off.offSlotInputNode);
                    if (IsValidPtr(pNode, off.offInputNodeUserId + 4u)) {
                        uids[pid] = *(const int32_t*)(pNode + off.offInputNodeUserId);
                    }
                }
            }
            if (uids[0] == -2 && uids[1] == -3) {
                if (KofIsStaticInitialized(g_exeBase, RVA_GM_ONLINE_SIDE_INIT) &&
                    IsValidPtr(g_exeBase + RVA_GM_ONLINE_SIDE_IS_P2, 1)) {
                    return (*(const uint8_t*)(g_exeBase + RVA_GM_ONLINE_SIDE_IS_P2) != 0) ? 1 : 0;
                }
                return 0;
            }
        }
    }
    return -1;
}

static void PlayWallCornerTouchShimmer(float pan, float vol) {
    // Delicate 3-note Maj9 crystalline harp kiss (B4 -> D5 -> G5) confirming physical corner contact
    AudioSynthPlayNote(AUDIO_WAVE_HARP_CHORD, 493.88f, 220, pan, ClampF(0.16f * vol, 0.0f, 1.5f),   0);
    AudioSynthPlayNote(AUDIO_WAVE_HARP_CHORD, 587.33f, 260, pan, ClampF(0.20f * vol, 0.0f, 1.5f),  55);
    AudioSynthPlayNote(AUDIO_WAVE_HARP_CHORD, 783.99f, 340, pan, ClampF(0.18f * vol, 0.0f, 1.5f), 115);
}

static void UpdateStageWallAmbience(const FighterSnapshot& me, DWORD now) {
    if (g_config.combatWallVolume <= 0 ||
        (g_previewMuteUntil != 0 && (int32_t)(now - g_previewMuteUntil) < 0) ||
        (g_resumeUnmuteAt   != 0 && (int32_t)(now - g_resumeUnmuteAt)   < 0)) {
        AudioSynthSetWallAmbience(0.0f, 0.0f, 0.0f);
        return;
    }

    float absX = AbsF(me.posX);
    if (absX > g_stageWallHalfWidth && absX < 1400.0f) {
        g_stageWallHalfWidth = absX;
    }

    // Detection zone: outer 280 units (~35% from center to corner). Completely silent in neutral mid-stage!
    static constexpr float kWallZone = 280.0f;
    float distLeft  = me.posX + g_stageWallHalfWidth;
    float distRight = g_stageWallHalfWidth - me.posX;
    if (distLeft  < 0.0f) distLeft  = 0.0f;
    if (distRight < 0.0f) distRight = 0.0f;

    // Reset corner-touch latch once fighter moves comfortably away from that wall
    if (distLeft  >= 95.0f) g_wallCornerLatched[0] = false;
    if (distRight >= 95.0f) g_wallCornerLatched[1] = false;

    float minDist = (distLeft <= distRight) ? distLeft : distRight;
    if (minDist >= kWallZone) {
        AudioSynthSetWallAmbience(0.0f, 0.0f, 0.0f);
        return;
    }

    bool isLeftWall = (distLeft <= distRight);
    float closeness = ClampF((kWallZone - minDist) / kWallZone, 0.0f, 1.0f);
    // Pan starts hard-panned on the approaching wall's ear (-1.0 / +1.0) and glides inward
    // toward center, settling at +-0.20 at full corner contact so left vs right remains unambiguous!
    float pan = isLeftWall ? (-1.0f + 0.80f * closeness) : (1.0f - 0.80f * closeness);
    float vol = ClampF((float)g_config.combatWallVolume * 0.01f, 0.0f, 2.0f);
    float curve = closeness * (0.38f + 0.62f * closeness);
    float gain = (0.08f + 0.36f * curve) * vol;
    AudioSynthSetWallAmbience(gain, pan, closeness);

    // One-shot delicate crystal shimmer when physically reaching the corner edge
    int sideIdx = isLeftWall ? 0 : 1;
    if (minDist <= 28.0f && !g_wallCornerLatched[sideIdx]) {
        g_wallCornerLatched[sideIdx] = true;
        PlayWallCornerTouchShimmer(pan, vol);
    }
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

    bool attacking = ((me.aiFlags & 0x10u) != 0) || (me.stateNo >= 150);
    bool grounded  = (me.posY <= 12.0f);

    // Fair-play / cleanliness: during Online matches, never read raw stick inputs of the remote opponent
    // (only use visible crouch/block states for the opponent; use full stick+state feedback for local player).
    int onlineLocalPid = CombatRadarGetOnlineLocalPid();
    bool allowRawInput = (onlineLocalPid < 0) || (pid == onlineLocalPid);

    GuardStance desired = GUARD_STANCE_NONE;
    if (grounded && !attacking) {
        if ((allowRawInput && (me.inputBits & downBackBit) != 0) || (me.aiFlags & 0x02u) != 0) {
            desired = GUARD_STANCE_CROUCH;
        } else if ((allowRawInput && (me.inputBits & backBit) != 0) || (me.aiFlags & 0x01u) != 0) {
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
    if (InterlockedCompareExchange(&g_battleActive, 1, 1) != 1 ||
        InterlockedCompareExchange(&g_battlePaused, 1, 1) == 1 ||
        CombatRadarIsSceneAdvanceLocked()) {
        AudioSynthSetWallAmbience(0.0f, 0.0f, 0.0f);
        return;
    }

    if (InterlockedExchange(&g_resetRequested, 0) == 1) {
        ResetTrackers();
    }

    FighterSnapshot p1, p2;
    if (!ReadFighterSnapshot(0, &p1) || !ReadFighterSnapshot(1, &p2)) {
        AudioSynthSetWallAmbience(0.0f, 0.0f, 0.0f);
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

    LONG role = InterlockedCompareExchange(&g_battleRole, 0, 0);
    if (role == ROLE_LOCAL_P1) {
        UpdateStageWallAmbience(p1, now);
    } else if (role == ROLE_LOCAL_P2) {
        UpdateStageWallAmbience(p2, now);
    } else {
        AudioSynthSetWallAmbience(0.0f, 0.0f, 0.0f);
    }

    if (g_config.combatRadarTick) {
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

    const KofOffsets& off = KofGetOffsets();

    // Check defender airborne state for air-guard distinction
    float posY = 0.0f;
    if (IsValidPtr((uintptr_t)pAvatar, 0x10)) {
        uintptr_t pCore = *(const uintptr_t*)((uintptr_t)pAvatar + off.offAvatarCore);
        if (IsValidPtr(pCore, off.offCorePosY + 4u)) {
            posY = *(const float*)(pCore + off.offCorePosY);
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

    if (Match(off.rvaEvtGuardCrush)) {
        isBlock = true; btype = BLOCK_CUE_GUARDCRUSH; bname = "GUARD_CRUSH";
    } else if (Match(off.rvaEvtCguardSp) || Match(off.rvaEvtCguardHvy) ||
               Match(off.rvaEvtCguardLgt) || Match(off.rvaEvtCguardVlgt)) {
        isBlock = true; btype = BLOCK_CUE_CROUCH; bname = "CROUCH_GUARD";
    } else if (Match(off.rvaEvtGuardSp) || Match(off.rvaEvtGuardHvy) ||
               Match(off.rvaEvtGuardLgt) || Match(off.rvaEvtGuardVlgt)) {
        isBlock = true;
        btype = (posY > 12.0f) ? BLOCK_CUE_AIR : BLOCK_CUE_STAND;
        bname = (posY > 12.0f) ? "AIR_GUARD" : "STAND_GUARD";
    } else if (Match(off.rvaEvtProjGuard)) {
        isBlock = true;
        // Check crouch state via FighterCore stateNo if available
        bool crouching = false;
        if (IsValidPtr((uintptr_t)pAvatar, 0x10)) {
            uintptr_t pCore = *(const uintptr_t*)((uintptr_t)pAvatar + off.offAvatarCore);
            if (IsValidPtr(pCore, off.offCoreStateNo + 4u)) {
                int32_t st = *(const int32_t*)(pCore + off.offCoreStateNo);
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

    if (Match(off.rvaEvtThrowHit)) {
        // SNK posts THROW_HIT to the attacker's avatar -> flip so it plays on the victim's actual side!
        victimPid = 1 - pid;
        isHit = true; htype = HIT_CUE_THROW; hname = "THROW";
    } else if (Match(off.rvaEvtStun)) {
        isHit = true; htype = HIT_CUE_STUN; hname = "STUN";
    } else if (Match(off.rvaEvtDmgAir) || Match(off.rvaEvtDmgAirUntech) ||
               Match(off.rvaEvtDmgFireAir) || Match(off.rvaEvtDmgGfireAir) ||
               Match(off.rvaEvtDmgElecAir)) {
        isHit = true; htype = HIT_CUE_AIR; hname = "AIR";
    } else if (Match(off.rvaEvtAirCtr) || Match(off.rvaEvtAirCtrUntech)) {
        isHit = true; isCounter = true; htype = HIT_CUE_AIR; hname = "AIR_COUNTER";
    } else if (Match(off.rvaEvtDmgCrouch) || Match(off.rvaEvtDmgFireCrouch) ||
               Match(off.rvaEvtDmgGfireCrouch) || Match(off.rvaEvtDmgElecCrouch) ||
               Match(off.rvaEvtDmgHead) || Match(off.rvaEvtDmgFireHead) ||
               Match(off.rvaEvtDmgGfireHead) || Match(off.rvaEvtDmgElecHead) ||
               Match(off.rvaEvtDmgBody) || Match(off.rvaEvtDmgFireBody) ||
               Match(off.rvaEvtDmgGfireBody) || Match(off.rvaEvtDmgElecBody)) {
        isHit = true; htype = HIT_CUE_GROUND; hname = "GROUND";
    } else if (Match(off.rvaEvtStandCtr) || Match(off.rvaEvtCrouchCtr)) {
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

    const KofOffsets& off = KofGetOffsets();
    if (!IsValidPtr((uintptr_t)pMissile, 0x34) || !IsValidPtr((uintptr_t)pCore, off.offCoreFlags + 4u)) return;
    uint8_t inactive = *(const uint8_t*)((uintptr_t)pMissile + off.offMissileInactive);
    if (inactive != 0) return;

    float mx = 0.0f, my = 0.0f;
    if (!ReadFighterWorldPos((uintptr_t)pCore, &mx, &my)) return;

    int32_t ownerPid    = (*(const int32_t*)((uintptr_t)pCore + off.offCoreOwnerPid)) & 1;
    int32_t missileType = *(const int32_t*)((uintptr_t)pMissile + off.offMissileType);
    bool    sticky      = (*(const uint8_t*)((uintptr_t)pMissile + off.offMissileSticky)) != 0;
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

    // GGPO Rollback re-simulation (Global Match) can re-instantiate or relocate MissileController
    // pointers mid-flight: match by same owner + type + proximity to preserve lastPulseMs & avoid spam!
    if (slot < 0) {
        for (int i = 0; i < MAX_TRACKED_PROJS; ++i) {
            if (g_projs[i].active &&
                g_projs[i].ownerPid == ownerPid &&
                g_projs[i].missileType == missileType &&
                (now - g_projs[i].lastSeenMs) <= 220 &&
                AbsF(g_projs[i].posX - mx) <= 220.0f &&
                AbsF(g_projs[i].posY - my) <= 140.0f) {
                slot = i;
                break;
            }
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
static constexpr int kNumAudioCategories = 8;

static const char* GetCategoryName(int cat) {
    static const StrId kIds[kNumAudioCategories] = {
        STR_CAT_RADAR, STR_CAT_HEALTH, STR_CAT_POWER, STR_CAT_DRIVE,
        STR_CAT_PROJECTILES, STR_CAT_BLOCK, STR_CAT_HIT, STR_CAT_WALLS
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
        case 6:  return &g_config.combatHitVolume;
        default: return &g_config.combatWallVolume;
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
