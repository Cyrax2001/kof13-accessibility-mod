#pragma once
#include "../i18n.h"

struct LocalePack {
    const char* code;                                  // e.g. "es", "en", "ja"
    bool        colorToneFirst;                        // true: "Dark red", false: "Rojo oscuro"
    const char* const ui[STR_COUNT];
    const char* const cmdDesc[kCmdRuleCount];
    const char* const cmdNumpad[kCmdRuleCount];
    const char* const profileIcons[kProfileIconsLen];
    const char* const charAd[kCharAdCount];
    const char* const stageAd[kStageAdCount];
    const char* const movieCues[kMovieCueTotal];
};

extern const LocalePack g_locale_ja;
extern const LocalePack g_locale_en;
extern const LocalePack g_locale_de;
extern const LocalePack g_locale_it;
extern const LocalePack g_locale_es;
extern const LocalePack g_locale_fr;
extern const LocalePack g_locale_zh_cn;
extern const LocalePack g_locale_zh_tw;
extern const LocalePack g_locale_ko;
