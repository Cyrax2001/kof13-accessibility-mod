# Contributing to KOF XIII Accessibility Mod

Contributions of all kinds are welcome — bug reports from blind and low-vision players, translation improvements across any of the 9 supported languages, documentation edits, and C++ code improvements.

---

## Reporting Bugs

1. Check existing issues first to see if the problem has already been reported.
2. If you encounter an unannounced menu, garbled text, wrong audio cue, or crash:
   - Press **`Ctrl + Shift + F12`** right after the issue happens to save a flight-recorder snapshot into `kof13_a11y.log` (in your KOF XIII game folder).
   - For deeper diagnostics, set `LogLevel=1` under `[Debug]` in `kof13_a11y.ini`, reproduce the issue once, and reset `LogLevel=0` afterward.
3. Open an issue using the **Bug Report** template and attach the relevant section of `kof13_a11y.log` (the log does not contain Steam credentials or personal files, though you are welcome to review it before attaching).

---

## Improving Translations

All 9 official KOF XIII languages live in [`src/locales/`](src/locales/):

| File | Language |
| :--- | :--- |
| `src/locales/loc_ja.cpp` | Japanese (日本語) |
| `src/locales/loc_en.cpp` | English |
| `src/locales/loc_de.cpp` | German (Deutsch) |
| `src/locales/loc_it.cpp` | Italian (Italiano) |
| `src/locales/loc_es.cpp` | Spanish (Español) *(canonical reference)* |
| `src/locales/loc_fr.cpp` | French (Français) |
| `src/locales/loc_zh_cn.cpp` | Simplified Chinese (简体中文) |
| `src/locales/loc_zh_tw.cpp` | Traditional Chinese (繁體中文) |
| `src/locales/loc_ko.cpp` | Korean (한국어) |

### Translation Guidelines
1. **Save files as UTF-8 (no BOM).**
2. **Preserve `printf` placeholders exactly** (count, type, and order — e.g., `%s`, `%d`, `%u`, `%.1f`, `%%`). Never reorder `%s` and `%d` placeholders unless the caller explicitly uses positional arguments (none currently do).
3. **Keep spoken strings concise and natural** for screen readers — avoid decorative ASCII art or excessive punctuation.
4. **Keep fighting-game terminology idiomatic** to each language's KOF community (e.g., Hyper Drive, Guard Crush, EX moves, light/heavy punch & kick).
5. **Run the validator before opening a PR:**
   ```powershell
   .\scripts\validate_locales.ps1
   ```
   All 9 packs must report **PASS** with 0 errors.

---

## Code Contributions

### Local Setup & Verification
1. Read [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md) for an overview of the hook architecture, combat audio synth, and minimal CRT constraints.
2. Keep `dinput8.dll` **dependency-free**: avoid introducing external MSVC runtime dependencies (`vcruntime*.dll`, `msvcp*.dll`) or non-standard third-party DLLs.
3. Keep all hooks **ASLR-safe** (always offset from `GetModuleHandleA(NULL)` and validate prologue signatures before patching).
4. Keep combat audio rendering (`src/audio_synth.cpp`) **lock-free and allocation-free** on the audio callback thread.
5. Before submitting a PR, verify:
   ```powershell
   .\scripts\validate_locales.ps1
   .\build.ps1
   ```
   Both must succeed with **0 warnings and 0 errors**.

### Pull Request Checklist
- [ ] `.\scripts\validate_locales.ps1` passes for all 9 locales.
- [ ] `.\build.ps1` builds cleanly with 0 warnings / 0 errors.
- [ ] No personal paths, logs (`*.log`), local configs (`*.ini`), or compiled binaries (`*.dll`, `*.zip`) are staged in the commit.
- [ ] `CHANGELOG.md` updated if the change is user-facing.
