# KOF XIII Accessibility Mod

[Leer en español](docs/README_ES.md) · [Full English User Guide](docs/README_EN.md)

Full accessibility mod for **The King of Fighters XIII (Steam Edition)** and **THE KING OF FIGHTERS XIII GLOBAL MATCH** designed for blind and low-vision players. Ships as a single, universal, zero-dependency DirectInput proxy DLL (`dinput8.dll`) that automatically detects your edition at runtime — no external runtime, no game file patching, and 100% reversible uninstallation.

## Design Principles

- **Zero cheats and zero unfair advantages:** No macros, no automated inputs, and no hidden gameplay information. Online and offline matches remain 100% fair and faithful to the official game rules.
- **Clean, non-intrusive experience:** No original game files are ever modified, and removing `dinput8.dll` completely restores the stock installation.
- **Screen-reader friendly by default:** Clear, deduplicated speech across every menu and silent speech during live fights so combat relies solely on low-latency stereo audio cues.

---

## Highlights

### 1. Complete Screen-Reader Integration (NVDA, JAWS, Tolk & Windows SAPI5)
Every menu and mode in KOF XIII is spoken cleanly with smart deduplication and zero clutter:
- **Core Menus, Challengers & Rewards:** Title screen, Main Menu (including unlock reward popups with `F6` repeat), Arcade (with *Here Comes a New Challenger* announcements), Versus, Story, Mission, Practice, Tutorial, Online, Gallery, Player Data, Customize, Replays, System/Sound/Game/Display Options (including Global Match 4K display and Input Delay settings), and Button Config.
- **Full Match Setup:** Controller Select, Character Select (all 38 fighters including DLC/EX), Color Select, natural-language Handicap Select, Team Order Select, and Stage Select (all 23 stages with verified artwork names + announces the resolved stage when picking *Random*).
- **Practice, Trials & Command List:** Move lists in **descriptive** or **numpad** notation (`F7`), icon legend, 2-page Practice menu (including `Backspace` hide-menu announcement), Trial combo steps, direct live in-battle Mission prompts, spoken Cancel callouts (*Drive / Hyper Drive / Super / MAX Cancel*) in Practice & Trials, and spoken 2+ hit combo readout in Practice (hits + total damage when Attack Data is visible) and Trial Mode (hits only).
- **Story Mode & Gallery:** Visual-novel dialogue with speaker names, subtitles for all 21 WMV movies, Gallery artwork & Sound/BGM player, and detailed Battle Results.
- **Customize, Records & Online:** Color Editor with real-time RGB color naming in the active language, all **183 visually verified Profile Icons**, Profile Messages, Player & Character Records, Offline Rankings, Replays, and every Online screen (Online Menu, Create Room, Search/Custom Settings, Room List, Room Lobby, Matching, Match Request Challenger notifications, Leaderboards, and Online Results) with clean P1/P2 rollback-safe support.

### 2. Low-Latency Stereo Spatial Combat Audio (Zero Speech During Fights)
Screen-reader speech stays completely silent during live combat so players can react at full fighting-game speed via a lock-free `winmm.dll` stereo PCM synthesizer:
- **Automatic Player-Role Detection:**
  - **Single local player on P1** *(Arcade / Story / Practice / Versus P1 / Online Host)*: Radar tracks P2; projectiles pan relative to P1.
  - **Single local player on P2** *(Versus P2 / Online Guest)*: Radar automatically switches to track P1; projectiles invert relative to P2.
  - **Local 2P or Spectator / Replay:** Opponent radar tick automatically mutes, and projectiles pan symmetrically around the midpoint between both fighters.
- **Opponent Radar Tick:** Stereo-panned pulse whose rate accelerates with proximity and whose pitch distinguishes **crouching**, **standing**, and **airborne** stances. Cycle 3 waveforms (*Bright*, *Crystal*, *Soft wood*) with `Shift+F5`.
- **Stage Walls (Corner Proximity):** Lush, living Gmaj9 harmonic pad that starts hard-panned on the approaching wall's ear, blossoms and glides smoothly inward toward center as you near the corner, and finishes with a delicate harp shimmer upon corner contact; adjustable via `F2`–`F5`.
- **Projectiles (P1 & P2):** Continuous stereo-panned tone pitched higher for incoming threats.
- **Guard, Hits & HUD Gauges:** Guard stance on/off feedback, crisp block hits, Guard Crush alert, distinct ground/air/throw/stun/counter hit signatures, plus stereo-panned health thresholds (50% / 25% / critical), Power stocks (rising 1–5 and descending glissando 4–0), and Hyper Drive (rising 50% / 100% and descending glissando 75% / 50% / 25% / 0%) queued sequentially per player with Power Gauge priority.

### 3. Built-In Audio Description (`Shift+F8` / `F6`)
- **38 Character Select portraits** described automatically after a brief ~360 ms cursor pause.
- **23 Stage Select illustrations** described automatically after a brief ~360 ms cursor pause.
- **21 Pre-rendered WMV movies** (Openings, Story cutscenes, and all Arcade Endings) timed cleanly alongside subtitles with spoiler-free continuity.

### 4. Native 9-Language Localization
All **983 localized strings** (8,847 strings total across 9 languages) — UI labels, command notation, RGB color names, 183 profile icons, and full Audio Description — are compiled directly into `dinput8.dll` and automatically follow KOF XIII's live in-game language setting.

---

## Supported Languages

| Code | Language | Native Name | Live Auto-Sync |
| :--- | :--- | :--- | :---: |
| `ja` | Japanese | 日本語 | Yes |
| `en` | English | English | Yes |
| `de` | German | Deutsch | Yes |
| `it` | Italian | Italiano | Yes |
| `es` | Spanish | Español | Yes |
| `fr` | French | Français | Yes |
| `zh_cn` | Simplified Chinese | 简体中文 | Yes |
| `zh_tw` | Traditional Chinese | 繁體中文 | Yes |
| `ko` | Korean | 한국어 | Yes |

Set `Language=auto` (default) in `kof13_a11y.ini` to follow the game's language automatically in real time, or override with any language code above.

---

## Compatibility

- **Target games (Universal Dual-Edition DLL):**
  - *The King of Fighters XIII* — Steam Edition (Win32 x86, `kofxiii.exe`).
  - *THE KING OF FIGHTERS XIII GLOBAL MATCH* — Steam (Win32 x86, `game.exe`).
- **OS:** Windows 10 / 11 (x64 or x86; mod itself builds as Win32 x86 to match both executables).
- **Screen readers:** NVDA, JAWS, or any reader supported by 32-bit `Tolk.dll`, with automatic fallback to Windows SAPI5.

---

## Installation

1. Download the latest `KOF13_Accessibility_Mod_v1.2.0.zip` from the [GitHub Releases page](https://github.com/Cyrax2001/kof13-accessibility-mod/releases/latest) (or build from source below).
2. Open your game's Steam installation folder:
   - **Steam Edition:** `C:\Program Files (x86)\Steam\steamapps\common\King of Fighters XIII` (next to `kofxiii.exe`)
   - **Global Match:** `C:\Program Files (x86)\Steam\steamapps\common\THE KING OF FIGHTERS XIII GLOBAL MATCH` (next to `game.exe`)
3. Extract all DLL files from the ZIP (**`dinput8.dll`**, **`Tolk.dll`**, **`nvdaControllerClient32.dll`**, **`SAAPI32.dll`**, and **`dolapi32.dll`**) into that folder.
   - Direct support for **NVDA, JAWS, System Access, Dolphin SuperNova, Window-Eyes, ZoomText**, and automatic **Windows SAPI5** fallback works out of the box with no extra downloads.
4. Launch the game normally. You will hear the startup confirmation banner, and `kof13_a11y.ini` will be created automatically on first launch.

You can also use the helper scripts after building:
```powershell
.\scripts\install.ps1                # Installs to KOF XIII Steam Edition
.\scripts\install.ps1 -GlobalMatch   # Installs to KOF XIII Global Match
.\scripts\uninstall.ps1              # Or .\scripts\uninstall.ps1 -GlobalMatch
```

### Uninstallation
Delete `dinput8.dll`, `Tolk.dll`, `nvdaControllerClient32.dll`, `SAAPI32.dll`, and `dolapi32.dll` (and optionally `kof13_a11y.ini` and `kof13_a11y.log`) from your game directory, or run `.\scripts\uninstall.ps1`. No original game files are ever modified.

---

## In-Game Hotkeys

| Hotkey | Action |
| :--- | :--- |
| **`F1`** | Speak quick hotkey help summary |
| **`F2`** | Cycle combat audio category *(Opponent radar, Health, Power gauge, Hyper Drive, Projectiles, Guard, Hits, Stage walls)* |
| **`F3` / `F4`** | Decrease / increase selected combat audio category volume by 10% (`0%` muted – `200%`) |
| **`F5`** | Play a live stereo preview of the selected combat audio category |
| **`Shift + F5`** | Cycle opponent radar tick waveform *(Bright, Crystal, Soft wood)* |
| **`F6`** | Read current context *(Command List page, Trial combo, active Mission, Victory breakdown, or repeat Character/Stage + Audio Description)* |
| **`Shift + F6`** | Toggle on-screen battle announcements *(Round, Stage, K.O., Perfect, Victory/Defeat, Game Over)* |
| **`F7`** | Toggle descriptive vs. numpad command notation (`quarter circle forward + Light Punch` vs. `2 3 6 + A`) |
| **`F8`** | Toggle long menu descriptions on/off |
| **`Shift + F8`** | Toggle Audio Description on/off *(Character Select, Stage Select, and WMV movies)* |
| **`F9`** | Toggle raw translation diagnostic mode |
| **`F11`** | Repeat the last spoken message |
| **`F12`** | Mute / unmute mod speech |
| **`Ctrl + Shift + F12`** | Write a diagnostic flight-recorder snapshot to `kof13_a11y.log` |

---

## Building from Source

### Prerequisites
- **LLVM / Clang** (`clang++`, `llvm-dlltool`, `lld-link`, `llvm-readobj`) targeting `i686-pc-windows-msvc` (on `PATH`, via `$env:LLVM_BIN`, `%LOCALAPPDATA%\Programs\LLVM\bin`, or `C:\Program Files\LLVM\bin`).
- **MSVC + Windows SDK headers & import libs** (either via Visual Studio Build Tools or an `xwin` SDK root at `$env:XWIN_ROOT` / `%LOCALAPPDATA%\Programs\xwin-sdk`).
- **PowerShell 5.1+** on Windows.

### Build, Validate, and Package

```powershell
# 1. Validate all 9 locale packs (UTF-8, exact string counts, printf specifier parity)
.\scripts\validate_locales.ps1

# 2. Compile Win32 x86 dinput8.dll into .\build\dinput8.dll
.\build.ps1

# 3. Validate + build + package release ZIP into .\release\
.\scripts\package_release.ps1
```

---

## Project Structure

```text
kof13-accessibility-mod/
├── build.ps1                    # Portable Win32 x86 Clang/LLD build script
├── CHANGELOG.md                 # Full release history
├── CONTRIBUTING.md              # Bug reporting, translation & PR guidelines
├── LICENSE                      # MIT License + fan-project disclaimer
├── README.md                    # This file
├── docs/
│   ├── ARCHITECTURE.md          # Technical overview of hooks, synth, and i18n
│   ├── README_EN.md             # End-user guide (English)
│   └── README_ES.md             # End-user guide (Spanish)
├── scripts/
│   ├── validate_locales.ps1     # Automated 9-language integrity validator
│   ├── package_release.ps1      # Builds & zips release artifact
│   ├── install.ps1              # Copies build\dinput8.dll to KOF XIII folder
│   └── uninstall.ps1            # Cleanly removes dinput8.dll from KOF XIII folder
└── src/
    ├── proxy_dinput8.cpp        # dinput8.dll proxy entry point & hotkeys
    ├── kof_edition.cpp/.h       # Dual-Edition runtime detector & offset tables (SE + GM)
    ├── kof_hooks.cpp/.h         # 11 ASLR-safe inline hooks (kofxiii.exe & game.exe)
    ├── hook.cpp/.h              # Minimal x86 inline trampoline hook engine
    ├── ui_reader.cpp/.h         # Scaleform UI, menus, Command List, Story, Trials
    ├── phase7_screens.cpp/.h    # Color Editor, Profile Icons, Records, Replays, Online
    ├── profile_icons.cpp/.h     # 183 visually verified profile icon catalog
    ├── command_formatter.cpp/.h # Descriptive & numpad move notation formatter
    ├── combat_radar.cpp/.h      # Spatial combat state tracker & player-role detector
    ├── audio_synth.cpp/.h       # Lock-free winmm.dll stereo PCM synthesizer
    ├── audio_desc.cpp/.h        # Character & Stage Audio Description scheduler
    ├── audio_desc_movies.cpp    # 21 WMV cutscene Audio Description cues
    ├── speech.cpp/.h            # Tolk / NVDA / JAWS / SAPI5 speech backend
    ├── i18n.cpp/.h              # 9-language runtime selector & live game sync
    ├── config.cpp/.h            # kof13_a11y.ini persistence
    ├── logger.cpp/.h            # Flight-recorder ring buffer & file logger
    ├── crt_minimal.cpp          # Minimal zero-external-CRT runtime helpers
    ├── dinput8.def              # Proxy DLL export definitions
    └── locales/
        ├── loc_types.h          # Compile-time-verified LocalePack schema (983 entries)
        └── loc_{ja,en,de,it,es,fr,zh_cn,zh_tw,ko}.cpp
```

---

## Documentation & Contributing

- **[Architecture & Hook Reference](docs/ARCHITECTURE.md)** — How the proxy DLL, Scaleform hooks, combat audio synth, and 9-language packs work.
- **[Contributing Guide](CONTRIBUTING.md)** — How to report bugs (with `Ctrl+Shift+F12` snapshots), polish any of the 9 translations, or submit pull requests.
- **[Changelog](CHANGELOG.md)** — Release notes and version history.

---

## Disclaimer & License

This is an unofficial, non-commercial, fan-made accessibility project created to make *The King of Fighters XIII* playable by blind and low-vision gamers. It is not affiliated with, endorsed by, or sponsored by SNK Corporation. All trademarks and copyrights belong to their respective owners.

Released under the **[MIT License](LICENSE)**. Bundled screen-reader client libraries (`Tolk.dll`, `nvdaControllerClient32.dll`, `SAAPI32.dll`, `dolapi32.dll`) are distributed under their respective upstream open-source licenses — see **[THIRD_PARTY_LICENSES.md](THIRD_PARTY_LICENSES.md)**.
