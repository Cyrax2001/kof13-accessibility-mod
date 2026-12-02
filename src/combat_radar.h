#pragma once
#include <windows.h>

// Lifecycle
void CombatRadarInit();
void CombatRadarShutdown();

// Called at ~60Hz from ModMainThread while mod is running
void CombatRadarTick();

// Battle / pause / replay state notifications driven by verified Scaleform UI events
void CombatRadarSetBattleActive(bool active);
void CombatRadarSetPaused(bool paused);
void CombatRadarSetReplayMode(bool replay);
void CombatRadarOnNewRound();

// Real-time game-thread callbacks from verified combat engine hooks (P1 & P2)
void CombatRadarOnCombatEvent(void* pAvatar, unsigned int eventId);
void CombatRadarOnMissileUpdate(void* pMissile, void* pCore);

// Interactive volume & timbre controls (F2 / F3 / F4 / F5 / Shift+F5)
void CombatAudioCycleCategory();
void CombatAudioAdjustVolume(int deltaPercent);
void CombatAudioPreviewCurrent();
void CombatAudioCycleTickWave();
