#include "command_formatter.h"
#include "i18n.h"
#include <stdio.h>
#include <string.h>

// Ordered from longest multi-token motions to single tokens (exact 53-rule order matching LocalePack::cmdDesc / cmdNumpad)
static const char* const MOTION_PATTERNS[kCmdRuleCount] = {
    // Classic KOF Super / Desperation / NEO MAX motions (0..14)
    "[2][3][6][3][2][1][4]",
    "[2][1][4][1][2][3][6]",
    "[2][3][6][2][3][6]",
    "[2][1][4][2][1][4]",
    "[6][3][2][1][4][6]",
    "[4][1][2][3][6][4]",
    "[4][1][2][3][6]",
    "[6][3][2][1][4]",
    "[2][3][6]",
    "[2][1][4]",
    "[6][2][3]",
    "[4][2][1]",
    "[6][6]",
    "[4][4]",
    "[2][2]",

    // Simultaneous button combinations (15..19)
    "[LP][HP]",
    "[LK][HK]",
    "[LP][LK]",
    "[HP][HK]",
    "[LK][HP]",

    // Single direction tokens (20..27)
    "[1]", "[2]", "[3]", "[4]", "[6]", "[7]", "[8]", "[9]",

    // Single attack & system buttons (28..36)
    "[LP]", "[LK]", "[HP]", "[HK]", "[LEVER]", "[ICON_START]", "[EX]", "[DC]", "[MAXC]",

    // Japanese condition & modifier tags used in command_list.lua (37..52)
    "[\xE7\xA9\xBA\xE4\xB8\xAD\xE8\xBF\x91\xE8\xB7\x9D\xE9\x9B\xA2]", // [空中近距離]
    "[\xE8\xBF\x91\xE8\xB7\x9D\xE9\x9B\xA2]",                         // [近距離]
    "[\xE7\xA9\xBA\xE4\xB8\xAD\xE5\x8F\xAF]",                         // [空中可]
    "[\xE7\xA9\xBA\xE4\xB8\xAD]",                                     // [空中]
    "[\xE6\xBA\x9C\xE3\x82\x81]",                                     // [溜め]
    "[\xE6\x8A\xBC\xE3\x81\x97\xE7\xB6\x9A\xE3\x81\x91]",             // [押し続け]
    "[\xE9\x80\xA3\xE6\x89\x93\xE5\x8F\xAF]",                         // [連打可]
    "[\xE9\x80\xA3\xE6\x89\x93]",                                     // [連打]
    "[\xE6\xB4\xBE\xE7\x94\x9F]",                                     // [派生]
    "[\xE5\xA3\x81\xE4\xBB\x98\xE8\xBF\x91]",                         // [壁付近]
    "[\xE3\x83\xA2\xE3\x83\xBC\xE3\x83\x89\xE7\x99\xBA\xE5\x8B\x95]", // [モード発動]
    "[\xE4\xB8\xAD\xE3\x81\xAB-S]",                                   // [中に-S]
    "[\xE4\xB8\xAD\xE3\x81\xAB-E]",                                   // [中に-E]
    "[PUSH4]",
    "[4\xE7\xA7\x92\xE6\x8A\xBC\xE3\x81\x97]",                        // [4秒押し]
    "[24\xE7\xA7\x92\xE6\x8A\xBC\xE3\x81\x97]"                        // [24秒押し]
};

static void AppendTokenText(char* out, size_t& j, size_t outSize, const char* txt) {
    if (!txt || !txt[0]) return;
    if (j > 0 && out[j - 1] != ' ' && out[j - 1] != '(' && txt[0] != ',' && txt[0] != '.') {
        if (j + 1 < outSize) out[j++] = ' ';
    }
    for (size_t k = 0; txt[k] != '\0' && j + 1 < outSize; k++) {
        out[j++] = txt[k];
    }
}

void FormatCommandTokens(const char* in, char* out, size_t outSize, bool numpadMode) {
    if (!out || outSize == 0) return;
    out[0] = '\0';
    if (!in || !in[0]) return;

    size_t j = 0;
    size_t len = strlen(in);

    for (size_t i = 0; i < len && j + 1 < outSize; ) {
        if (in[i] == '[') {
            // Special [MODE] token used in Tutorial MAX Cancel objectives -> "Hyper Drive (LK+HP)" in active language
            if (i + 6 <= len && strncmp(in + i, "[MODE]", 6) == 0) {
                char modeBuf[128];
                _snprintf(modeBuf, sizeof(modeBuf) - 1, "%s (%s)",
                          T(STR_CAT_DRIVE), numpadMode ? I18nCmdNumpad(19) : I18nCmdDesc(19));
                modeBuf[sizeof(modeBuf) - 1] = '\0';
                AppendTokenText(out, j, outSize, modeBuf);
                i += 6;
                continue;
            }
            bool matched = false;
            for (int r = 0; r < kCmdRuleCount; r++) {
                size_t plen = strlen(MOTION_PATTERNS[r]);
                if (i + plen <= len && strncmp(in + i, MOTION_PATTERNS[r], plen) == 0) {
                    const char* rep = numpadMode ? I18nCmdNumpad(r) : I18nCmdDesc(r);
                    AppendTokenText(out, j, outSize, rep);
                    i += plen;
                    matched = true;
                    break;
                }
            }
            if (matched) continue;
        }

        // Sequence arrows ⇒ (E2 87 92) or → (E2 86 92) -> localized ", then " / ", luego "
        if (i + 3 <= len && (unsigned char)in[i] == 0xE2 &&
            ((unsigned char)in[i + 1] == 0x87 || (unsigned char)in[i + 1] == 0x86) &&
            (unsigned char)in[i + 2] == 0x92) {
            while (j > 0 && out[j - 1] == ' ') j--;
            const char* conn = T(STR_TRIAL_THEN);
            for (size_t k = 0; conn && conn[k] != '\0' && j + 1 < outSize; k++) {
                out[j++] = conn[k];
            }
            i += 3;
            while (i < len && in[i] == ' ') i++;
            continue;
        }

        // Full-width Japanese parentheses （ ） -> space/ignore cleanly
        if (i + 3 <= len && (unsigned char)in[i] == 0xEF && (unsigned char)in[i + 1] == 0xBC &&
            ((unsigned char)in[i + 2] == 0x88 || (unsigned char)in[i + 2] == 0x89)) {
            if (j > 0 && out[j - 1] != ' ') out[j++] = ' ';
            i += 3;
            continue;
        }

        // Japanese middle dot ・ -> ", " between sequential command tokens
        if (i + 3 <= len && (unsigned char)in[i] == 0xE3 && (unsigned char)in[i + 1] == 0x83 && (unsigned char)in[i + 2] == 0xBB) {
            if (i > 0 && in[i - 1] == ']' && i + 3 < len && in[i + 3] == '[') {
                AppendTokenText(out, j, outSize, ",");
            } else if (j > 0 && out[j - 1] != ' ') {
                out[j++] = ' ';
            }
            i += 3;
            continue;
        }

        // Multiplication sign ×2 / ×3 (UTF-8: C3 97)
        if (i + 3 <= len && (unsigned char)in[i] == 0xC3 && (unsigned char)in[i + 1] == 0x97 && in[i + 2] >= '2' && in[i + 2] <= '9') {
            if (in[i + 2] == '2')      AppendTokenText(out, j, outSize, T(STR_CMD_TWICE));
            else if (in[i + 2] == '3') AppendTokenText(out, j, outSize, T(STR_CMD_THRICE));
            else {
                char rep[32];
                _snprintf(rep, sizeof(rep) - 1, T(STR_CMD_NTIMES_FMT), (int)(in[i + 2] - '0'));
                rep[sizeof(rep) - 1] = '\0';
                AppendTokenText(out, j, outSize, rep);
            }
            i += 3;
            continue;
        }

        // Handle "+" between commands (e.g. [2][3][6]+[LP])
        if (in[i] == '+' && (i > 0 || (i + 1 < len && in[i + 1] == '['))) {
            AppendTokenText(out, j, outSize, T(STR_CMD_PLUS));
            i++;
            continue;
        }

        // Handle "or" between tokens (e.g. [LP]or[HP] or [4]or[6])
        if ((in[i] == 'o' && i + 1 < len && in[i + 1] == 'r') &&
            (i > 0 && in[i - 1] == ']') && (i + 2 < len && in[i + 2] == '[')) {
            AppendTokenText(out, j, outSize, T(STR_CMD_OR));
            i += 2;
            continue;
        }

        // Normalize consecutive spaces
        if (in[i] == ' ') {
            if (j > 0 && out[j - 1] != ' ') out[j++] = ' ';
            i++;
            continue;
        }

        // Add space between a previously expanded token and normal text if needed
        if (i > 0 && in[i - 1] == ']' && in[i] != ',' && in[i] != '.' && in[i] != ':' && in[i] != ';' && in[i] != ')' && j > 0 && out[j - 1] != ' ') {
            if (j + 1 < outSize) out[j++] = ' ';
        }

        out[j++] = in[i++];
    }

    while (j > 0 && out[j - 1] == ' ') j--;
    out[j] = '\0';
}
