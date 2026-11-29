# Right-click menu order Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** the right-click menu in the order the user approved on 2026-11-29, with Motion and Figure at the top level.

**Architecture:** only the `MenuLayout()` data in `code/vis_milk2/features/context_menu.cpp` changes. The Win32 builder (`context_menu_win32.cpp`) and the key labels (`PrimaryKeyLabel`) stay as they are.

**Tech Stack:** C++17, Win32, `mini_test.h`.

**Spec:** `docs/superpowers/specs/2026-11-29-context-menu-order-design.md`

## Global Constraints

- No command is added or removed, and no key changes.
- The tray menu (`TrayMenuLayout`) is unchanged.
- Docs are in English.

## Review Focus

- Every command is still in the menu exactly once. `TestMenu_EveryCommandExactlyOnce` already checks this.
- No submenu starts or ends with a separator. `TestMenu_NoEmptySubmenuNoEdgeSeparators` already checks this.
- The Figure style slots still hide past the content's style count. `TestMenu_StyleSlotsHidden` must find Figure at the top level.

---

### Task 1: the new layout and its tests

**Files:**
- Modify: `code/vis_milk2/features/context_menu.cpp` (`MenuLayout`)
- Modify: `code/vis_milk2/plugin.rc` (`IDS_MENU_VIEW_NOW_PLAYING`: "Show now playing")
- Test: `code/tests/test_context_menu.cpp`

- [ ] **Step 1: Write the failing tests.**
  - Rename `TestMenu_MotionSubmenuInView` to `TestMenu_MotionSubmenuTopLevel`, and `TestMenu_FigureSubmenuInView` to `TestMenu_FigureSubmenuTopLevel`.
  - Both look the submenu up in `MenuLayout()` itself.
  - New `TestMenu_TopLevelOrder`: the kinds and ids are, in order:
    1. Item PresetNext, Item PresetPrev, Item PresetRandom;
    2. a separator;
    3. submenus PRESET, VIEW, MOTION, FIGURE, EFFECTS, SPRITES, MESSAGES, HELP;
    4. a separator;
    5. Item AppQuit.
  - New `TestMenu_PresetAndViewOrder`. Preset is:
    - PresetLoadMenu, PlaylistScreen;
    - a separator, then PresetLockToggle, PresetOrderToggle;
    - a separator, then PresetSave, PresetDelete;
    - a separator, then PresetEditMenu, PresetRateUp, PresetRateDown, ShaderLockCycle.
  - View is:
    - ViewFullscreen, ViewAlwaysOnTop, ViewDesktopMode, ViewStretch;
    - a separator, then ViewPresetInfo, ViewSongTitle, ViewNowPlaying, ViewFps, ViewRating, ViewShaderHelp;
    - a separator, then FpsLimitCycle, AutoChangeCycle.
  - `TestMenu_StyleSlotsHidden` finds Figure at the top level, if it searched inside View.
- [ ] **Step 2: Check that they fail.** Build `unit_tests.vcxproj` (Release, Win32) and run `MINI_TEST_FILTER=TestMenu_ build\tests\Release\unit_tests.exe`. The new and renamed tests are expected to FAIL.
- [ ] **Step 3: Implement.** Reorder `MenuLayout()` to match the tests, and drop the `&` in `IDS_MENU_VIEW_NOW_PLAYING`.
- [ ] **Step 4: Check that they pass.** Run the same command again. Expected: `0 failed`.
- [ ] **Step 5: Commit.** Message: `feat(menu): Motion and Figure at the top level; Preset and View in everyday-first order`.

### Task 2: docs, full run, build

**Files:** `CHANGES.md`, `code/resources/Milkdrop2/docs/user-guide.html`, `docs/dance/architecture.md`, `docs/dance/content-authoring.md`, `docs/PROJECT_STATUS.md`, and the user-facing strings and comments in `code/` that say "View > Figure" or "View → Motion".

- [ ] **Step 1: Update the wording.**
  - Replace "View → Figure", "View > Figure" and "View, Figure" with "Figure", and the same for Motion.
  - Add a short CHANGES entry for the new order.
  - Close the PROJECT_STATUS line about the panel choice: the right-click menu was chosen and reordered.
  - Dated specs and plans under `docs/superpowers/` keep their old wording.
- [ ] **Step 2: Run everything.** `build.ps1` (MilkDrop) and the full `unit_tests.exe`. Expected: the build succeeds and `0 failed`.
- [ ] **Step 3: Commit.** Message: `docs: the menu's new order`.
- [ ] **Step 4: The user's check.** In `MilkDrop3-menu\build\Release\MilkDrop3.exe`, open the right-click menu. The order matches the spec, and the keys show on the right.
