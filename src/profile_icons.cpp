#include "profile_icons.h"
#include "i18n.h"
#include <stdio.h>
#include <string.h>

const char* ProfileIconGetName(int iconId) {
    return I18nProfileIcon(iconId);
}

void DescribeRgbColorEs(int r, int g, int b, char* outBuf, size_t outSize) {
    if (!outBuf || outSize == 0) return;
    if (r < 0) r = 0; if (r > 255) r = 255;
    if (g < 0) g = 0; if (g > 255) g = 255;
    if (b < 0) b = 0; if (b > 255) b = 255;

    float rf = r / 255.0f;
    float gf = g / 255.0f;
    float bf = b / 255.0f;

    float maxc = rf; if (gf > maxc) maxc = gf; if (bf > maxc) maxc = bf;
    float minc = rf; if (gf < minc) minc = gf; if (bf < minc) minc = bf;
    float delta = maxc - minc;
    float lum = (maxc + minc) * 0.5f;
    float sat = (delta < 0.001f) ? 0.0f : (delta / (1.0f - ((lum > 0.5f) ? (2.0f * lum - 1.0f) : (1.0f - 2.0f * lum))));

    // Neutrals (black / white / grays)
    if (lum < 0.09f) {
        _snprintf(outBuf, outSize - 1, "%s", T(STR_COL_BLACK));
        outBuf[outSize - 1] = '\0';
        return;
    }
    if (lum > 0.93f && sat < 0.18f) {
        _snprintf(outBuf, outSize - 1, "%s", T(STR_COL_WHITE));
        outBuf[outSize - 1] = '\0';
        return;
    }
    if (sat < 0.13f) {
        StrId gid = (lum < 0.28f) ? STR_COL_GRAY_VDARK
                  : (lum < 0.52f) ? STR_COL_GRAY_DARK
                  : (lum < 0.76f) ? STR_COL_GRAY_MID
                                  : STR_COL_GRAY_LIGHT;
        _snprintf(outBuf, outSize - 1, "%s", T(gid));
        outBuf[outSize - 1] = '\0';
        return;
    }

    // Hue in degrees [0..360)
    float hue = 0.0f;
    if (delta > 0.0001f) {
        if (maxc == rf)      hue = 60.0f * ((gf - bf) / delta);
        else if (maxc == gf) hue = 60.0f * (((bf - rf) / delta) + 2.0f);
        else                 hue = 60.0f * (((rf - gf) / delta) + 4.0f);
        if (hue < 0.0f) hue += 360.0f;
    }

    // Special warm brown / beige / pink handling
    if (hue >= 14.0f && hue < 44.0f && lum < 0.45f) {
        _snprintf(outBuf, outSize - 1, "%s", T((lum < 0.24f) ? STR_COL_BROWN_DARK : STR_COL_BROWN));
        outBuf[outSize - 1] = '\0';
        return;
    }
    if (hue >= 18.0f && hue < 48.0f && lum >= 0.72f && sat < 0.65f) {
        _snprintf(outBuf, outSize - 1, "%s", T(STR_COL_BEIGE));
        outBuf[outSize - 1] = '\0';
        return;
    }
    if ((hue >= 325.0f || hue < 12.0f) && lum >= 0.65f) {
        _snprintf(outBuf, outSize - 1, "%s", T((sat > 0.6f) ? STR_COL_PINK_VIVID : STR_COL_PINK_PASTEL));
        outBuf[outSize - 1] = '\0';
        return;
    }

    StrId baseId = STR_COL_RED;
    if      (hue < 14.0f || hue >= 342.0f) baseId = STR_COL_RED;
    else if (hue < 38.0f)  baseId = STR_COL_ORANGE;
    else if (hue < 56.0f)  baseId = STR_COL_GOLD_YELLOW;
    else if (hue < 75.0f)  baseId = STR_COL_YELLOW;
    else if (hue < 105.0f) baseId = STR_COL_LIME;
    else if (hue < 155.0f) baseId = STR_COL_GREEN;
    else if (hue < 178.0f) baseId = STR_COL_TURQUOISE;
    else if (hue < 205.0f) baseId = STR_COL_CYAN;
    else if (hue < 245.0f) baseId = STR_COL_BLUE;
    else if (hue < 268.0f) baseId = STR_COL_INDIGO;
    else if (hue < 296.0f) baseId = STR_COL_PURPLE;
    else if (hue < 325.0f) baseId = STR_COL_MAGENTA;
    else                   baseId = STR_COL_FUCHSIA;

    const char* base = T(baseId);
    const char* tone = nullptr;
    if      (lum < 0.27f) tone = T(STR_COL_TONE_DARK);
    else if (lum > 0.74f) tone = T(STR_COL_TONE_LIGHT);
    else if (sat > 0.78f && lum >= 0.38f && lum <= 0.62f) tone = T(STR_COL_TONE_VIVID);
    else if (sat < 0.35f) tone = T(STR_COL_TONE_MUTED);

    if (tone && tone[0]) {
        if (I18nIsColorToneFirst()) {
            _snprintf(outBuf, outSize - 1, T(STR_COL_COMBINE_FMT), tone, base);
        } else {
            _snprintf(outBuf, outSize - 1, T(STR_COL_COMBINE_FMT), base, tone);
        }
    } else {
        _snprintf(outBuf, outSize - 1, "%s", base);
    }
    outBuf[outSize - 1] = '\0';
}
