# Right-click menu: a clearer order

**Date:** 2026-11-29. **Branch:** `suri/menu-order`. **Size:** a small change.

## Intent

The user asked for a review of the right-click menu: is it complete, does it hold anything unnecessary, and is its order logical. The review found:
- The menu is complete. Every command with a key is in it, except Ctrl+5 and Ctrl+6, which the Figure submenu covers.
- Nothing needs to be removed.
- The order is the problem:
  - **View is overloaded.** It holds the window items, the on-screen info and the performance items. It also holds Motion and Figure, two large features.
  - **Preset mixes everyday and rare items.** Browse and Playlist sit next to Rate, Shader lock and Delete.
  - "Show &now playing" is the only label with a mnemonic.

The keys are already shown: `ItemText` adds `PrimaryKeyLabel` after a tab.

The user approved the new order on 2026-11-29.

## Goals

- **Top level:**
  - Next, Previous and Random;
  - then the submenus Preset, View, **Motion**, **Figure**, Effects, Sprites, Messages and Help;
  - then Exit.
- **Preset**, in four groups:
  1. Browse presets, Playlist;
  2. Lock, Sequential order;
  3. Save as, Delete;
  4. Edit, Rate up, Rate down, Cycle shader lock.
- **View**, in three groups:
  1. Full screen, Always on top, Run as desktop background, Stretch across monitors;
  2. Show preset name, Show song title, Show now playing, Show FPS, Show rating, Shader help;
  3. Max FPS, Auto-change.
- **"Show now playing":** the mnemonic is removed.
- **Docs and tests:** "View → Figure" and "View → Motion" become "Figure" and "Motion" in the docs. The menu tests are updated to the new layout.

## Non-goals

- No command is added or removed.
- No key changes.
- The tray menu is not changed.
- Motion, Figure, Effects, Sprites, Messages and Help keep their inner order.

## Approaches

- **Key labels:**
  - Option 1: write each key into its label text by hand.
  - Option 2: generate the label from the key table.
  - Option 2 was recommended, and it turned out to exist already (`PrimaryKeyLabel`), so nothing is built for it.
- **The order:** there is one sensible way, which is to change the `MenuLayout()` data. The Win32 builder and the tests read that data.

## Left to the builder

- **The docs to update:**
  - the user guide;
  - `CHANGES.md`;
  - `docs/dance/*`;
  - the help text;
  - `docs/PROJECT_STATUS.md`.
- **Dated docs:** the specs and plans keep their old wording, because they record history.
