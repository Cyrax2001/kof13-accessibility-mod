#pragma once
#include <windows.h>

struct ModConfig {
    bool enabled;
    bool enableLog;
    int  logLevel;         // 0=minimal, 1=standard, 2=verbose, 3=trace
    bool logExternalInterface;
    bool logTranslations;
    bool speakRawTranslations;
    bool enableBraille;
    bool readDescriptions;
    bool numpadNotation;
    char backend[32];      // "auto", "tolk", "nvda", "jaws", "sapi"
    char language[16];     // "auto", "ja", "en", "de", "it", "es", "fr", "zh_cn", "zh_tw", "ko"
    int  debounceMs;
    int  sapiRate;         // -10 .. +10
    int  sapiVolume;       // 0 .. 100
    bool combatAudioEnabled;
    bool combatRadarTick;
    bool combatHudCues;
    int  combatAudioVolume;  // 0 .. 100 (master ceiling)
    int  combatRadarVolume;      // 0 .. 100 (P2 proximity/posture tick)
    int  combatHealthVolume;     // 0 .. 100 (HP 50% / 25% / critical)
    int  combatPowerVolume;      // 0 .. 100 (Power stocks 1..5)
    int  combatDriveVolume;      // 0 .. 100 (Hyper Drive 50% / 100%)
    int  combatProjectileVolume; // 0 .. 100 (Flying projectiles P1 & P2)
    int  combatBlockVolume;      // 0 .. 200 (Guard "tack" & Guard Crush P1 & P2)
    int  combatHitVolume;        // 0 .. 200 (Hit types & throws P1 & P2)
    int  combatWallVolume;       // 0 .. 200 (Stage corner singing-bowl wall ambience)
    int  combatTickWave;         // 0=Brillante, 1=Cristalino, 2=Madera suave
    bool battleAnnouncements;    // Spoken round/KO/Win/Stage/GameOver banners (Shift+F6)
    bool audioDescEnabled;       // Master toggle for Phase 6 Audio Description (Shift+F8)
    bool audioDescCharacters;    // Character Select visual descriptions
    bool audioDescStages;        // Stage Select visual descriptions
    bool audioDescMovies;        // Pre-rendered WMV movie audio descriptions
};

extern ModConfig g_config;

void LoadModConfig(const wchar_t* iniPath);
void SaveDefaultConfigIfMissing(const wchar_t* iniPath);
void SaveCombatAudioConfig();
void SaveAudioDescConfig();
void SaveBattleAnnouncementsConfig();
