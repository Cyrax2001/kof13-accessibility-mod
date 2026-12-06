# Changelog

All notable changes to **KOF XIII Accessibility Mod** are documented in this file.

## [1.1.0] - 2026-12-06

### Added
- **Descending gauge audio cues with subtle glissando:**
  - **Power Gauge:** Spending or losing stocks (`4 → 0`) now plays the same harp/bell timbre with a gentle downward glissando pitched to the remaining stock count (rising stocks keep their original clean ascending chords).
  - **Hyper Drive Gauge:** Spending or continuously draining Hyper Drive (Drive Cancel / Hyper Drive Mode) now plays subtle downward energy glissandos at **75%**, **50%**, **25%**, and **0% (empty)** so players can hear remaining bar in real time.
- **Per-player sequential gauge audio queue with Power Gauge priority:** P1 (left ear) and P2 (right ear) each queue overlapping HUD bar cues sequentially so cues never mash together, with **Power Gauge** prioritized ahead of Health and Hyper Drive whenever multiple gauges shift simultaneously.
- **Combo readout in Practice and Trial Mode (2+ hits, strict HUD fidelity):**
  - **Practice Mode:** When the Attack Data panel (*Display* / *Pantalla*: Left, Center, or Right) is enabled, announces total hits and total combo damage upon combo completion (e.g., *"10 hits, 423 damage"* across all 9 languages). When *Display* is set to *Off* (default), announces hit count only (e.g., *"10 hits"*), strictly matching the visible HUD.
  - **Trial Mode:** Announces hit count only (non-interrupting) matching the original game's visible HUD without exposing any non-visible damage numbers.
  - **Normal matches:** Remains silent during live combat.

### Fixed
- **Power Gauge MAX stock (`4 → 5`, `5 → 4`, and 3v3 lead/mid MAX) & Practice Menu gauge settings:** Fixed the missing 5th-stock fanfare, missing `5 → 4` descending glissando, and off-by-one Practice Menu `1..5` stock changes so all Power Gauge stock transitions match the exact in-game bar.
- **Practice Mode `INFINITE` Power Gauge audio glitch:** Eliminated spurious drop-and-refill gauge sounds when Infinite Power Gauge is active in Practice Mode.
- **Team Order Select real character names in Story Mode & all modes:** Order Select now always announces the exact character mapped to each button — including Story team select, fixed Story chapters, and rematches — and skips the 3-fighter prompt cleanly in 1v1 modes.
- **Offline Arcade / Survival / Time Attack Rankings:** Rankings now read reliably once loaded, announce the Top 3 immediately (full Top 10 via `F6`), and speak a localized *"No records yet."* message when a leaderboard is empty.
- **Tutorial command formatting & submenu audio:** Spoken Tutorial prompts now read Hyper Drive activation (`Hyper Drive (LK + HP)`) and command sequence arrows naturally across all 9 languages, and combat audio pauses cleanly while browsing the Tutorial submenu.
- **Story Mode defeat result screen & Practice Menu page flip:** Defeat result screens now announce the winner before the victory quote, and flipping pages in the Practice Menu reliably speaks the updated row labels.

## [1.0.0] - 2026-12-02

First public release of **KOF XIII Accessibility Mod** for *The King of Fighters XIII (Steam Edition)*.

### Included in this release
- **Complete screen-reader support:** Full keyboard navigation and clean spoken narration via NVDA, JAWS, Tolk, or Windows SAPI5 (with optional Braille output) across Title, Main Menu, Arcade, Versus, Story, Mission, Practice, Tutorial, Gallery, Customize, Color Editor (with real-time RGB color naming), 183 profile icons, Player/Character Records, Offline Rankings, Replays, Options, Button Config, and all Online menus.
- **Bundled 32-bit screen-reader DLLs:** Included `Tolk.dll` (zero-CRT-dependency x86 build), `nvdaControllerClient32.dll`, `SAAPI32.dll`, and `dolapi32.dll` directly in the release ZIP and `redist/x86/` for one-step extraction.
- **Full match setup & training tools:** All 38 characters, 23 verified stage names (including Random result announcement), natural-language Handicap options, Team Order, Command List in descriptive or numpad notation (`F7`), Trial combo steps, and live Mission prompts.
- **Low-latency stereo spatial combat audio:** Speech stays silent during live fights while a stereo synthesizer delivers opponent proximity/posture radar (3 selectable waveforms via `Shift+F5`), P1/P2 projectile panning, guard stance and Guard Crush cues, distinct hit signatures, and HUD gauge alerts, with automatic player-role detection (P1, P2, Local 2P, and Spectator/Replay) and per-category volume controls (`F2`–`F5`).
- **Built-in Audio Description (`Shift+F8` / `F6`):** Concise visual descriptions for all 38 character portraits, all 23 stages, and all 21 pre-rendered WMV movies synchronized with subtitles.
- **Native 9-language localization:** Embedded translations for Japanese, English, German, Italian, Spanish, French, Simplified Chinese, Traditional Chinese, and Korean, synchronized automatically with the active in-game language.
- **Zero-intrusion packaging:** Ships as a self-contained `dinput8.dll` with zero external runtime dependencies and 100% reversible uninstallation.
