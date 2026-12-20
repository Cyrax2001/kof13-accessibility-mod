# Changelog

All notable changes to **KOF XIII Accessibility Mod** are documented in this file.

## [1.2.0] - 2026-12-20

### Added
- **Universal Dual-Edition support (*KOF XIII Steam Edition* + *KOF XIII Global Match*):**
  - The same single `dinput8.dll` now automatically detects at runtime whether it is running inside **The King of Fighters XIII (Steam Edition, `kofxiii.exe`)** or **THE KING OF FIGHTERS XIII GLOBAL MATCH (`game.exe`, 2025)**.
  - Full support across both editions for all menus, Global Match layouts (4K `3840 x 2160` display options, *Input Delay Frame/Type*, updated Sound Options), combat audio, Audio Description, and rollback netcode deduplication.
- **Continuous stage-wall proximity audio cue with dynamic inward panning (Category #8 — *Stage walls*):**
  - Approaching either corner of the arena fades in a lush, living Gmaj9 harmonic pad that begins hard-panned on the approaching wall's ear and smoothly glides inward toward center as you get closer, finishing with a delicate crystal harp shimmer upon corner contact so left vs. right remains unmistakable.
  - Adjustable independently via `F2`–`F5` (`WallVolume` in `kof13_a11y.ini`) with a left-and-right inward stereo preview.
- **Complete on-screen battle banner announcements + `Shift+F6` toggle (`BattleAnnouncements=1`):**
  - Reliably announces round starts (*Round 1–4*, *Final Round*, *Extra Round*), *Stage* banners, *K.O.*, *Double K.O.*, *Time Up*, *Perfect*, *You Win*, *You Lose*, *1P/2P Win*, *Draw Game*, *Complete!*, *Game Over*, Time Attack total clear time, *New Record!* notifications (Time Attack & Survival), and all Target Action / Mission clear events.
  - Toggleable at any time with **`Shift+F6`** (saved to `kof13_a11y.ini`).
- ***Here Comes a New Challenger* announcements (Arcade & Online):**
  - Announces challenger intrusions across Arcade (including the challenger's name when loaded, such as Billy, Saiki, or Dark Ash) and Online Match Request notifications across all 9 languages.
- **Main Menu unlock reward narration:**
  - Announces unlocked Gallery artwork, music, icons, and mode rewards cleanly (*"Reward unlocked! ... OK"*, repeatable with `F6`) and automatically re-announces the focused Main Menu item after closing the popup.
- **Practice & Trial Cancel callouts:** Announces *Drive Cancel*, *Hyper Drive Cancel*, *Super Cancel*, and *MAX Cancel* during Practice Mode and Trials (stays silent during real matches).
- **Expanded 9-language localization (983 strings per language / 8,847 total):** Added localized strings for all new v1.2.0 features with 100% `printf` format-specifier parity verified across all 9 languages.

### Fixed
- **Global Match Online match detection & P1/P2 local side tracking:** Fixed online match detection and local side tracking so Global Match online fights reliably enable opponent radar, stage walls, and directional projectiles for the player's true side (`P1` or `P2`).
- **Online Character Select, Order Select, Results & Rollback polish:**
  - Ignored remote opponent cursor/roulette/color spam and repeated network sync echoes in Online Character Select, suppressed stray cursor announcements during Color Select, and deduplicated rollback repeat triggers.
  - Fixed Team Order Select so P2 Online Guests hear their own 3 fighters and own `1st`/`2nd Member` picks instead of P1's team.
  - Fixed Online Battle Results timing and local rank/level reporting, plus Global Match Online lobby, settings, and ranking screens.
  - Deduplicated rollback projectile re-evaluations (preserving pulse timing) and prevented remote opponent inputs from triggering local guard-stance audio cues online.
- **Global Match WMV cutscene subtitles:** Restored reliable subtitle narration alongside Audio Description for all 21 pre-rendered WMV movies in Global Match.
- **Trial Mode stale-combo readout:** Fixed Trials 2–10 reading the previous trial's combo steps before the new trial finishes loading.
- **Eliminated stray radar ticks & combat audio across all pauses, dialogs, and overlays:** Combat audio now pauses cleanly during Practice Menu's `Backspace` (*Hide Menu*) preview (now announces *"Menu hidden. Press Backspace to return."*), Tutorial dialogs, Trial Select menu, in-pause Button Config, and confirmation popups.
- **Faster live in-battle mission announcements:** Removed the redundant *"Objective:"* / *"Mission:"* prefix before live in-battle mission tasks so players hear the required action immediately.
- **`Game Over`, Survival results, Gallery voice character order & Exit Game silence:** Fixed *Game Over* announcements, fixed Survival result score and *New Record!* reporting, fixed the Gallery Sound Player character voice order (including locked characters and *Dark Ash*), and suppressed stray Main Menu speech when confirming Exit Game.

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
