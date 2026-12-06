#pragma once
#include <windows.h>

bool KofHooksInstall();
void KofHooksUninstall();
void KofHotkeysPoll();

// Native KOF XIII localization helper (calls Translator::Translate directly, thread-safe)
const char* KofTranslateKey(const char* key);

// Resolves @KEY or raw KEY (e.g. WARNING_MESSAGE28) and cleans HTML/placeholders for speech
void KofResolveText(const char* raw, char* outBuf, size_t outSize);
void KofCleanText(const char* in, char* outBuf, size_t outSize);
bool KofIsReadablePtr(const void* p, size_t len = 4);

// Verified BattleResultManager snapshot (read-only from RVA 0x00431DD0)
struct KofBattleResultData {
    int  winnerPlayerId; // 0 = P1, 1 = P2
    int  lifeBonus;
    int  timeBonus;
    int  perfectBonus;
    int  successiveBonus;
    int  maxComboBonus;
    int  totalScore;
    char rank[4];        // "SS", "S", "A", "B", "C"
};
bool KofReadBattleResult(KofBattleResultData* out);

// Verified GameData::PlayerSlot team roster (read-only from RVA 0x00431E1C, verified @0x4EB1D8)
// Returns true if GameData is initialized and count >= 1; outCharIds[0..count-1] receive fighter IDs.
bool KofReadPlayerTeamCharacters(int pid, int outCharIds[3], int* outCount);
