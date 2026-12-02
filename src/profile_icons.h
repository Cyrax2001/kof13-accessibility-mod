#pragma once
#include <stddef.h>

// ============================================================================
// Phase 7: All 183 Profile Icon Descriptions + Human Spanish RGB Color Namer
// Verified directly against profile_icon.gfx frames 0..182 (183 icons).
// ============================================================================
static constexpr int kProfileIconCount = 183;

const char* ProfileIconGetName(int iconId);

// Converts RGB (0..255 each, or 0xRRGGBB packed) to a natural Spanish color name
// e.g. "Rojo vivo", "Azul marino", "Verde claro", "Negro", "Blanco".
void DescribeRgbColorEs(int r, int g, int b, char* outBuf, size_t outSize);
