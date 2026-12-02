#include "i18n.h"
#include "locales/loc_types.h"
#include "logger.h"
#include <windows.h>
#include <string.h>

namespace {

static const LocalePack* const kPacks[LANG_COUNT] = {
    &g_locale_ja,    // 0: ja
    &g_locale_en,    // 1: en
    &g_locale_de,    // 2: de
    &g_locale_it,    // 3: it
    &g_locale_es,    // 4: es
    &g_locale_fr,    // 5: fr
    &g_locale_zh_cn, // 6: zh_cn
    &g_locale_zh_tw, // 7: zh_tw
    &g_locale_ko     // 8: ko
};

static bool   g_autoMode   = true;
static LangId g_activeLang = LANG_EN;

static bool ParseLangCode(const char* s, LangId& out) {
    if (!s || !s[0]) return false;
    if (_stricmp(s, "ja") == 0 || _stricmp(s, "jp") == 0 || _stricmp(s, "jpn") == 0) { out = LANG_JA; return true; }
    if (_stricmp(s, "en") == 0 || _stricmp(s, "eng") == 0)                           { out = LANG_EN; return true; }
    if (_stricmp(s, "de") == 0 || _stricmp(s, "ger") == 0 || _stricmp(s, "deu") == 0) { out = LANG_DE; return true; }
    if (_stricmp(s, "it") == 0 || _stricmp(s, "ita") == 0)                           { out = LANG_IT; return true; }
    if (_stricmp(s, "es") == 0 || _stricmp(s, "spa") == 0)                           { out = LANG_ES; return true; }
    if (_stricmp(s, "fr") == 0 || _stricmp(s, "fra") == 0 || _stricmp(s, "fre") == 0) { out = LANG_FR; return true; }
    if (_stricmp(s, "zh_cn") == 0 || _stricmp(s, "zh-cn") == 0 || _stricmp(s, "chs") == 0 || _stricmp(s, "sc") == 0) {
        out = LANG_ZH_CN; return true;
    }
    if (_stricmp(s, "zh_tw") == 0 || _stricmp(s, "zh-tw") == 0 || _stricmp(s, "cht") == 0 || _stricmp(s, "tc") == 0) {
        out = LANG_ZH_TW; return true;
    }
    if (_stricmp(s, "ko") == 0 || _stricmp(s, "kr") == 0 || _stricmp(s, "kor") == 0) { out = LANG_KO; return true; }
    return false;
}

static LangId DetectWindowsDefaultLang() {
    typedef LANGID (WINAPI *GetUserDefaultUILanguageFn)(void);
    HMODULE hK32 = GetModuleHandleW(L"kernel32.dll");
    GetUserDefaultUILanguageFn pGetUiLang = hK32
        ? (GetUserDefaultUILanguageFn)GetProcAddress(hK32, "GetUserDefaultUILanguage")
        : nullptr;
    LANGID lid = pGetUiLang ? pGetUiLang() : MAKELANGID(LANG_ENGLISH, SUBLANG_DEFAULT);
    WORD primary = PRIMARYLANGID(lid);
    WORD sub     = SUBLANGID(lid);
    switch (primary) {
        case LANG_JAPANESE: return LANG_JA;
        case LANG_ENGLISH:  return LANG_EN;
        case LANG_GERMAN:   return LANG_DE;
        case LANG_ITALIAN:  return LANG_IT;
        case LANG_SPANISH:  return LANG_ES;
        case LANG_FRENCH:   return LANG_FR;
        case LANG_KOREAN:   return LANG_KO;
        case LANG_CHINESE:
            if (sub == SUBLANG_CHINESE_SIMPLIFIED || sub == SUBLANG_CHINESE_SINGAPORE) return LANG_ZH_CN;
            return LANG_ZH_TW;
        default:
            return LANG_EN;
    }
}

static inline const LocalePack& ActivePack() {
    int idx = (int)g_activeLang;
    if (idx < 0 || idx >= LANG_COUNT) idx = LANG_EN;
    return *kPacks[idx];
}

static void SetActiveLangLogged(LangId next, const char* source) {
    if (next == g_activeLang) return;
    g_activeLang = next;
    LogInfo("[I18N] Active language -> %s (source: %s)", ActivePack().code, source ? source : "?");
}

} // namespace

void I18nInit(const char* configLang) {
    LangId forced = LANG_EN;
    if (configLang && configLang[0] && _stricmp(configLang, "auto") != 0 && ParseLangCode(configLang, forced)) {
        g_autoMode   = false;
        g_activeLang = forced;
        LogInfo("[I18N] Language locked via INI: %s", ActivePack().code);
    } else {
        g_autoMode   = true;
        g_activeLang = DetectWindowsDefaultLang();
        LogInfo("[I18N] Language=auto (initial from Windows UI: %s)", ActivePack().code);
    }
}

void I18nOnGameLanguageString(const char* kofLangCode) {
    if (!g_autoMode || !kofLangCode || !kofLangCode[0]) return;
    // Accept either raw code ("es", "zh_cn") or prefixed ("Lang_ja", "TITLE_en")
    const char* s = kofLangCode;
    if (_strnicmp(s, "Lang_", 5) == 0) s += 5;
    LangId parsed = LANG_EN;
    if (ParseLangCode(s, parsed)) {
        SetActiveLangLogged(parsed, "kofxGetLanguage");
    }
}

void I18nOnGameLanguageId(int kofLangIdx) {
    if (!g_autoMode) return;
    // Verified from main_menu.gfx GetLanguage() AS2 switch bytecode:
    //   0=ja, 1=en, 2=zh_cn, 3=zh_tw, 4=fr, 5=it, 6=de, 7=es, 8=ko
    static const LangId kKofxApiMap[LANG_COUNT] = {
        LANG_JA,    // 0
        LANG_EN,    // 1
        LANG_ZH_CN, // 2
        LANG_ZH_TW, // 3
        LANG_FR,    // 4
        LANG_IT,    // 5
        LANG_DE,    // 6
        LANG_ES,    // 7
        LANG_KO     // 8
    };
    if (kofLangIdx >= 0 && kofLangIdx < LANG_COUNT) {
        SetActiveLangLogged(kKofxApiMap[kofLangIdx], "kofxGetLanguage");
    }
}

LangId I18nGetActiveLang() {
    return g_activeLang;
}

const char* I18nGetActiveLangCode() {
    return ActivePack().code;
}

bool I18nIsColorToneFirst() {
    return ActivePack().colorToneFirst;
}

const char* I18nStr(StrId id) {
    int idx = (int)id;
    if (idx < 0 || idx >= STR_COUNT) return "";
    const char* s = ActivePack().ui[idx];
    return s ? s : "";
}

const char* I18nCmdDesc(int ruleIdx) {
    if (ruleIdx < 0 || ruleIdx >= kCmdRuleCount) return "";
    const char* s = ActivePack().cmdDesc[ruleIdx];
    return s ? s : "";
}

const char* I18nCmdNumpad(int ruleIdx) {
    if (ruleIdx < 0 || ruleIdx >= kCmdRuleCount) return "";
    const char* s = ActivePack().cmdNumpad[ruleIdx];
    return s ? s : "";
}

const char* I18nProfileIcon(int iconId) {
    if (iconId < 0 || iconId >= kProfileIconsLen) return nullptr;
    return ActivePack().profileIcons[iconId];
}

const char* I18nCharAd(int charId) {
    if (charId < 0 || charId >= kCharAdCount) return nullptr;
    return ActivePack().charAd[charId];
}

const char* I18nStageAd(int stageIdx) {
    if (stageIdx < 0 || stageIdx >= kStageAdCount) return nullptr;
    return ActivePack().stageAd[stageIdx];
}

const char* I18nMovieCue(int flatCueId) {
    if (flatCueId < 0 || flatCueId >= kMovieCueTotal) return nullptr;
    return ActivePack().movieCues[flatCueId];
}
