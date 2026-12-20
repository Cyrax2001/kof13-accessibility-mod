# KOF XIII Accessibility Mod (v1.2)

Full accessibility mod for **The King of Fighters XIII (Steam Edition)** and **THE KING OF FIGHTERS XIII GLOBAL MATCH** built for blind and low-vision players.

Ships as a single universal, self-contained proxy DLL (`dinput8.dll`) that automatically detects your edition at runtime and provides full screen-reader support across every menu and mode, low-latency stereo spatial combat audio, automatic player-role detection, and complete Audio Description — natively localized into **all 9 official KOF XIII languages**.

## Design Principles

- **Zero cheats and zero unfair advantages:** No macros, no automated inputs, and no hidden gameplay information. Both offline and online matches follow the exact official game rules.
- **Clean and 100% reversible:** No original game files are ever modified; simply delete `dinput8.dll` to uninstall completely.

---

## Key Features

### 1. Full Screen-Reader Support (NVDA, JAWS, Tolk & SAPI5)
- **Menus, Challengers & Rewards:** Title screen, Main Menu (including unlock reward announcements repeatable with `F6`), every submenu (Arcade with *Here Comes a New Challenger* announcements, Versus, Story, Mission, Practice, Tutorial, Online, Gallery, Player Data, Customize, Replays, Options including Global Match 4K display and Input Delay settings, and Button Config).
- **Full Match Setup:** Controller Select, Character Select (all 38 fighters including DLC/EX), Color Select, natural-language Handicap Select, Team Order Select, and Stage Select (all 23 stages with verified artwork names + announces the chosen stage when picking *Random*).
- **Practice, Trials & Command List:** Move lists in descriptive or numpad notation (`F7`), icon legend, 2-page Practice menu (including `Backspace` hide-menu feedback), Trial combo steps, direct live in-battle missions, spoken Cancel callouts (*Drive / Hyper Drive / Super / MAX Cancel*) in Practice & Trials, and spoken 2+ hit combo readout in Practice (hits + total damage when Attack Data is visible) and Trial Mode (hits only).
- **Story Mode & Gallery:** Visual-novel dialogue with speaker names, subtitles for all 21 WMV movies, artwork & sound/BGM gallery, and full battle results.
- **Customize, Records & Online:** Color Editor with real-time RGB color naming in the active language, all 183 visually verified Profile Icons, Profile Messages, Player & Character Records, Offline Rankings, Replays, and every Online screen (Online Menu, Create Room, Search/Custom Settings, Room List, Room Lobby, Matching, Match Request Challenger notifications, Leaderboards, and Online Results) with clean P1/P2 rollback-safe support.

### 2. Low-Latency Stereo Spatial Combat Audio (Zero Speech During Fights)
Screen-reader speech stays completely silent during live combat; tactical feedback is delivered through a custom stereo PCM synth (`winmm.dll`):
- **Automatic Player-Role Detection:**
  - **Single local player on P1 (Arcade/Story/Practice/Versus P1/Online Host):** Radar tracks P2 and projectiles pan relative to P1.
  - **Single local player on P2 (Versus P2 / Online Guest):** Radar automatically tracks P1 and projectiles invert relative to P2.
  - **2 local human players or Spectator / Replay:** Opponent radar tick turns OFF automatically and projectiles pan symmetrically around the midpoint between both fighters.
- **Opponent Radar Tick:** Stereo-panned pulse whose speed increases with proximity and whose pitch reflects posture (**crouching**, **standing**, or **airborne**). Press **`Shift+F5`** to cycle between 3 waveforms (*Bright*, *Crystal*, *Soft wood*).
- **Stage Walls (Corner Proximity):** Lush, living Gmaj9 harmonic pad that starts hard-panned on the approaching wall's ear, blossoms and glides smoothly inward toward center as you approach the corner, and finishes with a delicate harp shimmer upon corner contact; adjustable via `F2`–`F5`.
- **Projectiles (P1 & P2):** Continuous stereo-panned hum pitched higher for incoming threats.
- **Guard & Defense:** Subtle guard-stance on/off feedback when holding/releasing Back, crisp block impacts, and a distinct Guard Crush warning.
- **Hits:** Distinct audio signatures for ground hits, air hits, throws, stun, and counters.
- **HUD Gauges (P1 Left / P2 Right):** Cues at 50%, 25%, and critical health, Power stocks (rising 1–5 and descending glissando 4–0), and Hyper Drive (rising 50% / 100% and descending glissando 75% / 50% / 25% / 0%), queued sequentially per player with Power Gauge priority.

### 3. Built-in Audio Description (`Shift+F8` / `F6`)
- **38 Character Select portraits** spoken after a brief ~360 ms cursor pause.
- **23 Stage Select illustrations** spoken after a brief ~360 ms cursor pause.
- **21 Pre-rendered WMV videos:** Openings, Story Mode cutscenes, and all Arcade Endings, timed cleanly alongside subtitles with spoiler-free continuity.

### 4. Native 9-Language Localization
All UI text, command notation, RGB color names, 183 profile icons, and full Audio Description are embedded inside `dinput8.dll` for all **9 official KOF XIII Steam languages**, synced automatically to your in-game language:
- `ja` — Japanese (日本語)
- `en` — English
- `de` — German (Deutsch)
- `it` — Italian (Italiano)
- `es` — Spanish (Español)
- `fr` — French (Français)
- `zh_cn` — Simplified Chinese (简体中文)
- `zh_tw` — Traditional Chinese (繁體中文)
- `ko` — Korean (한국어)

---

## Installation

1. Download `KOF13_Accessibility_Mod_v1.2.0.zip` from the [GitHub Releases page](https://github.com/Cyrax2001/kof13-accessibility-mod/releases/latest).
2. Open your game's Steam installation folder:
   - **Steam Edition:** `C:\Program Files (x86)\Steam\steamapps\common\King of Fighters XIII` (next to `kofxiii.exe`)
   - **Global Match:** `C:\Program Files (x86)\Steam\steamapps\common\THE KING OF FIGHTERS XIII GLOBAL MATCH` (next to `game.exe`)
3. Extract all DLL files from the ZIP (**`dinput8.dll`**, **`Tolk.dll`**, **`nvdaControllerClient32.dll`**, **`SAAPI32.dll`**, and **`dolapi32.dll`**) into that folder.
   - Direct support for **NVDA, JAWS, System Access, Dolphin SuperNova, Window-Eyes, and ZoomText** (plus automatic **Windows SAPI5** fallback) is bundled and ready out of the box.
4. Launch KOF XIII normally. You will hear the startup confirmation banner and `kof13_a11y.ini` will be generated automatically.

### Uninstallation
Delete `dinput8.dll`, `Tolk.dll`, `nvdaControllerClient32.dll`, `SAAPI32.dll`, and `dolapi32.dll` (and optionally `kof13_a11y.ini` and `kof13_a11y.log`) from the game folder. No original game files are modified.

---

## In-Game Hotkeys

- **`F1`**: Speak quick hotkey help summary.
- **`F2`**: Cycle combat audio category (*Opponent radar*, *Health*, *Power gauge*, *Hyper Drive*, *Projectiles*, *Guard*, *Hits*, *Stage walls*).
- **`F3` / `F4`**: Decrease or increase the selected category volume by 10% (0% muted up to 200%).
- **`F5`**: Play a live audio preview of the selected combat audio category.
- **`Shift + F5`**: Cycle radar tick waveform (*Bright*, *Crystal*, *Soft wood*).
- **`F6`**: Read current context (full Command List page, Trial combo, active Mission, detailed Victory score, or repeat current Character / Stage name and Audio Description).
- **`Shift + F6`**: Toggle on-screen battle announcements (*Round*, *Stage*, *K.O.*, *Perfect*, *Victory/Defeat*, *Game Over*).
- **`F7`**: Toggle descriptive vs. numpad command notation (`quarter circle forward + Light Punch` vs. `2 3 6 + A`).
- **`F8`**: Toggle long menu descriptions on/off.
- **`Shift + F8`**: Toggle Audio Description on/off (Character Select, Stage Select, and WMV movies).
- **`F9`**: Toggle raw translation diagnostic mode.
- **`F11`**: Repeat last spoken message.
- **`F12`**: Mute or unmute mod speech.
- **`Ctrl + Shift + F12`**: Save diagnostic flight-recorder snapshot to `kof13_a11y.log`.

---

## Configuration (`kof13_a11y.ini`)

- `[General]`
  - `Enabled=1`: Enable (`1`) or disable (`0`) the mod.
  - `Language=auto`: `auto` follows the game's active language live, or lock to `ja`, `en`, `de`, `it`, `es`, `fr`, `zh_cn`, `zh_tw`, or `ko`.
  - `Backend=auto`: `auto`, `tolk`, `nvda`, `jaws`, or `sapi`.
  - `ReadDescriptions=1`, `BattleAnnouncements=1`, `NumpadNotation=0`, `EnableBraille=1`, `DebounceMs=80`.
- `[CombatAudio]`
  - `Enabled=1`, `P2RadarTick=1`, `HudBarCues=1`, `TickWave=0` (`0..2`).
  - `Volume`, `RadarVolume`, `HealthVolume`, `PowerVolume`, `DriveVolume`, `ProjectileVolume`, `BlockVolume`, `HitVolume`, `WallVolume` (`0..200`).
- `[AudioDescription]`
  - `Enabled=1`, `CharacterSelect=1`, `StageSelect=1`, `Movies=1`.
- `[Debug]`
  - `EnableLog=1`, `LogLevel=0` (`0` lightweight default, `1` standard for bug reports).
