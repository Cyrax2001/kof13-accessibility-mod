#include "config.h"
#include <stdio.h>
#include <string.h>

ModConfig g_config = {
    true,   // enabled
    true,   // enableLog
    0,      // logLevel (0=minimal default for v1.0, 1=standard, 2=verbose, 3=trace)
    true,   // logExternalInterface
    false,  // logTranslations (can be toggled with F9 or ini)
    false,  // speakRawTranslations (diagnostic mode, toggle with F9)
    true,   // enableBraille
    true,   // readDescriptions (toggle with F8)
    false,  // numpadNotation (toggle with F7: false=descriptivo, true=numpad 236+A)
    "auto", // backend
    "auto", // language ("auto", "ja", "en", "de", "it", "es", "fr", "zh_cn", "zh_tw", "ko")
    80,     // debounceMs
    2,      // sapiRate
    100,    // sapiVolume
    true,   // combatAudioEnabled
    true,   // combatRadarTick
    true,   // combatHudCues
    100,    // combatAudioVolume (master ceiling)
    100,    // combatRadarVolume
    100,    // combatHealthVolume
    100,    // combatPowerVolume
    100,    // combatDriveVolume
    100,    // combatProjectileVolume
    100,    // combatBlockVolume
    100,    // combatHitVolume
    100,    // combatWallVolume
    0,      // combatTickWave (0=Brillante, 1=Cristalino, 2=Madera suave)
    true,   // battleAnnouncements (Shift+F6)
    true,   // audioDescEnabled
    true,   // audioDescCharacters
    true,   // audioDescStages
    true    // audioDescMovies
};

static wchar_t g_iniPath[MAX_PATH] = {0};

void SaveDefaultConfigIfMissing(const wchar_t* iniPath) {
    DWORD attr = GetFileAttributesW(iniPath);
    if (attr != INVALID_FILE_ATTRIBUTES) return;

    HANDLE h = CreateFileW(iniPath, GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;

    const char* defIni =
        "; ==========================================================\r\n"
        "; KOF XIII Accessibility Mod v1.1 - Configuration\r\n"
        "; ==========================================================\r\n"
        "[General]\r\n"
        "Enabled=1\r\n"
        "; Mod language: auto (matches game), ja, en, de, it, es, fr, zh_cn, zh_tw, ko\r\n"
        "Language=auto\r\n"
        "; Screen reader backend: auto, tolk, nvda, jaws, sapi\r\n"
        "Backend=auto\r\n"
        "EnableBraille=1\r\n"
        "ReadDescriptions=1\r\n"
        "; 0 = descriptive (quarter circle forward + Light Punch), 1 = numpad (2 3 6 + A)\r\n"
        "NumpadNotation=0\r\n"
        "DebounceMs=80\r\n"
        "\r\n"
        "[SAPI]\r\n"
        "; SAPI5 fallback voice rate (-10 to 10) and volume (0 to 100)\r\n"
        "Rate=2\r\n"
        "Volume=100\r\n"
        "\r\n"
        "[CombatAudio]\r\n"
        "; Stereo spatial combat cues (opponent radar, projectiles, guard, hits, HUD bars)\r\n"
        "Enabled=1\r\n"
        "P2RadarTick=1\r\n"
        "HudBarCues=1\r\n"
        "; Master ceiling and per-category volumes (0 to 200; adjust in-game with F2/F3/F4/F5)\r\n"
        "Volume=100\r\n"
        "RadarVolume=100\r\n"
        "HealthVolume=100\r\n"
        "PowerVolume=100\r\n"
        "DriveVolume=100\r\n"
        "ProjectileVolume=100\r\n"
        "BlockVolume=100\r\n"
        "HitVolume=100\r\n"
        "WallVolume=100\r\n"
        "; Radar tick waveform (Shift+F5): 0=Bright, 1=Crystal, 2=Soft wood\r\n"
        "TickWave=0\r\n"
        "; Spoken battle banners (Round, K.O., Win/Lose, Perfect, Stage, Game Over; toggle with Shift+F6)\r\n"
        "BattleAnnouncements=1\r\n"
        "\r\n"
        "[AudioDescription]\r\n"
        "; Screen-reader Audio Description (toggle with Shift+F8; repeat with F6)\r\n"
        "Enabled=1\r\n"
        "CharacterSelect=1\r\n"
        "StageSelect=1\r\n"
        "Movies=1\r\n"
        "\r\n"
        "[Debug]\r\n"
        "; EnableLog=1 with LogLevel=0 keeps logs lightweight; press Ctrl+Shift+F12 for a diagnostic snapshot\r\n"
        "EnableLog=1\r\n"
        "; LogLevel: 0=minimal, 1=standard, 2=verbose, 3=trace\r\n"
        "LogLevel=0\r\n"
        "LogExternalInterface=1\r\n"
        "LogTranslations=0\r\n"
        "SpeakRawTranslations=0\r\n";

    DWORD written = 0;
    WriteFile(h, defIni, (DWORD)strlen(defIni), &written, nullptr);
    CloseHandle(h);
}

void LoadModConfig(const wchar_t* iniPath) {
    if (iniPath) {
        wcsncpy(g_iniPath, iniPath, MAX_PATH - 1);
        g_iniPath[MAX_PATH - 1] = L'\0';
    }
    SaveDefaultConfigIfMissing(iniPath);

    g_config.enabled              = GetPrivateProfileIntW(L"General", L"Enabled", 1, iniPath) != 0;
    g_config.enableBraille        = GetPrivateProfileIntW(L"General", L"EnableBraille", 1, iniPath) != 0;
    g_config.readDescriptions     = GetPrivateProfileIntW(L"General", L"ReadDescriptions", 1, iniPath) != 0;
    g_config.numpadNotation       = GetPrivateProfileIntW(L"General", L"NumpadNotation", 0, iniPath) != 0;
    g_config.debounceMs           = (int)GetPrivateProfileIntW(L"General", L"DebounceMs", 80, iniPath);
    g_config.sapiRate             = (int)GetPrivateProfileIntW(L"SAPI", L"Rate", 2, iniPath);
    g_config.sapiVolume           = (int)GetPrivateProfileIntW(L"SAPI", L"Volume", 100, iniPath);
    g_config.combatAudioEnabled   = GetPrivateProfileIntW(L"CombatAudio", L"Enabled", 1, iniPath) != 0;
    g_config.combatRadarTick      = GetPrivateProfileIntW(L"CombatAudio", L"P2RadarTick", 1, iniPath) != 0;
    g_config.combatHudCues        = GetPrivateProfileIntW(L"CombatAudio", L"HudBarCues", 1, iniPath) != 0;
    auto ClampVol200 = [](int v) -> int { return v < 0 ? 0 : (v > 200 ? 200 : v); };
    g_config.combatAudioVolume      = ClampVol200((int)GetPrivateProfileIntW(L"CombatAudio", L"Volume", 100, iniPath));
    g_config.combatRadarVolume      = ClampVol200((int)GetPrivateProfileIntW(L"CombatAudio", L"RadarVolume", 100, iniPath));
    g_config.combatHealthVolume     = ClampVol200((int)GetPrivateProfileIntW(L"CombatAudio", L"HealthVolume", 100, iniPath));
    g_config.combatPowerVolume      = ClampVol200((int)GetPrivateProfileIntW(L"CombatAudio", L"PowerVolume", 100, iniPath));
    g_config.combatDriveVolume      = ClampVol200((int)GetPrivateProfileIntW(L"CombatAudio", L"DriveVolume", 100, iniPath));
    g_config.combatProjectileVolume = ClampVol200((int)GetPrivateProfileIntW(L"CombatAudio", L"ProjectileVolume", 100, iniPath));
    g_config.combatBlockVolume      = ClampVol200((int)GetPrivateProfileIntW(L"CombatAudio", L"BlockVolume", 100, iniPath));
    g_config.combatHitVolume        = ClampVol200((int)GetPrivateProfileIntW(L"CombatAudio", L"HitVolume", 100, iniPath));
    g_config.combatWallVolume       = ClampVol200((int)GetPrivateProfileIntW(L"CombatAudio", L"WallVolume", 100, iniPath));
    g_config.combatTickWave       = (int)GetPrivateProfileIntW(L"CombatAudio", L"TickWave", 0, iniPath);
    if (g_config.combatTickWave < 0 || g_config.combatTickWave > 2) g_config.combatTickWave = 0;
    g_config.battleAnnouncements  = GetPrivateProfileIntW(L"CombatAudio", L"BattleAnnouncements", 1, iniPath) != 0;
    g_config.audioDescEnabled     = GetPrivateProfileIntW(L"AudioDescription", L"Enabled", 1, iniPath) != 0;
    g_config.audioDescCharacters  = GetPrivateProfileIntW(L"AudioDescription", L"CharacterSelect", 1, iniPath) != 0;
    g_config.audioDescStages      = GetPrivateProfileIntW(L"AudioDescription", L"StageSelect", 1, iniPath) != 0;
    g_config.audioDescMovies      = GetPrivateProfileIntW(L"AudioDescription", L"Movies", 1, iniPath) != 0;
    g_config.enableLog            = GetPrivateProfileIntW(L"Debug", L"EnableLog", 1, iniPath) != 0;
    g_config.logLevel             = (int)GetPrivateProfileIntW(L"Debug", L"LogLevel", 0, iniPath);
    g_config.logExternalInterface = GetPrivateProfileIntW(L"Debug", L"LogExternalInterface", 1, iniPath) != 0;
    g_config.logTranslations      = GetPrivateProfileIntW(L"Debug", L"LogTranslations", 0, iniPath) != 0;
    g_config.speakRawTranslations = GetPrivateProfileIntW(L"Debug", L"SpeakRawTranslations", 0, iniPath) != 0;

    wchar_t wBackend[32] = {0};
    GetPrivateProfileStringW(L"General", L"Backend", L"auto", wBackend, 32, iniPath);
    WideCharToMultiByte(CP_UTF8, 0, wBackend, -1, g_config.backend, sizeof(g_config.backend), nullptr, nullptr);

    wchar_t wLang[16] = {0};
    GetPrivateProfileStringW(L"General", L"Language", L"auto", wLang, 16, iniPath);
    WideCharToMultiByte(CP_UTF8, 0, wLang, -1, g_config.language, sizeof(g_config.language), nullptr, nullptr);
}

static void WriteIniInt(const wchar_t* section, const wchar_t* key, int val) {
    if (!g_iniPath[0]) return;
    wchar_t buf[16];
    _snwprintf(buf, 15, L"%d", val);
    buf[15] = L'\0';
    WritePrivateProfileStringW(section, key, buf, g_iniPath);
}

void SaveCombatAudioConfig() {
    if (!g_iniPath[0]) return;
    WriteIniInt(L"CombatAudio", L"RadarVolume",      g_config.combatRadarVolume);
    WriteIniInt(L"CombatAudio", L"HealthVolume",     g_config.combatHealthVolume);
    WriteIniInt(L"CombatAudio", L"PowerVolume",      g_config.combatPowerVolume);
    WriteIniInt(L"CombatAudio", L"DriveVolume",      g_config.combatDriveVolume);
    WriteIniInt(L"CombatAudio", L"ProjectileVolume", g_config.combatProjectileVolume);
    WriteIniInt(L"CombatAudio", L"BlockVolume",      g_config.combatBlockVolume);
    WriteIniInt(L"CombatAudio", L"HitVolume",        g_config.combatHitVolume);
    WriteIniInt(L"CombatAudio", L"WallVolume",       g_config.combatWallVolume);
    WriteIniInt(L"CombatAudio", L"TickWave",         g_config.combatTickWave);
}

void SaveBattleAnnouncementsConfig() {
    if (!g_iniPath[0]) return;
    WriteIniInt(L"CombatAudio", L"BattleAnnouncements", g_config.battleAnnouncements ? 1 : 0);
}

void SaveAudioDescConfig() {
    if (!g_iniPath[0]) return;
    WriteIniInt(L"AudioDescription", L"Enabled",         g_config.audioDescEnabled ? 1 : 0);
    WriteIniInt(L"AudioDescription", L"CharacterSelect", g_config.audioDescCharacters ? 1 : 0);
    WriteIniInt(L"AudioDescription", L"StageSelect",     g_config.audioDescStages ? 1 : 0);
    WriteIniInt(L"AudioDescription", L"Movies",          g_config.audioDescMovies ? 1 : 0);
}
