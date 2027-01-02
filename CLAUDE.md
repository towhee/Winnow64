# Winnow Project Rules
- Tech Stack: C++20, Qt 6, OpenCV 4.x
- **Framework:** Qt 6 (using signal-slot mechanisms)
- **Libraries:** OpenCV 4.x, ExifTool (via CLI)
- **Style:** PascalCase for methods. Use block comments `/* ... */` for multi-line comments, not stacked `//` lines (single-line comments may use `//`).
- **Spelling:** US English: "color", never "colour", in UI text, help docs, comments,
  identifiers and notes. A persisted key (settings, sidecar, preset) that ever needs a
  spelling change gets a migration, not a silent rename.
- **Build System:** CMake (CMakeLists.txt + CMakePresets.json; migrated from QMake — winnow64.pro is legacy)
- **Core Goal:** Fast image browsing and high-performance focus stacking.
- **Cross-platform:** All changes must work effectively on macOS, Windows and Linux,
  unless the change is inherently platform-specific. When a feature needs
  platform-native code (e.g. file dialogs, mail, shell integration), provide working
  implementations for all three, guarded by `Q_OS_MAC`/`Q_OS_WIN`/`Q_OS_LINUX`. Never
  leave Linux to fall through a Mac/Windows `#if`/`#elif` pair with no branch (a
  missing `return` crashed startup). Include paths must match the file's real case
  (Linux is case-sensitive). Linux builds and tests on the Ubuntu VM — see
  "Platforms" in `notes/Documentation.md`.
- **UI design:** every UI change follows "UI Design Guidelines" (2.18) in
  `notes/Documentation.md`: aesthetics, discoverability, prepare the next action, status.
  Starting a tool opens its panel ready to use, with its button pressed in. Go through the
  checklist (2.18.5) before calling UI work done, and report any item not met.
- **Any delay is announced:** wherever the user could wait in Winnow (model load,
  inference, file read, develop, query, scan), they must see what is happening. Anything
  that might reach ~1 s gets a named popup or progress (`G::popup->showPopupNow`, reset
  LAST on every exit); shorter waits get at least a busy cursor. A failure or a "found
  nothing" result is told to the user (popup, or an inline reason in the panel), never
  only written to the issue log. It is unacceptable for the user not to know what is
  happening.
- **UI never crowded:** give every dialog, column, field and combo room for its whole
  content, and match Winnow's existing dialogs and panels (HdrMergeDlg, Develop
  sections, PanelEditor). Combos fit their longest item, edits fill their column, form
  rows have spacing, and dialogs open at a size where nothing wraps or truncates. When in
  doubt, make it bigger. The user has asked for this repeatedly.
- Context: Running on Macbook Pro 24 GB.
- **Tests:** Qt Test + CTest under `tests/`. Build then
  `ctest --test-dir build/<preset> --output-on-failure`. See `tests/README.md`.
- **Develop settings:** adding or changing an adjustment (Exposure, Grain, ...) touches
  ~12 files across the pipeline, sidecar, panel, presets and docs — follow "Adding or
  Changing a Develop Adjustment (Checklist)" in `notes/Documentation.md`. Preset and
  sidecar keys are a published format: add freely; renaming, rescaling or retuning one
  needs a migration step in Develop/developschema.h (see "Develop Settings Versions
  (Schema Drift)").
