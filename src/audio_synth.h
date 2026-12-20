#pragma once
#include <windows.h>

enum AudioWaveType {
    AUDIO_WAVE_BRIGHT_TICK  = 0, // Crisp bright harmonic tick (default P2 proximity radar)
    AUDIO_WAVE_CRYSTAL_TICK = 1, // Sparkling crystalline ping tick (alternative P2 radar)
    AUDIO_WAVE_WOOD_TICK    = 2, // Warm percussive wood/marimba tick (softer P2 radar)
    AUDIO_WAVE_HARP_CHORD   = 3, // Lush resonant harp/bell timbre (Power Gauge chords)
    AUDIO_WAVE_ENERGY_SWEEP = 4, // Rich synth harmonic sweep (Hyper Drive glissandos)
    AUDIO_WAVE_HEARTBEAT    = 5, // Deep warm organic sub-pulse (Health Bar drops & heartbeat)
    AUDIO_WAVE_ALERT        = 6, // Focused warm mid-low reed pulse (Health tension accents)
    AUDIO_WAVE_BLOCK_TACK   = 7, // Dry band-passed percussive "tack" (Guard height feedback)
    AUDIO_WAVE_PROJ_WHOOSH  = 8, // Filtered aerodynamic rushing whoosh (Flying projectiles)
    AUDIO_WAVE_HIT_IMPACT   = 9,  // Punchy dry physical impact (Low/Mid/High/Air hits)
    AUDIO_WAVE_METAL_CLASH  = 10, // Inharmonic metallic buzz/crack (Throws, Guard Crush, Counter)
    AUDIO_WAVE_SINGING_BOWL = 11  // Warm resonant singing-bowl timbre (Stage wall preview)
};

// Initialize/shutdown the stereo PCM synthesizer (44100 Hz, 16-bit, 2ch via winmm waveOut).
bool AudioSynthInit();
void AudioSynthShutdown();
bool AudioSynthIsReady();

// Master volume in range [0 .. 100] (maps to comfortable headroom under game SFX).
void AudioSynthSetVolume(int volumePercent);

// Immediately silence all active/scheduled voices (used before playing fresh previews).
void AudioSynthStopAll();

// Continuous lock-free singing-bowl ambience for stage corner wall proximity.
//   gain      : target amplitude [0.0 = off .. 1.0+]
//   pan       : target stereo pan [-1.0 = full left .. 0.0 = center .. +1.0 = full right]
//   closeness : [0.0 = outer wall zone .. 1.0 = flush against corner] (enriches upper bowl harmonics)
void AudioSynthSetWallAmbience(float gain, float pan, float closeness);

// Schedule a single synthesized tone on the stereo mixer (non-blocking, thread-safe).
//   wave       : timbre (wood tick / bell chime / alert)
//   freqHz     : base frequency in Hz (e.g. 220 .. 1800)
//   durationMs : total voice duration in milliseconds (10 .. 1200)
//   pan        : stereo pan [-1.0 = full left .. 0.0 = center .. +1.0 = full right]
//   gain       : relative voice amplitude [0.0 .. 1.0]
//   delayMs    : optional start delay in milliseconds for multi-note motifs (0 = immediate)
//   freqEndHz  : optional end frequency for pitch glide (0 = no glide, hold freqHz)
void AudioSynthPlayNote(AudioWaveType wave,
                        float freqHz,
                        int durationMs,
                        float pan,
                        float gain,
                        int delayMs = 0,
                        float freqEndHz = 0.0f);
