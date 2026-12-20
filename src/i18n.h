#pragma once
#include <stddef.h>

// ============================================================================
// Multi-language Localization Engine (All 9 official KOF XIII Steam languages)
// Exact 0..8 order matching KOF XIII option_systemoption.lua & kofxGetLanguage:
//   0=ja, 1=en, 2=de, 3=it, 4=es, 5=fr, 6=zh_cn, 7=zh_tw, 8=ko
// ============================================================================
enum LangId : int {
    LANG_JA    = 0,
    LANG_EN    = 1,
    LANG_DE    = 2,
    LANG_IT    = 3,
    LANG_ES    = 4,
    LANG_FR    = 5,
    LANG_ZH_CN = 6,
    LANG_ZH_TW = 7,
    LANG_KO    = 8,
    LANG_COUNT = 9
};

static constexpr int kCmdRuleCount    = 53;
static constexpr int kProfileIconsLen = 183;
static constexpr int kCharAdCount     = 38;
static constexpr int kStageAdCount    = 23;
static constexpr int kMovieCueTotal   = 153;

enum StrId : int {
    // --- Boot & Hotkeys ---
    STR_BOOT_OK = 0,              // "%s" = backend name
    STR_BOOT_WARN,                // "%s" = backend name
    STR_HELP_F1,
    STR_HK_NUMPAD_ON,
    STR_HK_NUMPAD_OFF,
    STR_HK_AD_ON,
    STR_HK_AD_OFF,
    STR_HK_MENU_DESC_ON,
    STR_HK_MENU_DESC_OFF,
    STR_HK_DIAG_ON,
    STR_HK_DIAG_OFF,
    STR_HK_LOG_SAVED,
    STR_HK_MUTED,
    STR_HK_UNMUTED,

    // --- Combat Audio Categories, Waves & Volume ---
    STR_CAT_RADAR,
    STR_CAT_HEALTH,
    STR_CAT_POWER,
    STR_CAT_DRIVE,
    STR_CAT_PROJECTILES,
    STR_CAT_BLOCK,
    STR_CAT_HIT,
    STR_WAVE_BRIGHT,
    STR_WAVE_CRYSTAL,
    STR_WAVE_WOOD,
    STR_AUDIO_MUTED_FMT,          // "%s" = category
    STR_AUDIO_PCT_FMT,            // "%s", "%d" = category, pct
    STR_AUDIO_IS_MUTED_FMT,       // "%s" = category
    STR_RADAR_WAVE_FMT,           // "%s" = wave name

    // --- Command Formatter Connectors ---
    STR_CMD_TWICE,
    STR_CMD_THRICE,
    STR_CMD_NTIMES_FMT,           // "%d"
    STR_CMD_PLUS,
    STR_CMD_OR,

    // --- RGB Color Namer ---
    STR_COL_BLACK,
    STR_COL_WHITE,
    STR_COL_GRAY_VDARK,
    STR_COL_GRAY_DARK,
    STR_COL_GRAY_MID,
    STR_COL_GRAY_LIGHT,
    STR_COL_BROWN_DARK,
    STR_COL_BROWN,
    STR_COL_BEIGE,
    STR_COL_PINK_VIVID,
    STR_COL_PINK_PASTEL,
    STR_COL_RED,
    STR_COL_ORANGE,
    STR_COL_GOLD_YELLOW,
    STR_COL_YELLOW,
    STR_COL_LIME,
    STR_COL_GREEN,
    STR_COL_TURQUOISE,
    STR_COL_CYAN,
    STR_COL_BLUE,
    STR_COL_INDIGO,
    STR_COL_PURPLE,
    STR_COL_MAGENTA,
    STR_COL_FUCHSIA,
    STR_COL_TONE_DARK,
    STR_COL_TONE_LIGHT,
    STR_COL_TONE_VIVID,
    STR_COL_TONE_MUTED,
    STR_COL_COMBINE_FMT,          // "%s", "%s" (order governed by pack.colorToneFirst)

    // --- Common UI / Menus ---
    STR_OPT_GENERIC,
    STR_LOCKED_SUFFIX,
    STR_UNAVAILABLE_SUFFIX,
    STR_NEW_SUFFIX,
    STR_EQUIPPED_SUFFIX,
    STR_POS_OF_FMT,               // "%d", "%d"
    STR_MAIN_MENU,
    STR_MAIN_MENU_POS_FMT,        // "%d" (out of 13)
    STR_TITLE_SCREEN_FMT,         // "%s" = press start
    STR_PRESS_START_FB,
    STR_OK_FB,
    STR_CANCEL_FB,
    STR_CTRL_DISCONNECTED_FB,
    STR_MENU_FB,
    STR_OPTIONS,
    STR_OPTIONS_POS_FMT,          // "%s", "%d" (out of 6)

    // --- Character Fallbacks ---
    STR_EDIT_RANDOM_FB,
    STR_TEAM_RANDOM_FB,
    STR_RANDOM,
    STR_CHAR_IORI_EX,
    STR_CHAR_KYO_NESTS,
    STR_CHAR_MR_KARATE,
    STR_CHAR_SAIKI_BOSS,
    STR_CHAR_NUM_FMT,             // "%d"
    STR_CHAR_GENERIC,
    STR_EMPTY_SLOT,

    // --- Stages (23 verified + Random + Select UI) ---
    STR_STAGE_RANDOM_FALLBACK,
    STR_STAGE_06,
    STR_STAGE_07,
    STR_STAGE_08,
    STR_STAGE_09,
    STR_STAGE_0A,
    STR_STAGE_0B,
    STR_STAGE_0C,
    STR_STAGE_0D,
    STR_STAGE_0E,
    STR_STAGE_0F,
    STR_STAGE_10,
    STR_STAGE_11,
    STR_STAGE_12,
    STR_STAGE_13,
    STR_STAGE_14,
    STR_STAGE_15,
    STR_STAGE_16,
    STR_STAGE_17,
    STR_STAGE_18,
    STR_STAGE_19,
    STR_STAGE_1A,
    STR_STAGE_1B,
    STR_STAGE_1C,
    STR_STAGE_SELECT_HDR,
    STR_STAGE_SELECT_FMT,         // "%s", "%d", "%d"
    STR_STAGE_ITEM_FMT,           // "%s", "%d", "%d"
    STR_STAGE_NUM_FMT,            // "%d"
    STR_STAGE_CONFIRMED_FMT,      // "%s"
    STR_STAGE_CONFIRMED,

    // --- Handicap ---
    STR_HANDY_0,
    STR_HANDY_1,
    STR_HANDY_2,
    STR_HANDY_3,
    STR_HANDY_4,
    STR_HANDY_START_FMT,          // "%s"
    STR_HANDY_START_P2_FMT,       // "%s"
    STR_HANDY_START_NO_VAL,
    STR_HANDY_START_P2_NO_VAL,
    STR_HANDY_CONFIRMED_FMT,      // "%s"
    STR_HANDY_CONFIRMED,

    // --- Options Submenus ---
    STR_OPT_SOUND,
    STR_OPT_GAME,
    STR_OPT_GFX,
    STR_OPT_SYSTEM,
    STR_PCT_FMT,                  // "%d"
    STR_TYPE_A_FB,
    STR_TYPE_B_FB,
    STR_DEFAULTS_RESTORED,
    STR_ROUNDS_FMT,               // "%d"
    STR_SEC_60,
    STR_SEC_99,
    STR_INFINITE,
    STR_FIXED_FB,
    STR_VARIABLE_FB,
    STR_STATIC_FB,
    STR_DYNAMIC_FB,
    STR_ON_FB,
    STR_OFF_FB,
    STR_LANG_JA,
    STR_LANG_EN,
    STR_LANG_DE,
    STR_LANG_IT,
    STR_LANG_ES,
    STR_LANG_FR,
    STR_LANG_ZH_CN,
    STR_LANG_ZH_TW,
    STR_LANG_KO,

    // --- Button Config (19 actions + 26 keys + prompts) ---
    STR_BTN_0,
    STR_BTN_1,
    STR_BTN_2,
    STR_BTN_3,
    STR_BTN_4,
    STR_BTN_5,
    STR_BTN_6,
    STR_BTN_7,
    STR_BTN_8,
    STR_BTN_9,
    STR_BTN_10,
    STR_BTN_11,
    STR_BTN_12,
    STR_BTN_13,
    STR_BTN_14,
    STR_BTN_15,
    STR_BTN_16,
    STR_BTN_17,
    STR_BTN_18,
    STR_KEY_UNASSIGNED,
    STR_KEY_COMMA,
    STR_KEY_PERIOD,
    STR_KEY_SEMICOLON,
    STR_KEY_COLON,
    STR_KEY_SLASH,
    STR_KEY_BACKSLASH,
    STR_KEY_LBRACKET,
    STR_KEY_RBRACKET,
    STR_KEY_MINUS,
    STR_KEY_EQUALS,
    STR_KEY_APOSTROPHE,
    STR_KEY_GRAVE,
    STR_KEY_SPACE,
    STR_KEY_BACKSPACE,
    STR_KEY_UP,
    STR_KEY_DOWN,
    STR_KEY_LEFT,
    STR_KEY_RIGHT,
    STR_KEY_TAB,
    STR_KEY_LSHIFT,
    STR_KEY_RSHIFT,
    STR_KEY_LCTRL,
    STR_KEY_RCTRL,
    STR_KEY_LALT,
    STR_KEY_RALT,
    STR_DEV_KEYBOARD,
    STR_BTN_CFG_INTRO,
    STR_BTN_DEV_P_FMT,            // "%d", "%s"
    STR_BTN_PRESS_KEY_FB,
    STR_BTN_PRESS_P_FMT,          // "%d", "%s"
    STR_BTN_GENERIC,
    STR_BTN_ASSIGNED_FMT,         // "%s", "%s"
    STR_BTN_UNASSIGNED_FMT,       // "%s"
    STR_BTN_UNCHANGED_FMT,        // "%s", "%s"
    STR_CANCELLED,
    STR_P2_COMMA_PREFIX,
    STR_BTN_DEV_FMT,              // "%s", "%s" (pPrefix, dev)
    STR_BTN_DEFAULTS_P2,
    STR_BTN_DEFAULTS,

    // --- Command List ---
    STR_CMD_PAGE_0,
    STR_CMD_PAGE_1,
    STR_CMD_PAGE_2,
    STR_CMD_TYPE_0,
    STR_CMD_TYPE_1,
    STR_CMD_TYPE_2,
    STR_CMD_TYPE_3,
    STR_CMD_TYPE_4,
    STR_MOVE_GENERIC,
    STR_CMD_HDR_CHAR_FMT,         // "%s", "%d", "%s", "%d"
    STR_CMD_HDR_FMT,              // "%d", "%s", "%d"
    STR_CMD_PAGE_HDR_FMT,         // "%d", "%s", "%d"
    STR_CMD_PAGE_EMPTY_FMT,       // "%s"
    STR_CMD_ICON_LEGEND,
    STR_CMD_ICON_CLOSED,
    STR_CMD_PAGE_END,
    STR_CMD_PAGE_START,
    STR_PRACTICE_MENU,
    STR_AUTO_FB,

    // --- Practice / Trials / Missions ---
    STR_TRN_RESUME_FB,
    STR_TRN_DEFAULT_FB,
    STR_TRN_CMDLIST_FB,
    STR_TRN_BTNCFG_FB,
    STR_TRN_CHARSEL_FB,
    STR_TRN_RET_ROOM_FB,
    STR_TRN_RET_MENU_FB,
    STR_OPT_NUM_FMT,              // "%d"
    STR_PAGE_2_FMT,               // "%d"
    STR_TRIAL_COMBO_PREFIX_FMT,   // "%s"
    STR_TRIAL_COMBO_HDR,
    STR_TRIAL_THEN,
    STR_MISSION_OBJ_FMT,          // "%s"
    STR_MISSION_CLEARED,
    STR_TRIAL_MENU_CHAR_FMT,      // "%s", "%d"
    STR_TRIAL_MENU_FMT,           // "%d"
    STR_TRIAL_NUM_FMT,            // "%d"
    STR_TRIAL_LEVEL_FMT,          // "%d"
    STR_TRIAL_CLEARED,
    STR_MISSION_CUR_FMT,          // "%s"
    STR_MISSION_FMT,              // "%s"

    // --- Story / Controller / Char Select / Order Select ---
    STR_CHAPTER_NUM_FMT,          // "%d"
    STR_CHAPTER_SELECT,
    STR_CHAPTER_LOCKED,
    STR_CHOOSE_OPTION,
    STR_TEAM_NUM_FMT,             // "%d"
    STR_TEAM_SELECT,
    STR_CTRL_SELECT_INTRO,
    STR_P1,
    STR_P2,
    STR_CTRL_CENTER,
    STR_CTRL_CONFIRMED,
    STR_CHAR_SELECT_FB,
    STR_P2_COLON_FMT,             // "%s"
    STR_CHAR_SELECTED_FMT,        // "%s"
    STR_CHAR_NUM_SELECTED_FMT,    // "%d"
    STR_COLOR_SELECT,
    STR_COLOR_NUM_FMT,            // "%d"
    STR_COLOR_CONFIRMED,
    STR_CANCELLED_CHAR_FMT,       // "%s"
    STR_REGIST_TEAM_START,
    STR_TEAM_READY,
    STR_TEAM_P2_READY,
    STR_ORDER_HDR_FB,
    STR_ORDER_PROMPT_NAMES,       // "%s", "%s", "%s", "%s"
    STR_ORDER_PROMPT_GENERIC,     // "%s"
    STR_ORDER_ASSIGNED_FB,
    STR_ORDER_CONFIRMED_FMT,      // "%d"
    STR_ORDER_COMPLETE,

    // --- Continue / Win / Gallery / Battle Events ---
    STR_CONTINUE_Q,
    STR_CONFIRMED,
    STR_CONFIRMED_FMT,            // "%s"
    STR_GAME_OVER,
    STR_RESULTS,
    STR_RESULTS_P1_STATS_FMT,     // "%d", "%s", "%d", "%s"
    STR_WIN_SG,
    STR_WIN_PL,
    STR_LOSS_SG,
    STR_LOSS_PL,
    STR_GAL_MUSIC_CAT_TITLE_FMT,  // "%d", "%s"
    STR_GAL_MUSIC_CAT_FMT,        // "%d"
    STR_GAL_TRACK_TITLE_FMT,      // "%d", "%s"
    STR_GAL_TRACK_FMT,            // "%d"
    STR_GAL_VCHAR_CAT_NAME_FMT,   // "%s"
    STR_GAL_VCHAR_CAT_NUM_FMT,    // "%d"
    STR_GAL_VOICE_CAT_FMT,        // "%d"
    STR_GAL_VOICE_NUM_FMT,        // "%d"
    STR_GAL_SYSV_CAT_FMT,         // "%d"
    STR_GAL_SYSV_NUM_FMT,         // "%d"
    STR_GAL_SOUND_NUM_FMT,        // "%d"
    STR_GAL_OPEN_RATE_FMT,        // "%d"
    STR_GAL_OPEN_FMT,
    STR_GAL_MOVIE,
    STR_GAL_ART,
    STR_GAL_ITEM_LOCKED_OF_FMT,   // "%s", "%d", "%d"
    STR_GAL_ITEM_LOCKED_FMT,      // "%s", "%d"
    STR_GAL_ITEM_NAME_OF_FMT,     // "%s", "%d", "%d", "%s"
    STR_GAL_ITEM_NAME_FMT,        // "%s", "%d", "%s"
    STR_GAL_ITEM_OF_FMT,          // "%s", "%d", "%d"
    STR_GAL_ITEM_FMT,             // "%s", "%d"
    STR_GAL_TAB_0,
    STR_GAL_TAB_1,
    STR_GAL_TAB_2,
    STR_GAL_TAB_OF_FMT,           // "%s", "%d"
    STR_GAL_VIEWING_ART,
    STR_GAL_VIEW_CLOSED,
    STR_GAL_CTX_RATE_FMT,         // "%s", "%d"
    STR_GAL_CTX_FMT,              // "%s"
    STR_RANKING,
    STR_RANKING_SCORE,
    STR_RANKING_TA,
    STR_RANKING_BATTLE,
    STR_COMPLETED_EXCL,
    STR_THANK_YOU_FB,
    STR_CONGRATS_EXCL,
    STR_EVT_VICTORY,
    STR_EVT_DEFEAT,
    STR_EVT_P1_WINS,
    STR_EVT_P2_WINS,
    STR_EVT_KO,
    STR_EVT_DOUBLE_KO,
    STR_EVT_PERFECT,
    STR_EVT_TIME_UP,
    STR_EVT_DRAW,
    STR_MENU_PLAYER_DATA,
    STR_MENU_REPLAYS,
    STR_MENU_CUSTOMIZE,
    STR_MENU_STORY,
    STR_PRESS_CONTINUE,
    STR_NEW_CHALLENGER,
    STR_WINNER_PLAYER_FMT,        // "%d"
    STR_SCORE_RANK_TOTAL_FMT,     // "%s", "%d"
    STR_SCORE_LIFE_FMT,           // "%d"
    STR_SCORE_TIME_FMT,           // "%d"
    STR_SCORE_PERFECT_FMT,        // "%d"
    STR_SCORE_STREAK_FMT,         // "%d"
    STR_SCORE_MAXCOMBO_FMT,       // "%d"
    STR_SCORE_DETAIL_FMT,         // "%d", "%s", "%d", "%d", "%d", "%d", "%d", "%d"

    // --- Phase 7: Customize / Profile / Records / Rankings / Replays / Online ---
    STR_P7_CHARSEL_FMT,           // "%s"
    STR_P7_COLOR_EDITOR,
    STR_P7_ZONE1_COL_FMT,         // "%s", "%d", "%s"
    STR_P7_ZONE1_FMT,             // "%s", "%d"
    STR_P7_ZONE_COL_FMT,          // "%d", "%d", "%s"
    STR_P7_ZONE_OF_FMT,           // "%d", "%d"
    STR_P7_ZONE_FMT,              // "%d"
    STR_P7_COL_OF_NAMED_FMT,      // "%d", "%d", "%s", "%s" (idx, cnt, name, newSuffix)
    STR_P7_COL_NAMED_FMT,         // "%d", "%s"
    STR_P7_COL_OF_FMT,            // "%d", "%d"
    STR_P7_COL_APPLIED,
    STR_P7_COL_RESET,
    STR_P7_ICON_LOCKED_FMT,       // "%d", "%d"
    STR_P7_ICON_NAMED_FMT,        // "%d", "%d", "%s", "%s"
    STR_P7_ICON_NUM_FMT,          // "%d", "%d", "%s"
    STR_P7_ICON_HDR_RATE_CUR_FMT, // "%d", "%s"
    STR_P7_ICON_HDR_RATE_FMT,     // "%d"
    STR_P7_ICON_HDR,
    STR_P7_ICON_RATE_CUR_FMT,     // "%d", "%s"
    STR_P7_ICON_RATE_FMT,         // "%d"
    STR_P7_MSG_NAMED_FMT,         // "%d", "%s", "%s"
    STR_P7_MSG_NUM_FMT,           // "%d", "%s"
    STR_P7_MSG_HDR_CUR_FMT,       // "%s"
    STR_P7_MSG_HDR,
    STR_NO_RECORD,
    STR_TIME_MIN_SEC_FMT,         // "%d", "%d"
    STR_TIME_SEC_FMT,             // "%d"
    STR_TIME_HR_MIN_FMT,          // "%d", "%d"
    STR_P7_PREC_HDR,
    STR_P7_PREC_PLAYTIME_STR_FMT, // "%s"
    STR_P7_PREC_PLAYTIME_HM_FMT,  // "%d", "%d"
    STR_P7_PREC_HISCORE_FMT,      // "%d"
    STR_P7_PREC_BEST_TA_FMT,      // "%s"
    STR_P7_PREC_BEST_TA_NONE,
    STR_P7_PREC_BEST_SURV_FMT,    // "%d", "%s"
    STR_P7_PREC_TRIALS_FMT,       // "%d"
    STR_P7_PREC_GALLERY_FMT,      // "%d"
    STR_P7_PREC_RANKED_FMT,       // "%d", "%s", "%d", "%s", "%d"
    STR_P7_PREC_PLAYERMATCH_FMT,  // "%d", "%s", "%d", "%s"
    STR_P7_CREC_TA_PART_FMT,      // "%s"
    STR_P7_CREC_FULL_FMT,         // "%s", "%d", "%s", "%d", "%d", "%d", "%d", "%d"
    STR_P7_RANK_HDR,
    STR_P7_RANK_SCORE_HDR,
    STR_P7_RANK_SCORE_ROW_FMT,    // "%d", "%s", "%d"
    STR_P7_RANK_SURV_HDR,
    STR_P7_RANK_SURV_ROW_FMT,     // "%d", "%s", "%d"
    STR_P7_RANK_TA_HDR,
    STR_PLAYER_GENERIC,
    STR_P7_NEW_RECORD_POS_FMT,    // "%d"
    STR_P7_SAVE_REPLAY,
    STR_P7_VS_DATE_FMT,           // "%s", "%s", "%s"
    STR_P7_REPLAY_SLOT_FMT,       // "%d"
    STR_P7_REPLAY_NUM_FMT,        // "%d"
    STR_P7_REPLAY_SAVED,
    STR_P7_PLAYING,
    STR_P7_PAUSED,
    STR_P7_REPLAY_MENU,
    STR_P7_REPLAYS_PAGE1_FMT,     // "%d"
    STR_P7_PAGE_OF_FMT,           // "%d", "%d"
    STR_P7_SURV_RESULT,
    STR_P7_SURV_WINS_SCORE_FMT,   // "%d", "%d"
    STR_P7_SURV_WINS_FMT,         // "%d"
    STR_P7_ON_MATCH_VS_SIG_FMT,   // "%s", "%s", "%d"
    STR_P7_ON_MATCH_VS_FMT,       // "%s", "%s"
    STR_P7_ON_MATCH_SIG_FMT,      // "%d"
    STR_P7_ON_MATCH_PLAIN,
    STR_P7_ON_ROW_TITLE_VAL_FMT,  // "%s", "%s", "%s", "%d", "%d"
    STR_P7_ON_ROW_TITLE_FMT,      // "%s", "%s", "%d", "%d"
    STR_P7_ON_ROW_VAL_FMT,        // "%s", "%s", "%d", "%d"
    STR_P7_ON_ROW_PLAIN_FMT,      // "%s", "%d", "%d"
    STR_P7_ON_OPT_TITLE_FMT,      // "%s", "%d"
    STR_P7_ON_MENU_HDR_DESC_FMT,  // "%s", "%d", "%d", "%s"
    STR_P7_ON_MENU_HDR_FMT,       // "%s", "%d", "%d"
    STR_P7_ON_MENU_HDR,
    STR_P7_ON_ITEM_DESC_FMT,      // "%s", "%d", "%d", "%s"
    STR_P7_ON_ITEM_FMT,           // "%s", "%d", "%d"
    STR_P7_ON_OPT_NUM_FMT,        // "%d"
    STR_P7_ON_CREATEROOM,
    STR_P7_ON_SEARCHCOND,
    STR_P7_ON_CUSTOMSET,
    STR_P7_ON_MATCHCOND,
    STR_P7_ON_VAL_NUM_FMT,        // "%d"
    STR_P7_ON_ROOMLIST,
    STR_P7_ON_ROOM_NAMED_FMT,     // "%d", "%s"
    STR_P7_ON_ROOM_NUM_FMT,       // "%d"
    STR_P7_ON_ROOM_HDR_FULL_FMT,  // "%s", "%s", "%d"
    STR_P7_ON_ROOM_HDR_NAME_FMT,  // "%s"
    STR_P7_ON_ROOM_HDR,
    STR_P7_ON_MEMBER_FMT,         // "%d", "%s", "%d", "%d", "%d"
    STR_P7_ON_ROOM_SLOT_FMT,      // "%d"
    STR_P7_ON_READY,
    STR_P7_ON_WAITING_READY,
    STR_P7_ON_LEADERBOARD,
    STR_P7_ON_LB_TAB_0,
    STR_P7_ON_LB_TAB_1,
    STR_P7_ON_LB_TAB_2,
    STR_P7_ON_LB_TAB_3,
    STR_P7_ON_LB_GENERIC,
    STR_P7_ON_LB_CUR_FMT,         // "%s"
    STR_P7_ON_LB_POS_NAMED_FMT,   // "%d", "%s", "%d"
    STR_P7_ON_LB_POS_FMT,         // "%d"
    STR_P7_ON_LB_PLAYERDATA,
    STR_P7_ON_PREP_DONE,
    STR_P7_ON_RESULT_FMT,         // "%d", "%s", "%s"
    STR_P7_ON_RANK_UP,
    STR_P7_ON_LEVEL_UP,

    // v1.0.2 additions: Practice/Trial combo readout & empty offline ranking fallback
    STR_COMBO_HITS_DMG_FMT,       // "%d", "%d"
    STR_COMBO_HITS_FMT,           // "%d"
    STR_P7_RANK_EMPTY,

    // v1.1.0 additions: Stage wall audio cue, battle banner toggle, practice hide & cancels
    STR_CAT_WALLS,
    STR_HK_BANNERS_ON,
    STR_HK_BANNERS_OFF,
    STR_PRACTICE_MENU_HIDDEN,
    STR_ROUND_NUM_FMT,            // "%d"
    STR_ROUND_FINAL,
    STR_ROUND_EXTRA,
    STR_TIME_ATTACK_TIME_FMT,     // "%s"
    STR_NEW_RECORD,
    STR_CANCEL_DRIVE,
    STR_CANCEL_HD,
    STR_CANCEL_SUPER,
    STR_CANCEL_MAX,
    STR_P2_MISSION_CLEARED,
    STR_GAL_LOCKED,
    STR_GAL_MUSIC_CAT_LOCKED,
    STR_GAL_VOICE_CAT_LOCKED,

    // v1.2.0 additions: Global Match dual-edition, Challenger intrusion & Unlock rewards
    STR_NEW_CHALLENGER_NAMED_FMT, // "%s" = challenger fighter name
    STR_REWARD_UNLOCKED_FMT,      // "%s" = reward message text

    STR_COUNT
};

// Lifecycle & live language sync
void        I18nInit(const char* configLang); // "auto", "ja", "en", "de", "it", "es", "fr", "zh_cn", "zh_tw", "ko"
void        I18nOnGameLanguageString(const char* kofLangCode);
void        I18nOnGameLanguageId(int kofLangIdx);
LangId      I18nGetActiveLang();
const char* I18nGetActiveLangCode();
bool        I18nIsColorToneFirst();

// Lookup accessors (always return non-null UTF-8)
const char* I18nStr(StrId id);
inline const char* T(StrId id) { return I18nStr(id); }

const char* I18nCmdDesc(int ruleIdx);
const char* I18nCmdNumpad(int ruleIdx);
const char* I18nProfileIcon(int iconId);
const char* I18nCharAd(int charId);
const char* I18nStageAd(int stageIdx);   // 0..22 for stageId 6..28
const char* I18nMovieCue(int flatCueId); // 0..152
