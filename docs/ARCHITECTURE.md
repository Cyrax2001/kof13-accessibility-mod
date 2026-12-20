# Architecture & Technical Reference

This document gives contributors a concise map of how **KOF XIII Accessibility Mod** hooks both *The King of Fighters XIII (Steam Edition, `kofxiii.exe`)* and *THE KING OF FIGHTERS XIII GLOBAL MATCH (`game.exe`)* (Win32 x86), synthesizes low-latency stereo combat cues, and manages its 9-language localization engine.

---

## 1. Injection & Proxy Layer (`proxy_dinput8.cpp`, `dinput8.def`)

The mod compiles to a single universal 32-bit (`i686-pc-windows-msvc`) DLL named **`dinput8.dll`** placed next to `kofxiii.exe` (Steam Edition) or `game.exe` (Global Match).

1. On `DLL_PROCESS_ATTACH`, `proxy_dinput8.cpp` loads the genuine Windows system `dinput8.dll` from `%SystemRoot%\System32\dinput8.dll` (on 64-bit Windows, WoW64 transparently redirects to `SysWOW64\dinput8.dll`) and forwards `DirectInput8Create` and standard COM exports via `src/dinput8.def`.
2. A lightweight background thread detects the active edition (`kof_edition.cpp`) using multi-byte code signatures, then initializes configuration (`kof13_a11y.ini`), logging (`kof13_a11y.log`), speech (`speech.cpp`), the stereo PCM synth (`audio_synth.cpp`), hotkeys (`F1`–`F12`), and the ASLR-safe inline hooks (`kof_hooks.cpp`).
3. `crt_minimal.cpp` supplies minimal runtime helpers so `dinput8.dll` carries zero external MSVC redistributable dependencies beyond standard Windows system DLLs (`kernel32`, `user32`, `ole32`, `oleaut32`, `winmm`).

---

## 2. Dual-Edition Offset Tables & Inline Hooks (`kof_edition.cpp`, `hook.cpp`, `kof_hooks.cpp`)

All hooks compute their target addresses as `GetModuleHandleA(NULL) + RVA` (ASLR-safe) and verify exact prologue byte signatures before patching (`hook.cpp`). If any signature mismatches (e.g., an unsupported executable build), that hook is safely skipped and logged rather than crashing the game.

| # | Hook | Steam Edition (`kofxiii.exe`) | Global Match (`game.exe`) | Purpose |
| :-: | :--- | :---: | :---: | :--- |
| 1 | `GfxNode::InvokeEvent` | `0x000EA1F0` | `0x001B4D40` | Captures Scaleform UI navigation, focus changes, Character/Stage Select, Command List, Practice, Story, Gallery, and Battle Results |
| 2 | `ExternalInterface::Callback` | `0x00138270` | `0x00206A30` | Captures ActionScript → C++ calls (`kofxGetLanguage`, room creation/search, Color Editor, Profile Icons, Replays, Online lobby, sound/BGM challenger triggers, button binds) |
| 3 | `GFxMovieView::SetExternalInterfaceRetVal` | `0x00265610` | `0x003A2A50` | Captures C++ → ActionScript return values (including the active game language ID returned by `kofxGetLanguage`) |
| 4 | `Translator::Translate` | `0x000A5770` | `0x0016FA30` | Reads native localized game strings directly from the game's string tables (keys, labels, dialogue, descriptions) |
| 5 | `GetMovieCaption` / `ResolveCaptionText` | `0x000A5D40` | `0x001E7470` | Captures localized WMV cutscene subtitles for Story Mode, Openings, and Arcade Endings |
| 6 | `BuildActiveMissionText` | `0x00051B00` | `0x000BE600` | Captures live in-battle Mission objectives (Survival / Time Attack / Trial prompts) |
| 7 | `Avatar::PostCombatEvent` | `0x0000D080` | `0x00047E20` | Real-time fight telemetry: hits, blocks, guard crush, throws, stuns, counters, and match state transitions |
| 8 | `MissileController::OnRectUpdate` | `0x00085E10` | `0x0014AEC0` | Real-time active projectile bounding boxes & owners (P1 vs. P2) for stereo threat panning (with rollback deduplication) |
| 9 | `WmvPlayer::Open` | `0x00120940` | `0x001E8890` | Detects which of the 21 WMV cutscenes opened to load its Audio Description cue timeline |
| 10 | `WmvPlayer::Play` | `0x00121030` | `0x001E9210` | Starts synchronized Audio Description playback alongside movie captions |
| 11 | `WmvPlayer::Close` | `0x00120E60` | `0x001E9040` | Stops Audio Description cleanly when a movie finishes or is skipped |

---

## 3. UI Screen Reader Pipeline (`ui_reader.cpp`, `phase7_screens.cpp`, `command_formatter.cpp`, `profile_icons.cpp`)

- **Screen-state tracking:** `ui_reader.cpp` correlates Scaleform movie paths, `InvokeEvent` names, and `ExternalInterface` calls to maintain structured context for every menu, dialog, and overlay.
- **Specialized subsystems:**
  - `command_formatter.cpp` converts KOF XIII's embedded command icon tokens into either natural descriptive notation or fighting-game numpad notation (`F7`), localized via the active `LocalePack`.
  - `phase7_screens.cpp` handles advanced screens: Color Editor (converting live RGB triples to localized human color names), Profile Icon selector, Profile Messages, Player/Character Records, Offline Rankings, Replays, and Online Lobby / Room Search / Leaderboards.
  - `profile_icons.cpp` indexes all 183 visually verified profile icons.
- **Speech backend (`speech.cpp`):** Loads 32-bit `Tolk.dll` dynamically if present (routing to NVDA / JAWS + optional Braille output), otherwise falls back automatically to Windows SAPI5 COM speech on a dedicated worker thread with queue/interrupt and debounce support.

---

## 4. Stereo Spatial Combat Audio (`combat_radar.cpp`, `audio_synth.cpp`)

During active gameplay rounds, screen-reader speech is intentionally silenced and replaced by real-time stereo audio:

- **Audio engine (`audio_synth.cpp`):** Lock-free ring-buffered 44.1 kHz 16-bit stereo PCM synthesizer outputting through `winmm.dll` (`waveOut*`). Zero heap allocations on the audio render thread.
- **Automatic player-role detection (`combat_radar.cpp`):**
  - Inspects active controller/AI assignments to classify each match as `LOCAL_P1`, `LOCAL_P2`, `LOCAL_2P`, or `SPECTATOR`.
  - In `LOCAL_P1` / `LOCAL_P2`, the opponent radar tick tracks the enemy's horizontal delta (stereo pan + tick rate) and vertical posture (crouching / standing / airborne pitch), and incoming projectiles pan relative to the local player's position.
  - In `LOCAL_2P` and `SPECTATOR`, the radar tick automatically disables and projectiles pan symmetrically around the midpoint between both fighters.
- **Live mixer:** 8 independent volume categories (`0%–200%`, including Stage walls) plus 3 selectable radar tick waveforms (`Bright`, `Crystal`, `Soft wood`), persisted to `kof13_a11y.ini`.

---

## 5. Audio Description (`audio_desc.cpp`, `audio_desc_movies.cpp`)

- **Portraits & Stages (`audio_desc.cpp`):** Schedules a ~360 ms dwell timer after cursor movement on Character Select (38 fighters) and Stage Select (23 stages) so fast browsing stays snappy while pausing speaks the visual description. Pressing `F6` repeats the current item + description immediately.
- **Movies (`audio_desc_movies.cpp`):** Maps all 21 WMV filenames to timestamped Audio Description cue arrays coordinated with `WmvPlayer::Open/Play/Close` and native movie captions.

---

## 6. 9-Language Localization Architecture (`i18n.h`, `i18n.cpp`, `src/locales/`)

- **Schema (`src/locales/loc_types.h`):** Defines `LocalePack` containing fixed-size `const char*` tables totaling **983 strings per language** (`ui`, `cmdDesc[53]`, `cmdNumpad[53]`, `profileIcons[183]`, `charAd[38]`, `stageAd[23]`, `movieCues[153]`), all UTF-8 encoded.
- **Compile-time & CI verification:**
  - `static_assert` checks guarantee every table matches its exact enum count at compile time.
  - `scripts/validate_locales.ps1` verifies valid UTF-8, zero empty strings, exact entry counts, and 100% `printf` format-specifier parity (`%s`, `%d`, `%u`, `%.1f`, `%%`, etc.) between every locale and the canonical reference pack (`loc_es.cpp`).
- **Live language synchronization (`i18n.cpp`):**
  - KOF XIII's internal `kofxGetLanguage()` enum (`0=ja, 1=en, 2=zh_cn, 3=zh_tw, 4=fr, 5=it, 6=de, 7=es, 8=ko`) differs from the visual order in `option_systemoption.lua` (`0=ja, 1=en, 2=de, 3=it, 4=es, 5=fr, 6=zh_cn, 7=zh_tw, 8=ko`).
  - `kKofxApiMap` in `i18n.cpp` translates the `kofxGetLanguage()` return value captured by `SetExternalInterfaceRetVal` into the mod's `LangId`, so switching the game's language in System Options immediately switches the mod's active language when `Language=auto`.
  - Before the first `kofxGetLanguage()` call completes (e.g., startup banner), the mod falls back cleanly to the Windows UI language (`GetUserDefaultUILanguage` resolved dynamically from `kernel32.dll`), defaulting to English if outside the 9 supported locales.
