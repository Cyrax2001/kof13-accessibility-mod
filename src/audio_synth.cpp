#include "audio_synth.h"
#include "logger.h"
#include <mmsystem.h>
#include <stdint.h>
#include <string.h>

namespace {

static constexpr int   kSampleRate   = 44100;
static constexpr int   kNumChannels  = 2;
static constexpr int   kNumBuffers   = 4;
static constexpr int   kFramesPerBuf = 512; // ~11.6 ms per buffer
static constexpr int   kMaxVoices    = 40;
static constexpr float kPi           = 3.14159265358979323846f;
static constexpr float kTwoPi        = 6.28318530717958647692f;
static constexpr float kHalfPi       = 1.57079632679489661923f;

// Dynamic winmm.dll function pointers (no static import dependency)
typedef MMRESULT (WINAPI *waveOutOpenFn)(LPHWAVEOUT, UINT, LPCWAVEFORMATEX, DWORD_PTR, DWORD_PTR, DWORD);
typedef MMRESULT (WINAPI *waveOutCloseFn)(HWAVEOUT);
typedef MMRESULT (WINAPI *waveOutPrepareHeaderFn)(HWAVEOUT, LPWAVEHDR, UINT);
typedef MMRESULT (WINAPI *waveOutUnprepareHeaderFn)(HWAVEOUT, LPWAVEHDR, UINT);
typedef MMRESULT (WINAPI *waveOutWriteFn)(HWAVEOUT, LPWAVEHDR, UINT);
typedef MMRESULT (WINAPI *waveOutResetFn)(HWAVEOUT);

static HMODULE                  g_winmm                  = nullptr;
static waveOutOpenFn            g_pWaveOutOpen           = nullptr;
static waveOutCloseFn           g_pWaveOutClose          = nullptr;
static waveOutPrepareHeaderFn   g_pWaveOutPrepareHeader  = nullptr;
static waveOutUnprepareHeaderFn g_pWaveOutUnprepareHeader = nullptr;
static waveOutWriteFn           g_pWaveOutWrite          = nullptr;
static waveOutResetFn           g_pWaveOutReset          = nullptr;

struct SynthVoice {
    bool          active;
    AudioWaveType wave;
    float         phase;
    float         freqStart;
    float         freqEnd;
    float         gainL;
    float         gainR;
    int           delaySamples;
    int           sampleIndex;
    int           totalSamples;
    int           attackSamples;
    float         decayRate; // exponential decay factor per normalized [0..1] duration
    float         bpLow;     // 2-pole SVF state (for dry percussion & aerodynamic noise)
    float         bpBand;    // 2-pole SVF bandpass output
    uint32_t      rngState;  // fast per-voice Xorshift32 noise generator
};

static CRITICAL_SECTION g_cs;
static bool             g_csInit     = false;
static HWAVEOUT         g_hWaveOut   = nullptr;
static HANDLE           g_hEvent     = nullptr;
static HANDLE           g_hThread    = nullptr;
static volatile LONG    g_running    = 0;
static volatile LONG    g_ready      = 0;
static float            g_masterGain = 0.45f; // default ~65% mapped to clean headroom

static SynthVoice       g_voices[kMaxVoices];
static WAVEHDR          g_headers[kNumBuffers];
static int16_t          g_pcmBufs[kNumBuffers][kFramesPerBuf * kNumChannels];

struct WallAmbienceState {
    float targetGain;
    float targetPan;
    float targetCloseness;
    float curGain;
    float curPan;
    float curCloseness;
    float phaseG3a;  // 196.00 Hz (G3 root)
    float phaseG3b;  // 196.78 Hz (G3 chorus partner)
    float phaseD4a;  // 293.66 Hz (D4 pure fifth)
    float phaseD4b;  // 294.62 Hz (D4 chorus partner)
    float phaseA4;   // 440.00 Hz (A4 luminous 9th — blooms mid-zone)
    float phaseB4;   // 493.88 Hz (B4 warm major 3rd — blooms closer)
    float phaseD5;   // 587.33 Hz (D5 crystalline halo — blooms near corner)
    float phaseG5;   // 783.99 Hz (G5 upper shimmer — blooms at corner edge)
    float lfo1;      // 0.53 Hz slow organic breath
    float lfo2;      // 0.83 Hz asymmetric shimmer on 9th/3rd
    float lfo3;      // 1.27 Hz gentle crystalline swell on upper halo
};

static WallAmbienceState g_wall = {0};

// ============================================================================
// Self-contained math helpers (-nostdlib friendly, no CRT math needed)
// ============================================================================
static inline float ClampF(float v, float lo, float hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

// High-accuracy sine for arbitrary phase (wraps cleanly into [-pi, pi])
static inline float FastSin(float x) {
    // Wrap into [-pi, pi]
    int k = (int)(x * (1.0f / kTwoPi));
    x -= (float)k * kTwoPi;
    if (x > kPi)       x -= kTwoPi;
    else if (x < -kPi) x += kTwoPi;

    // Fold into [-pi/2, pi/2] for max polynomial precision
    if (x > kHalfPi)       x = kPi - x;
    else if (x < -kHalfPi) x = -kPi - x;

    float x2 = x * x;
    // 7th-order Taylor series on [-pi/2, pi/2]: max error < 0.00015
    return x * (1.0f - x2 * (0.16666667f - x2 * (0.008333333f - x2 * 0.0001984127f)));
}

static inline float FastCos(float x) {
    return FastSin(x + kHalfPi);
}

// Smooth monotonic approximation of exp(-x) for x >= 0
static inline float FastExpNeg(float x) {
    if (x <= 0.0f) return 1.0f;
    if (x >= 12.0f) return 0.0f;
    float d = 1.0f + x * (1.0f + x * (0.5f + x * (0.16666667f + x * 0.04166667f)));
    return 1.0f / d;
}

// Musical soft-limiter: transparent below 0.85, smoothly saturates above so overlapping cues never harshly clip
static inline float SoftClip(float x) {
    float ax = (x < 0.0f) ? -x : x;
    if (ax <= 0.85f) return x;
    float excess = ax - 0.85f;
    float limited = 0.85f + 0.145f * (excess / (excess + 0.145f));
    return (x < 0.0f) ? -limited : limited;
}

// Fast white noise in [-1.0 .. +1.0] (Xorshift32, zero CRT dependency)
static inline float NextNoise(uint32_t& state) {
    uint32_t x = state ? state : 0xA341316Cu;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    state = x;
    return ((float)(int32_t)(x >> 8) * (1.0f / 8388608.0f)) - 1.0f;
}

// 2-pole Chamberlin State-Variable Bandpass Filter (stable & ultra-clean for pitched noise!)
static inline float SvfBandpass(float input, float freqHz, float damping, float& low, float& band) {
    float f = 2.0f * FastSin(kPi * ClampF(freqHz, 60.0f, 8000.0f) * (1.0f / (float)kSampleRate));
    if (f > 0.85f) f = 0.85f;
    low  += f * band;
    float high = input - low - damping * band;
    band += f * high;
    // Guard against numerical blowup
    if (band > 4.0f) band = 4.0f; else if (band < -4.0f) band = -4.0f;
    if (low  > 4.0f) low  = 4.0f; else if (low  < -4.0f) low  = -4.0f;
    return band;
}

// ============================================================================
// Audio mixing & rendering
// ============================================================================
static void RenderBuffer(int16_t* outInterleaved, int numFrames) {
    float mixL[kFramesPerBuf];
    float mixR[kFramesPerBuf];
    memset(mixL, 0, sizeof(mixL));
    memset(mixR, 0, sizeof(mixR));

    EnterCriticalSection(&g_cs);
    float master = g_masterGain;

    for (int v = 0; v < kMaxVoices; ++v) {
        SynthVoice& voice = g_voices[v];
        if (!voice.active) continue;

        for (int i = 0; i < numFrames; ++i) {
            if (voice.delaySamples > 0) {
                voice.delaySamples--;
                continue;
            }
            if (voice.sampleIndex >= voice.totalSamples) {
                voice.active = false;
                break;
            }

            float tNorm = (float)voice.sampleIndex / (float)voice.totalSamples;

            // Envelope: smooth linear attack + exponential decay + gentle tail fade-out
            float env = 1.0f;
            if (voice.sampleIndex < voice.attackSamples) {
                env = (float)voice.sampleIndex / (float)voice.attackSamples;
            } else {
                float decayT = (float)(voice.sampleIndex - voice.attackSamples) /
                               (float)(voice.totalSamples - voice.attackSamples + 1);
                env = FastExpNeg(decayT * voice.decayRate);
            }
            // Final 4ms de-click tail
            int rem = voice.totalSamples - voice.sampleIndex;
            if (rem < 176) {
                env *= (float)rem * (1.0f / 176.0f);
            }

            // Instantaneous frequency
            float freq = voice.freqStart;
            if (voice.freqEnd > 0.0f) {
                freq = voice.freqStart + (voice.freqEnd - voice.freqStart) * tNorm;
            }

            // Waveform synthesis by timbre (normalized for strong, clear full-scale presence)
            float sample = 0.0f;
            float ph = voice.phase;
            switch (voice.wave) {
                case AUDIO_WAVE_BRIGHT_TICK: {
                    // Crisp, bright plucked/harmonic tick that cuts cleanly through combat SFX
                    float transient = FastExpNeg(tNorm * 4.5f);
                    float shimmer   = FastExpNeg(tNorm * 2.2f);
                    freq *= (1.0f + 0.04f * transient);
                    sample = FastSin(ph) * 0.62f
                           + FastSin(ph * 2.0f) * (0.34f * shimmer)
                           + FastSin(ph * 3.0f) * (0.20f * shimmer)
                           + FastSin(ph * 4.0f) * (0.11f * transient)
                           + FastSin(ph * 5.0f) * (0.07f * transient);
                    break;
                }
                case AUDIO_WAVE_CRYSTAL_TICK: {
                    // Ultra-bright crystalline bell/glass ping
                    float transient = FastExpNeg(tNorm * 4.0f);
                    float shimmer   = FastExpNeg(tNorm * 1.8f);
                    sample = FastSin(ph) * 0.58f
                           + FastSin(ph * 2.0f) * (0.32f * shimmer)
                           + FastSin(ph * 3.0f) * (0.22f * shimmer)
                           + FastSin(ph * 4.5f) * (0.15f * transient);
                    break;
                }
                case AUDIO_WAVE_WOOD_TICK: {
                    // Warm organic marimba/wood-block tick
                    float transient = FastExpNeg(tNorm * 6.5f);
                    freq *= (1.0f + 0.07f * transient);
                    sample = FastSin(ph) * 0.88f
                           + FastSin(ph * 2.0f) * (0.22f * transient)
                           + FastSin(ph * 3.0f) * (0.06f * transient);
                    break;
                }
                case AUDIO_WAVE_HARP_CHORD: {
                    // Lush acoustic/electric harp bell for Power Gauge chords
                    float bright = FastExpNeg(tNorm * 2.0f);
                    float air    = FastExpNeg(tNorm * 4.5f);
                    sample = FastSin(ph) * 0.66f
                           + FastSin(ph * 2.0f) * (0.28f * bright)
                           + FastSin(ph * 3.0f) * (0.14f * bright)
                           + FastSin(ph * 4.0f) * (0.07f * air);
                    break;
                }
                case AUDIO_WAVE_ENERGY_SWEEP: {
                    // Expressive charging-energy harmonic synth for Hyper Drive glissandos
                    // Gentle shimmer modulation so sweeps feel alive & energetic
                    float shimmer = 0.85f + 0.15f * FastSin(tNorm * 32.0f);
                    sample = (FastSin(ph) * 0.54f
                           + FastSin(ph * 2.0f) * 0.27f
                           + FastSin(ph * 3.0f) * 0.19f
                           + FastSin(ph * 4.0f) * 0.11f
                           + FastSin(ph * 5.0f) * 0.06f) * shimmer;
                    break;
                }
                case AUDIO_WAVE_HEARTBEAT: {
                    // Deep, warm, organic low-end pulse/glissando for Health Bar cues
                    float punch = FastExpNeg(tNorm * 4.0f);
                    sample = FastSin(ph) * 0.88f
                           + FastSin(ph * 2.0f) * (0.22f * punch)
                           + FastSin(ph * 3.0f) * (0.06f * punch);
                    break;
                }
                case AUDIO_WAVE_ALERT: {
                    // Focused warm mid-low reed/brass accent for urgent Health Bar chords
                    sample = FastSin(ph) * 0.72f
                           + FastSin(ph * 2.0f) * 0.22f
                           + FastSin(ph * 3.0f) * 0.18f
                           + FastSin(ph * 4.0f) * 0.06f;
                    break;
                }
                case AUDIO_WAVE_BLOCK_TACK: {
                    // Crisp dry percussive "tack" (tight resonant bandpass noise + ultra-short wood click, NO musical ring!)
                    float n = NextNoise(voice.rngState);
                    float bp = SvfBandpass(n, freq, 0.22f, voice.bpLow, voice.bpBand);
                    float click = FastSin(ph) * FastExpNeg(tNorm * 14.0f);
                    sample = bp * 1.35f + click * 0.55f;
                    break;
                }
                case AUDIO_WAVE_PROJ_WHOOSH: {
                    // Aerodynamic rushing air whoosh + pulsing flutter (100% distinct from bells/ticks/blocks!)
                    float n = NextNoise(voice.rngState);
                    float air = SvfBandpass(n, freq, 0.35f, voice.bpLow, voice.bpBand);
                    float flutter = 0.72f + 0.28f * FastSin(tNorm * 26.0f);
                    float coreTone = FastSin(ph * 0.5f) * 0.28f + FastSin(ph) * 0.22f;
                    sample = (air * 1.40f + coreTone) * flutter;
                    break;
                }
                case AUDIO_WAVE_HIT_IMPACT: {
                    // Dry physical impact: tight pitch-dropping body thud + crisp filtered slap transient
                    float n = NextNoise(voice.rngState);
                    float slap = SvfBandpass(n, ClampF(freq * 2.4f, 350.0f, 4500.0f), 0.55f, voice.bpLow, voice.bpBand);
                    float slapEnv = FastExpNeg(tNorm * 9.0f);
                    sample = FastSin(ph) * 0.82f + slap * (0.55f * slapEnv);
                    break;
                }
                case AUDIO_WAVE_METAL_CLASH: {
                    // Inharmonic metallic buzz/crack for Throws, Guard Crush, and Counter Hit accents
                    float n = NextNoise(voice.rngState);
                    float grit = SvfBandpass(n, ClampF(freq * 1.8f, 500.0f, 5500.0f), 0.40f, voice.bpLow, voice.bpBand);
                    float metal = FastSin(ph) * 0.48f
                                + FastSin(ph * 1.4142f) * 0.34f
                                + FastSin(ph * 2.732f) * 0.24f;
                    sample = metal * 0.82f + grit * (0.35f * FastExpNeg(tNorm * 5.0f));
                    break;
                }
                case AUDIO_WAVE_SINGING_BOWL: {
                    // Lush chorused harmonic pad voice for blooming Maj9 wall preview
                    float lfo = 0.88f + 0.12f * FastSin(tNorm * 9.5f);
                    float softWin = (tNorm < 0.22f) ? (tNorm / 0.22f) : 1.0f;
                    sample = (FastSin(ph) * 0.52f
                            + FastSin(ph * 1.0042f) * 0.28f
                            + FastSin(ph * 2.0f) * (0.16f * (0.6f + 0.4f * tNorm))
                            + FastSin(ph * 3.0f) * (0.06f * (1.0f - tNorm * 0.3f))) * lfo * softWin;
                    break;
                }
            }

            voice.phase += kTwoPi * freq * (1.0f / (float)kSampleRate);
            if (voice.phase > kTwoPi) {
                voice.phase -= kTwoPi;
            }

            float s = sample * env * master;
            mixL[i] += s * voice.gainL;
            mixR[i] += s * voice.gainR;
            voice.sampleIndex++;
        }
    }

    // Continuous stage-wall blooming Gmaj9 harmonic pad (smooth per-sample glide, organic chorus & polyrhythmic breath)
    if (g_wall.curGain > 0.0004f || g_wall.targetGain > 0.0004f) {
        const float invSr  = 1.0f / (float)kSampleRate;
        const float dG3a   = kTwoPi * 196.00f * invSr;
        const float dG3b   = kTwoPi * 196.78f * invSr;
        const float dD4a   = kTwoPi * 293.66f * invSr;
        const float dD4b   = kTwoPi * 294.62f * invSr;
        const float dA4    = kTwoPi * 440.00f * invSr;
        const float dB4    = kTwoPi * 493.88f * invSr;
        const float dD5    = kTwoPi * 587.33f * invSr;
        const float dG5    = kTwoPi * 783.99f * invSr;
        const float dLfo1  = kTwoPi * 0.53f   * invSr;
        const float dLfo2  = kTwoPi * 0.83f   * invSr;
        const float dLfo3  = kTwoPi * 1.27f   * invSr;
        const float smoothGain = 0.00085f; // ~27ms velvety fade in/out
        const float smoothMove = 0.0014f;  // ~16ms responsive stereo glide

        for (int i = 0; i < numFrames; ++i) {
            g_wall.curGain      += (g_wall.targetGain      - g_wall.curGain)      * smoothGain;
            g_wall.curPan       += (g_wall.targetPan       - g_wall.curPan)       * smoothMove;
            g_wall.curCloseness += (g_wall.targetCloseness - g_wall.curCloseness) * smoothMove;

            if (g_wall.curGain <= 0.0002f && g_wall.targetGain <= 0.0002f) {
                g_wall.curGain = 0.0f;
                break;
            }

            float cl = ClampF(g_wall.curCloseness, 0.0f, 1.0f);

            // Asymmetric slow breathing so every voice in the Maj9 chord feels alive
            float b1 = 0.84f + 0.16f * FastSin(g_wall.lfo1);
            float b2 = 0.72f + 0.28f * FastSin(g_wall.lfo2);
            float b3 = 0.70f + 0.30f * FastSin(g_wall.lfo3);

            // Smooth progressive bloom curves for upper chord extensions as fighter nears corner
            float wA4 = ClampF((cl - 0.12f) / 0.88f, 0.0f, 1.0f);
            float wB4 = ClampF((cl - 0.30f) / 0.70f, 0.0f, 1.0f);
            float wD5 = ClampF((cl - 0.52f) / 0.48f, 0.0f, 1.0f);
            float wG5 = ClampF((cl - 0.70f) / 0.30f, 0.0f, 1.0f);
            wA4 *= wA4;
            wB4 *= wB4;
            wD5 *= wD5;
            wG5 *= wG5;

            // Warm root + fifth core (present from outer wall zone)
            float core = (FastSin(g_wall.phaseG3a) * 0.34f + FastSin(g_wall.phaseG3b) * 0.22f) * b1
                       + (FastSin(g_wall.phaseD4a) * 0.22f + FastSin(g_wall.phaseD4b) * 0.16f)
                         * (0.65f + 0.35f * cl) * (0.88f + 0.12f * FastCos(g_wall.lfo1));

            // Luminous blooming upper extensions (A4 9th, B4 maj3rd, D5 halo, G5 glass shimmer)
            float bloom = FastSin(g_wall.phaseA4) * (0.20f * wA4 * b2)
                        + FastSin(g_wall.phaseB4) * (0.17f * wB4 * (1.44f - b2))
                        + FastSin(g_wall.phaseD5) * (0.14f * wD5 * b3)
                        + FastSin(g_wall.phaseG5) * (0.09f * wG5 * (1.40f - b3));

            float scale = g_wall.curGain * master;
            float pCore = ClampF(g_wall.curPan, -1.0f, 1.0f);
            float angCore = (pCore + 1.0f) * (kPi * 0.25f);

            // Slight stereo shimmer width on the upper bloom while staying anchored to the wall side
            float spread = 0.12f * cl * FastSin(g_wall.lfo2);
            float pBloom = ClampF(pCore + spread, -1.0f, 1.0f);
            float angBloom = (pBloom + 1.0f) * (kPi * 0.25f);

            mixL[i] += (core * FastCos(angCore) + bloom * FastCos(angBloom)) * scale;
            mixR[i] += (core * FastSin(angCore) + bloom * FastSin(angBloom)) * scale;

            g_wall.phaseG3a += dG3a;  if (g_wall.phaseG3a > kTwoPi) g_wall.phaseG3a -= kTwoPi;
            g_wall.phaseG3b += dG3b;  if (g_wall.phaseG3b > kTwoPi) g_wall.phaseG3b -= kTwoPi;
            g_wall.phaseD4a += dD4a;  if (g_wall.phaseD4a > kTwoPi) g_wall.phaseD4a -= kTwoPi;
            g_wall.phaseD4b += dD4b;  if (g_wall.phaseD4b > kTwoPi) g_wall.phaseD4b -= kTwoPi;
            g_wall.phaseA4  += dA4;   if (g_wall.phaseA4  > kTwoPi) g_wall.phaseA4  -= kTwoPi;
            g_wall.phaseB4  += dB4;   if (g_wall.phaseB4  > kTwoPi) g_wall.phaseB4  -= kTwoPi;
            g_wall.phaseD5  += dD5;   if (g_wall.phaseD5  > kTwoPi) g_wall.phaseD5  -= kTwoPi;
            g_wall.phaseG5  += dG5;   if (g_wall.phaseG5  > kTwoPi) g_wall.phaseG5  -= kTwoPi;
            g_wall.lfo1     += dLfo1; if (g_wall.lfo1     > kTwoPi) g_wall.lfo1     -= kTwoPi;
            g_wall.lfo2     += dLfo2; if (g_wall.lfo2     > kTwoPi) g_wall.lfo2     -= kTwoPi;
            g_wall.lfo3     += dLfo3; if (g_wall.lfo3     > kTwoPi) g_wall.lfo3     -= kTwoPi;
        }
    }
    LeaveCriticalSection(&g_cs);

    for (int i = 0; i < numFrames; ++i) {
        float l = SoftClip(mixL[i]);
        float r = SoftClip(mixR[i]);
        int32_t il = (int32_t)(l * 32400.0f);
        int32_t ir = (int32_t)(r * 32400.0f);
        if (il > 32767)  il = 32767;
        if (il < -32768) il = -32768;
        if (ir > 32767)  ir = 32767;
        if (ir < -32768) ir = -32768;
        outInterleaved[i * 2 + 0] = (int16_t)il;
        outInterleaved[i * 2 + 1] = (int16_t)ir;
    }
}

static DWORD WINAPI AudioThreadProc(LPVOID) {
    // Prime all buffers
    for (int i = 0; i < kNumBuffers; ++i) {
        memset(&g_headers[i], 0, sizeof(WAVEHDR));
        memset(g_pcmBufs[i], 0, sizeof(g_pcmBufs[i]));
        g_headers[i].lpData = (LPSTR)g_pcmBufs[i];
        g_headers[i].dwBufferLength = (DWORD)sizeof(g_pcmBufs[i]);
        if (g_pWaveOutPrepareHeader(g_hWaveOut, &g_headers[i], sizeof(WAVEHDR)) == MMSYSERR_NOERROR) {
            g_pWaveOutWrite(g_hWaveOut, &g_headers[i], sizeof(WAVEHDR));
        }
    }

    while (InterlockedCompareExchange(&g_running, 1, 1) == 1) {
        WaitForSingleObject(g_hEvent, 40);
        if (InterlockedCompareExchange(&g_running, 1, 1) != 1) break;

        for (int i = 0; i < kNumBuffers; ++i) {
            if ((g_headers[i].dwFlags & WHDR_DONE) != 0) {
                RenderBuffer(g_pcmBufs[i], kFramesPerBuf);
                g_pWaveOutWrite(g_hWaveOut, &g_headers[i], sizeof(WAVEHDR));
            }
        }
    }

    if (g_hWaveOut) {
        g_pWaveOutReset(g_hWaveOut);
        for (int i = 0; i < kNumBuffers; ++i) {
            if ((g_headers[i].dwFlags & WHDR_PREPARED) != 0) {
                g_pWaveOutUnprepareHeader(g_hWaveOut, &g_headers[i], sizeof(WAVEHDR));
            }
        }
        g_pWaveOutClose(g_hWaveOut);
        g_hWaveOut = nullptr;
    }
    return 0;
}

} // namespace

bool AudioSynthInit() {
    if (InterlockedCompareExchange(&g_ready, 1, 1) == 1) return true;

    if (!g_csInit) {
        InitializeCriticalSection(&g_cs);
        g_csInit = true;
    }
    memset(g_voices, 0, sizeof(g_voices));
    memset(&g_wall, 0, sizeof(g_wall));

    g_winmm = LoadLibraryW(L"winmm.dll");
    if (!g_winmm) {
        LogWarn("[AUDIO] Failed to load winmm.dll; stereo combat cues disabled.");
        return false;
    }

    g_pWaveOutOpen            = (waveOutOpenFn)GetProcAddress(g_winmm, "waveOutOpen");
    g_pWaveOutClose           = (waveOutCloseFn)GetProcAddress(g_winmm, "waveOutClose");
    g_pWaveOutPrepareHeader   = (waveOutPrepareHeaderFn)GetProcAddress(g_winmm, "waveOutPrepareHeader");
    g_pWaveOutUnprepareHeader = (waveOutUnprepareHeaderFn)GetProcAddress(g_winmm, "waveOutUnprepareHeader");
    g_pWaveOutWrite           = (waveOutWriteFn)GetProcAddress(g_winmm, "waveOutWrite");
    g_pWaveOutReset           = (waveOutResetFn)GetProcAddress(g_winmm, "waveOutReset");

    if (!g_pWaveOutOpen || !g_pWaveOutClose || !g_pWaveOutPrepareHeader ||
        !g_pWaveOutUnprepareHeader || !g_pWaveOutWrite || !g_pWaveOutReset) {
        LogWarn("[AUDIO] Missing waveOut exports in winmm.dll.");
        return false;
    }

    g_hEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!g_hEvent) {
        LogWarn("[AUDIO] Failed to create waveOut sync event.");
        return false;
    }

    WAVEFORMATEX wfx;
    memset(&wfx, 0, sizeof(wfx));
    wfx.wFormatTag      = WAVE_FORMAT_PCM;
    wfx.nChannels       = kNumChannels;
    wfx.nSamplesPerSec  = kSampleRate;
    wfx.wBitsPerSample  = 16;
    wfx.nBlockAlign     = (WORD)(wfx.nChannels * (wfx.wBitsPerSample / 8));
    wfx.nAvgBytesPerSec = wfx.nSamplesPerSec * wfx.nBlockAlign;

    MMRESULT res = g_pWaveOutOpen(&g_hWaveOut, WAVE_MAPPER, &wfx,
                                  (DWORD_PTR)g_hEvent, 0, CALLBACK_EVENT);
    if (res != MMSYSERR_NOERROR || !g_hWaveOut) {
        LogWarn("[AUDIO] waveOutOpen failed (MMRESULT=%u). Stereo combat cues unavailable.", (unsigned)res);
        CloseHandle(g_hEvent);
        g_hEvent = nullptr;
        return false;
    }

    InterlockedExchange(&g_running, 1);
    g_hThread = CreateThread(nullptr, 0, AudioThreadProc, nullptr, 0, nullptr);
    if (!g_hThread) {
        LogWarn("[AUDIO] Failed to spawn stereo audio thread.");
        InterlockedExchange(&g_running, 0);
        g_pWaveOutClose(g_hWaveOut);
        g_hWaveOut = nullptr;
        CloseHandle(g_hEvent);
        g_hEvent = nullptr;
        return false;
    }

    InterlockedExchange(&g_ready, 1);
    LogInfo("[AUDIO] Stereo PCM engine initialized (44100 Hz, 16-bit, 2ch, %d x %d frames).",
            kNumBuffers, kFramesPerBuf);
    return true;
}

void AudioSynthShutdown() {
    InterlockedExchange(&g_ready, 0);
    InterlockedExchange(&g_running, 0);

    if (g_hEvent) {
        SetEvent(g_hEvent);
    }
    if (g_hThread) {
        WaitForSingleObject(g_hThread, 600);
        CloseHandle(g_hThread);
        g_hThread = nullptr;
    }
    if (g_hEvent) {
        CloseHandle(g_hEvent);
        g_hEvent = nullptr;
    }
    if (g_winmm) {
        FreeLibrary(g_winmm);
        g_winmm = nullptr;
    }
    if (g_csInit) {
        DeleteCriticalSection(&g_cs);
        g_csInit = false;
    }
}

bool AudioSynthIsReady() {
    return InterlockedCompareExchange(&g_ready, 1, 1) == 1;
}

void AudioSynthSetVolume(int volumePercent) {
    if (volumePercent < 0) volumePercent = 0;
    if (volumePercent > 200) volumePercent = 200;
    // 0.0 .. 2.0 dynamic boost range (musical soft limiter prevents harsh clipping above 0.85)
    float g = (float)volumePercent / 100.0f;
    if (g_csInit) {
        EnterCriticalSection(&g_cs);
        g_masterGain = g;
        LeaveCriticalSection(&g_cs);
    } else {
        g_masterGain = g;
    }
}

void AudioSynthStopAll() {
    if (!g_csInit) return;
    EnterCriticalSection(&g_cs);
    for (int i = 0; i < kMaxVoices; ++i) {
        g_voices[i].active = false;
    }
    g_wall.targetGain      = 0.0f;
    g_wall.targetCloseness = 0.0f;
    LeaveCriticalSection(&g_cs);
}

void AudioSynthSetWallAmbience(float gain, float pan, float closeness) {
    if (!g_csInit || !AudioSynthIsReady()) return;
    gain      = ClampF(gain, 0.0f, 2.0f);
    pan       = ClampF(pan, -1.0f, 1.0f);
    closeness = ClampF(closeness, 0.0f, 1.0f);
    EnterCriticalSection(&g_cs);
    // If fading in from silence, snap pan immediately to the new wall side so it doesn't sweep across from the old side
    if (g_wall.curGain <= 0.001f && gain > 0.001f) {
        g_wall.curPan       = pan;
        g_wall.curCloseness = closeness;
    }
    g_wall.targetGain      = gain;
    g_wall.targetPan       = pan;
    g_wall.targetCloseness = closeness;
    LeaveCriticalSection(&g_cs);
}

void AudioSynthPlayNote(AudioWaveType wave,
                        float freqHz,
                        int durationMs,
                        float pan,
                        float gain,
                        int delayMs,
                        float freqEndHz) {
    if (!AudioSynthIsReady()) return;
    if (durationMs < 8) durationMs = 8;
    if (durationMs > 1500) durationMs = 1500;
    if (delayMs < 0) delayMs = 0;

    pan  = ClampF(pan, -1.0f, 1.0f);
    gain = ClampF(gain, 0.0f, 2.5f);

    // Constant-power stereo panning
    float angle = (pan + 1.0f) * (kPi * 0.25f);
    float gL = FastCos(angle) * gain;
    float gR = FastSin(angle) * gain;

    int totalSamples  = (durationMs * kSampleRate) / 1000;
    int delaySamples  = (delayMs * kSampleRate) / 1000;
    int attackSamples = 176;
    if (wave == AUDIO_WAVE_BRIGHT_TICK || wave == AUDIO_WAVE_CRYSTAL_TICK) {
        attackSamples = 53; // ~1.2ms snappy bright attack
    } else if (wave == AUDIO_WAVE_WOOD_TICK) {
        attackSamples = 88; // ~2.0ms warm wood attack
    } else if (wave == AUDIO_WAVE_BLOCK_TACK || wave == AUDIO_WAVE_HIT_IMPACT) {
        attackSamples = 35; // ~0.8ms ultra-crisp percussive transient
    } else if (wave == AUDIO_WAVE_METAL_CLASH) {
        attackSamples = 44; // ~1.0ms metallic clash attack
    } else if (wave == AUDIO_WAVE_PROJ_WHOOSH) {
        attackSamples = 308; // ~7ms silky aerodynamic whoosh entry
    } else if (wave == AUDIO_WAVE_ENERGY_SWEEP) {
        attackSamples = 440; // ~10ms silky energy swell attack
    } else if (wave == AUDIO_WAVE_HEARTBEAT) {
        attackSamples = 220; // ~5ms warm organic thump attack
    } else if (wave == AUDIO_WAVE_SINGING_BOWL) {
        attackSamples = 1760; // ~40ms silky singing-bowl swell
    }
    if (attackSamples > totalSamples / 3) attackSamples = totalSamples / 3;
    if (attackSamples < 1) attackSamples = 1;

    float decayRate = 2.4f;
    if (wave == AUDIO_WAVE_BRIGHT_TICK)       decayRate = 3.2f;
    else if (wave == AUDIO_WAVE_CRYSTAL_TICK) decayRate = 2.8f;
    else if (wave == AUDIO_WAVE_WOOD_TICK)    decayRate = 3.6f;
    else if (wave == AUDIO_WAVE_HARP_CHORD)   decayRate = 2.1f;
    else if (wave == AUDIO_WAVE_ENERGY_SWEEP) decayRate = 1.3f;
    else if (wave == AUDIO_WAVE_HEARTBEAT)    decayRate = 2.6f;
    else if (wave == AUDIO_WAVE_ALERT)        decayRate = 1.9f;
    else if (wave == AUDIO_WAVE_BLOCK_TACK)   decayRate = 5.2f;
    else if (wave == AUDIO_WAVE_PROJ_WHOOSH)  decayRate = 1.6f;
    else if (wave == AUDIO_WAVE_HIT_IMPACT)   decayRate = 3.8f;
    else if (wave == AUDIO_WAVE_METAL_CLASH)  decayRate = 2.8f;
    else if (wave == AUDIO_WAVE_SINGING_BOWL) decayRate = 0.85f;

    EnterCriticalSection(&g_cs);
    int slot = -1;
    for (int i = 0; i < kMaxVoices; ++i) {
        if (!g_voices[i].active) {
            slot = i;
            break;
        }
    }
    // If full, steal the oldest active voice
    if (slot < 0) {
        int bestProgress = -1;
        slot = 0;
        for (int i = 0; i < kMaxVoices; ++i) {
            if (g_voices[i].sampleIndex > bestProgress) {
                bestProgress = g_voices[i].sampleIndex;
                slot = i;
            }
        }
    }

    SynthVoice& v = g_voices[slot];
    v.active        = true;
    v.wave          = wave;
    v.phase         = 0.0f;
    v.freqStart     = freqHz;
    v.freqEnd       = freqEndHz;
    v.gainL         = gL;
    v.gainR         = gR;
    v.delaySamples  = delaySamples;
    v.sampleIndex   = 0;
    v.totalSamples  = totalSamples;
    v.attackSamples = attackSamples;
    v.decayRate     = decayRate;
    v.bpLow         = 0.0f;
    v.bpBand        = 0.0f;
    v.rngState      = (uint32_t)(GetTickCount() ^ ((uint32_t)slot * 2654435761u) ^ (uint32_t)(freqHz * 17.0f));
    LeaveCriticalSection(&g_cs);
}
