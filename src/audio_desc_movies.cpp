#include "audio_desc.h"
#include <string.h>

// ============================================================================
// Pre-rendered WMV Audio Description Cue Timelines (All 21 Videos, 153 Cues)
// Localized cue text lives in LocalePack::movieCues[0..152] for all 9 languages.
// ============================================================================
namespace {

static const MovieAdCue kOpeningCues[] = {
    {   800,  0 }, {  6800,  1 }, { 13000,  2 }, { 17000,  3 },
    { 29000,  4 }, { 36500,  5 }, { 43000,  6 }, { 58500,  7 },
    { 76500,  8 }, { 81000,  9 }, { 89000, 10 }, { 97000, 11 }
};

static const MovieAdCue kAcOpeningCues[] = {
    {  1000, 12 }, {  7000, 13 }, { 20500, 14 }, { 29500, 15 },
    { 38500, 16 }, { 43000, 17 }, { 57500, 18 }
};

static const MovieAdCue kOpeningLongCues[] = {
    {   800, 19 }, {  7500, 20 }, { 13500, 21 }, { 27500, 22 },
    { 33500, 23 }, { 43000, 24 }, { 52000, 25 }, { 67500, 26 },
    { 73500, 27 }, {103000, 28 }, {115500, 29 }, {121500, 30 },
    {127000, 31 }, {130000, 32 }, {139500, 33 }, {145500, 34 }
};

static const MovieAdCue kStory00Cues[] = {
    {   100, 35 }, {  9500, 36 }, { 13200, 37 }, { 24200, 38 },
    { 38000, 39 }, { 43000, 40 }, { 58000, 41 }
};

static const MovieAdCue kStory01Cues[] = {
    {   200, 42 }, {  3600, 43 }, {  7200, 44 }, { 18000, 45 },
    { 24000, 46 }, { 33300, 47 }, { 40200, 48 }, { 46000, 49 },
    { 63500, 50 }
};

static const MovieAdCue kStory02Cues[] = {
    {     0, 51 }, {  5500, 52 }, { 13800, 53 }, { 18000, 54 },
    { 26000, 55 }, { 31500, 56 }, { 37800, 57 }, { 51500, 58 },
    { 55200, 59 }
};

static const MovieAdCue kStory03Cues[] = {
    {   200, 60 }, {  8500, 61 }, { 16000, 62 }, { 26000, 63 },
    { 36000, 64 }, { 42000, 65 }, { 47500, 66 }, { 54000, 67 },
    { 64500, 68 }, { 73500, 69 }, { 97500, 70 }, {100200, 71 }
};

static const MovieAdCue kEd00Cues[] = {
    { 11200, 72 }, { 32000, 73 }, { 48200, 74 }, { 63000, 75 },
    { 68000, 76 }, { 76500, 77 }
};

static const MovieAdCue kEd01Cues[] = {
    {   400, 78 }, {  5200, 79 }, { 14600, 80 }, { 44200, 81 }
};

static const MovieAdCue kEd02Cues[] = {
    {   500, 82 }, {  9000, 83 }, { 26800, 84 }, { 36000, 85 },
    { 44000, 86 }
};

static const MovieAdCue kEd03Cues[] = {
    {     0, 87 }, {  6200, 88 }, { 10200, 89 }, { 14800, 90 },
    { 20500, 91 }, { 26800, 92 }, { 35800, 93 }
};

static const MovieAdCue kEd04Cues[] = {
    {     0, 94 }, { 22000, 95 }, { 26800, 96 }, { 36000, 97 },
    { 50000, 98 }, { 56800, 99 }, { 62800, 100 }
};

static const MovieAdCue kEd05Cues[] = {
    {     0, 101 }, {  8500, 102 }, { 22500, 103 }, { 40000, 104 },
    { 48500, 105 }
};

static const MovieAdCue kEd06Cues[] = {
    {     0, 106 }, { 14800, 107 }, { 29500, 108 }, { 35500, 109 },
    { 47500, 110 }, { 53800, 111 }, { 62500, 112 }, { 74800, 113 },
    { 81500, 114 }
};

static const MovieAdCue kEd07Cues[] = {
    {   400, 115 }, { 14800, 116 }, { 49800, 117 }, { 54000, 118 },
    { 66000, 119 }, {107200, 120 }
};

static const MovieAdCue kEd08Cues[] = {
    {     0, 121 }, { 20800, 122 }, { 26800, 123 }, { 42000, 124 },
    { 59500, 125 }, { 84000, 126 }
};

static const MovieAdCue kEd09Cues[] = {
    {   200, 127 }, { 18000, 128 }, { 35500, 129 }, { 39200, 130 },
    { 48000, 131 }, { 56500, 132 }, { 63000, 133 }
};

static const MovieAdCue kEd0ACues[] = {
    {   100, 134 }, {  5400, 135 }, { 11400, 136 }, { 17400, 137 },
    { 23400, 138 }, { 29500, 139 }, { 35400, 140 }, { 40400, 141 }
};

static const MovieAdCue kEd0BCues[] = {
    {     0, 142 }, {  9000, 143 }, { 21000, 144 }
};

static const MovieAdCue kEd0CCues[] = {
    {   200, 145 }, { 16800, 146 }, { 22500, 147 }, { 26500, 148 },
    { 39000, 149 }, { 47500, 150 }
};

static const MovieAdCue kEdFFCues[] = {
    {   400, 151 }, {  4800, 152 }
};

static const MovieAdScript kAllMovieScripts[] = {
    { "opening",      kOpeningCues,     (int)(sizeof(kOpeningCues) / sizeof(kOpeningCues[0])) },
    { "ac_opening",   kAcOpeningCues,   (int)(sizeof(kAcOpeningCues) / sizeof(kAcOpeningCues[0])) },
    { "opening_long", kOpeningLongCues, (int)(sizeof(kOpeningLongCues) / sizeof(kOpeningLongCues[0])) },
    { "story_00",     kStory00Cues,     (int)(sizeof(kStory00Cues) / sizeof(kStory00Cues[0])) },
    { "story_01",     kStory01Cues,     (int)(sizeof(kStory01Cues) / sizeof(kStory01Cues[0])) },
    { "story_02",     kStory02Cues,     (int)(sizeof(kStory02Cues) / sizeof(kStory02Cues[0])) },
    { "story_03",     kStory03Cues,     (int)(sizeof(kStory03Cues) / sizeof(kStory03Cues[0])) },
    { "ed_00",        kEd00Cues,        (int)(sizeof(kEd00Cues) / sizeof(kEd00Cues[0])) },
    { "ed_01",        kEd01Cues,        (int)(sizeof(kEd01Cues) / sizeof(kEd01Cues[0])) },
    { "ed_02",        kEd02Cues,        (int)(sizeof(kEd02Cues) / sizeof(kEd02Cues[0])) },
    { "ed_03",        kEd03Cues,        (int)(sizeof(kEd03Cues) / sizeof(kEd03Cues[0])) },
    { "ed_04",        kEd04Cues,        (int)(sizeof(kEd04Cues) / sizeof(kEd04Cues[0])) },
    { "ed_05",        kEd05Cues,        (int)(sizeof(kEd05Cues) / sizeof(kEd05Cues[0])) },
    { "ed_06",        kEd06Cues,        (int)(sizeof(kEd06Cues) / sizeof(kEd06Cues[0])) },
    { "ed_07",        kEd07Cues,        (int)(sizeof(kEd07Cues) / sizeof(kEd07Cues[0])) },
    { "ed_08",        kEd08Cues,        (int)(sizeof(kEd08Cues) / sizeof(kEd08Cues[0])) },
    { "ed_09",        kEd09Cues,        (int)(sizeof(kEd09Cues) / sizeof(kEd09Cues[0])) },
    { "ed_0A",        kEd0ACues,        (int)(sizeof(kEd0ACues) / sizeof(kEd0ACues[0])) },
    { "ed_0B",        kEd0BCues,        (int)(sizeof(kEd0BCues) / sizeof(kEd0BCues[0])) },
    { "ed_0C",        kEd0CCues,        (int)(sizeof(kEd0CCues) / sizeof(kEd0CCues[0])) },
    { "ed_FF",        kEdFFCues,        (int)(sizeof(kEdFFCues) / sizeof(kEdFFCues[0])) }
};

static const int kNumAllMovieScripts = (int)(sizeof(kAllMovieScripts) / sizeof(kAllMovieScripts[0]));

} // namespace

const MovieAdScript* AudioDescFindMovieScript(const char* cleanStem) {
    if (!cleanStem || !cleanStem[0]) return nullptr;
    for (int i = 0; i < kNumAllMovieScripts; ++i) {
        if (_stricmp(cleanStem, kAllMovieScripts[i].movieName) == 0) {
            return &kAllMovieScripts[i];
        }
    }
    return nullptr;
}
