#pragma once
#include <stddef.h>

// Formats KOF XIII command/tutorial tokens like [LEVER], [2][3][6]+[LP]or[HP], [EX], [DC], [MAXC]
// into clear spoken Spanish (descriptive mode or FGC numpad mode).
void FormatCommandTokens(const char* in, char* out, size_t outSize, bool numpadMode);
