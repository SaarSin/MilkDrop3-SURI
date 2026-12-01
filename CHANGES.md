# MilkDrop 3.0.S (SURI build): changes from upstream

**Upstream:** https://github.com/milkdrop2077/MilkDrop3, commit `6b39088f789441e18cc1665519ee7ffe439cece5` (the `main` branch as downloaded on 2026-09-27; the upstream `code/` folder was last changed on 2023-04-17). Upstream calls its version **3.0.A**. This build is **3.0.S**.

Everything below was added or changed on top of that commit. How each part was planned and built is in the work plans under [docs/superpowers/](docs/superpowers/) (see [Work plans](#work-plans)). The current state of the project, with build instructions and findings, is in [docs/PROJECT_STATUS.md](docs/PROJECT_STATUS.md).

---

## Build and project

- **Visual Studio 2022** (toolset v143, Windows 10/11 SDK). The upstream project files for older Visual Studio versions (`plugin.dsp`, `plugin.vcproj`) were removed.
- **D3DX9 from NuGet** (`Microsoft.DXSDK.D3DX`), downloaded automatically into `third_party\d3dx`. The 2010 DirectX SDK is no longer needed.
- **`build.ps1`**: builds from the command line without opening Visual Studio.
  - `-Run` builds and runs.
  - `-Test` builds and runs the unit tests.
  - `-Clean` does a full rebuild.
  - `-Config Debug` builds the Debug configuration.
  - `-Package` creates a zip.
  - `-PresetSet Curated` limits the zip to the curated presets.
- **Output layout:** `build\<Config>\MilkDrop3.exe`, the D3DX DLLs next to it, and the program's files in `plugins\Milkdrop2\` (`data`, `docs`, `presets`, `textures`). A post-build step copies them.
- **Unit tests:** a new console project, `code/tests/unit_tests.vcxproj`, with a small test framework (`mini_test.h`). The pure logic of every new feature (no D3D and no window) is tested there.
- **Win32 (x86) only.** ns-eel2 compiles preset code with MSVC inline asm, which x64 does not support. A 32-bit exe runs normally on 64-bit Windows.
- **Packaging** (`-Package`): the zip is built from the source files in a staging folder (`dist\stage\`), never from the build folder. The user's ini, the log and dragged-in presets never end up in the package.
  - `dist\MilkDrop3-SURI-<version>-win32.zip` has all the presets.
  - `-curated.zip` has the 500 presets in `content/curated.txt`. Regenerate that list with `tools/make-curated.ps1`.
- `tools/test-tools.ps1` contains self-tests for the packaging and the curated list generator.

## Fixes

- **Flow dance faces you (2026-11-29):** in flow mode the figure kept returning to about 20 degrees toward its own right, at every change of move and sometimes while dancing. The pull back toward the camera aimed at the shipped model's turned rest stance instead of the camera, and it lagged behind the dancers' slow turn in the recordings. It now aims at the camera and allows for each recording's turn: averaged over two minutes, every style faces the camera within 4 degrees.
- **Digits after K (2026-11-28):** after K, the digit keys kept launching sprites until a restart. Now only the two digits typed after K (or Shift+K) go to sprites. Two digits on their own show a custom message again.
- **Ctrl+Y** (stop the message) compared the key with an array that was never filled, so it did nothing. It works now, and the array is removed.
- **Tray icon:** the small tray icon is released when MilkDrop exits.
- **A hidden window stops drawing:** while a restarted MilkDrop waits hidden to go back to the desktop background, it waits for messages instead of drawing at full speed.
- **Build error C2169:** VS2022 reserves the name `__floor`. It was renamed in `nseel-compiler.c`.
- **Audio capture on multichannel devices:** a 7.1 headset (8 channels, float, 48kHz) made `IAudioClient::Initialize` fail with `AUDCLNT_E_UNSUPPORTED_FORMAT`, and the program exited silently with code -520. Capture now logs the mix format. If the device rejects it, capture retries as stereo float with `AUTOCONVERTPCM`.
- **A log file:** `LOG`/`ERR` output is also written to `MilkDrop3.log` next to the exe. Before, it went only to `OutputDebugString`.
- **A clear error message** (MessageBox) when audio capture fails, instead of a silent exit with a negative code. The visualization keeps running without audio.
- **Hang on exit:** closing the window while the preset scan was running hung the process.
- **No crash** when a random custom message is requested but none are defined.
- **Sprites in non-4:3 windows** were stretched. This MilkDrop 2 bug is fixed.
- **"Preset not found" on every Space:** after one preset failed to load (for example from the list of another folder), the preset history kept an empty place, and every later Space tried to load it and failed until restart. This MilkDrop 2 bug is fixed: a failed load gives the place back, and the history never steps onto an empty place.
- **The preset list showed another folder's presets:** pressing L while the preset scan was still running at start-up started a second scan thread, and a later folder change (for example `[ .. ]`) no longer stopped the first one. The list then showed the new folder's name but the old folder's presets, and Enter gave "preset not found". This MilkDrop 2 bug is fixed: no second scan is started. L, P or deleting the current preset during the scan shows "scanning presets..." and opens the list (or screen) by itself when the scan ends, so the window never freezes.

## Removed

- **Files:**
  - The screenshots and `README.md`.
  - The Linux launcher (`linux/`).
  - The non-Windows ns-eel2 asm sources (`asm-nseel-ppc-gcc.c`, `asm-nseel-x86-gcc.c`, `asm-nseel-x64-macho.o`).
  - The prebuilt executables in `code/vis_milk2/Debug/`.
  - `manifest.xml`, `plugin_icon2.ico`, `text1.bin` and `plugin.vcxproj.user`.
  - The old help pages (`milkdrop.html`, `milkdrop_preset_authoring.html` and their images). New guides replace them; see below.
  - The two license files. They were combined into one root `LICENSE.txt`.
- **Code:**
  - The Wasabi/Winamp language layer (`wasabi.cpp/.h`). One helper, `LoadResString` (`resstrings.*`), replaces it.
  - Winamp's playlist and player-control commands.
  - Leftovers of the musikcube plugin.
  - Winamp's old Desktop mode (`vms_desktop`) and its settings.
  - In the audio code: WAV writing, the int16 mode and command-line parsing. `CPrefs` opens only the default device.
  - 13 unused functions in `utility.cpp`.
  - 202 unused strings and 77 unused IDs in `plugin.rc`/`resource.h`.
  - History comments, old TODO lists and an `#if 0` block.

## New features

### Stable audio
- Capture recovers when the audio device is unplugged or the Windows default device changes. It restarts within a few seconds (up to 5 attempts, 500ms apart), and every decision is logged.
- **Code:** `code/audio/device-watch.*`.

### One command table and a right-click menu
- **Command table:** all the preset and View keys go through one table: h, Backspace, Space, `` ` ``, r, l, s, m, +, -, d, t, F1–F7, F9, Alt+Enter and Alt+F4. The keyboard, the menu and the tray icon call the same commands. Stretch across monitors is only in the right-click View menu: its old key, Alt+Shift, is also the Windows keyboard-language switch.
- **Right-click menu:** right-click, Shift+F10 or the Apps key opens a Win32 menu built from that table, with check marks and greyed-out items.
- **Menu behavior:** in fullscreen the cursor is shown while the menu is open, and rendering continues while the menu is open. Help opens the guides from `docs\`.
- **Menu order (2026-11-29):**
  - The top level has Next, Previous and Random, then Preset, View, Motion, Figure, Effects, Sprites, Messages and Help, then Exit. Motion and Figure used to be inside View.
  - Each submenu starts with the everyday items: Preset with Browse and Playlist, View with the window items and then what is shown on screen.
  - Each item shows its key on the right.
- **Buy me a coffee (2026-12-01):** Help ends with About and **Buy me a coffee**, which opens https://buymeacoffee.com/saarsin in the browser (`kSupportUrl`; in fullscreen MilkDrop leaves fullscreen first). The README and the user guide say that the official download is only on github.com/SaarSin/MilkDrop3-SURI.
- **Code:** `features/commands.*`, `features/context_menu*`.

### Real-time effects
- **The effects:** 11 effects that can be combined.
  - Geometry: Mirror X, Mirror Y, Kaleido, Ripple, Zoom-in, Swap axes and Tunnel.
  - Color: Invert, Mono, Posterize and Hue spin.
  - Brightness and Contrast controls.
- **How they work:** effects are injected into the comp shader as blocks marked `// SURI-FX`. They stay on when the preset changes, and are stripped before a preset is saved, so saved files are clean.
- **Code:** `features/shader_fx.*`.

### Friendlier on-screen screens
- **Cards:** the on-screen text uses a card design: an info card, toast messages, paged F1 help with 5 topics, and the M and L screens.
- **Fonts:** font sizes scale with DPI, and the code editor uses a monospace font.
- **Help:** the help lists every key that works.
- **Code:** `features/ui_scale.*`, `features/help_text.*`.

### Desktop mode (animated wallpaper)
- **Entering:** from the View menu, or with Ctrl+Alt+Shift+D. MilkDrop renders behind the desktop icons, across the virtual screen.
- **Tray icon:** while the mode is on, a tray icon appears. Right-click it for a short menu, or double-click it to return to a normal window.
- **Explorer restart:** if Explorer restarts, MilkDrop relaunches itself with `/desktop-resume` and returns to the wallpaper with the same preset.
- **Leaving:** the user's wallpaper is untouched (no `SPI_SETDESKWALLPAPER`).
- **Single instance:** a second launch brings the running instance to the front and exits.
- **ini setting:** `DesktopModeOnStart`.
- **Code:** `features/desktop_mode*`.

### Song info (Now Playing)
- **How it works:** the title and artist of the song playing are read from the Windows media controls (C++/WinRT, `GlobalSystemMediaTransportControlsSessionManager`) and shown when the song changes. The T key shows them again.
- **Display:** the title stays for 7 seconds and then fades out over 3 seconds. A long title shrinks before it is cut.
- **ini settings:** `bNowPlaying`, `fSongTitleAnimDuration`, `fSongTitleHold` and `fSongTitleFade`.
- **Code:** `features/now_playing*`, `features/title_anim.*`.

### Sprites and messages
- **Loading:** PNG, GIF (first frame) and JPG sprites load from the menu with transparency.
- **Moving and resizing:** drag a sprite with the left mouse button, and resize it with the wheel.
- **Blend modes:** 6 modes. The new mode 5 uses the image's own alpha.
- **Menus:** Sprites and Messages menus. `milk2_msg.ini` is in UTF-16.
- **Saving:** sprites are saved inside the `.milk` (`suri_sprite*` keys) and restored when the preset loads.
- **Code:** `features/sprite_*`, `features/messages.*`, `features/image_load_win32.*`.

### Drag & drop and Playlist
- **Dragging:** drag a folder or `.milk` files onto the window.
  - Presets that already exist play immediately.
  - New presets are first shown in a confirmation card, then copied without overwriting anything. Their textures are copied only when needed.
- **Playlist screen** (P key):
  - Two lists, Not playing and Playing.
  - Multi-select and type-to-search.
  - `.m3u` save and load in `playlists\`.
- **Code:** `features/drop_import.*`, `features/playlist*`.

### Search in the preset list
- **Typing** in the preset list (L) shows only the presets and folders whose name contains the text, ignoring case. `*` stands for any run of characters and `?` for one, so `geiss*dust` finds "Geiss - Cosmic Dust". `[ .. ]` always stays, so the folder can still be left.
- **Keys:** Backspace erases a letter, Esc clears the search (a second Esc closes the list), and Ctrl+V or Shift+Insert puts the first line of the clipboard into the search (a `.milk` extension is dropped). The arrows, Home / End and PgUp / PgDn move through the shown entries only.
- **Header:** shows the search and the number of presets found, or "nothing matches". Every visit and every folder change starts with the full list.
- **Highlight:** while searching it never rests on `[ .. ]` (which always shows): it moves to the first matching preset, or to the first matching folder when only folders match, so Enter does not leave the folder by mistake.
- Replaces the old jump to the first preset that starts with a letter.
- **Code:** `features/preset_filter.*`.

### Calm motion (phase 14)
Three settings that tame presets which move too fast or flicker. They belong to the preset on screen, like its rating.
- **Speed** (10%-150%, step 5%): Ctrl+Shift+ + / - (also the numpad keys). Presets see a clock that runs at Speed times real time, each step's motion is scaled, and the waveform and spectrum change more slowly. Changing it never makes a preset jump.
- **Sensitivity** (0%-200%, step 10%): Ctrl+ + / - (also the numpad keys). Reshapes the audio values the preset reads; below 100% the drawn waveform and spectrum are smaller too. Hard-cut detection keeps the real audio. It is always shown in the info card (F5), for example `60 fps  Sensitivity 100%`.
- **Anti-flicker** (Off / Soft / Strong): right-click, Motion. Audio rises quickly and falls slowly, colours and single shapes may change only so much per second, and each new image is blended with the previous one.
- **Ctrl+0** sets the current preset back to the defaults (Speed 100%, Sensitivity 100%, Anti-flicker Off). Plain `+` / `-` still rate the preset. The keys need a preset file and do nothing while a text prompt, the preset list (L), the edit menu (M) or a K / Y number prompt is open (Esc cancels a K / Y prompt).
- **Strong** keeps 65% of the previous image per step (Soft 50%); 80% smeared the picture.
- **Step cap:** a preset runs at most 60 steps per second, so a 144 Hz display does not speed presets up. A slower display runs one step per frame. Between steps the last image is shown again (hold frames), and presets see the step rate, `fps` = min(display rate, 60).
- **Per preset:** when MilkDrop blends to the next preset, speed and sensitivity slide from the old values to the new ones.
- **Preset file:** the values are written at once into `[preset00]`, next to `fRating`, only when they are not the default (a default value deletes its key, so an untuned file is unchanged): `fCalmSpeed`, `fCalmSensitivity` and `nCalmAntiFlicker`. The file that changes is the copy in the program folder (`build\Release\plugins\Milkdrop2\presets`, not in git); `content/presets` is never touched. `.\build.ps1 -Clean`, deleting `build\Release` or a fresh `-Package` start without the values; a rebuild without `-Clean` keeps them.
- **Limits:**
  - Presets that count with `frame` or their own `q` variables are not slowed beyond the 60-step cap.
  - Strong persistence makes strobing presets greyer.
  - A very low Speed makes waveform-driven presets darker.
  - Custom waves that build their path point by point from their own variables (for example the fiShbRaiN witchcraft presets) are not slowed by Speed or Sensitivity.
  - Shapes drawn as many instances (`instances > 1`) are not limited by Anti-flicker (persistence still applies).
- **Code:** `features/calm.*`.

### Calm meter (phase 15)
A meter that measures the image and suggests Speed, Sensitivity and Anti-flicker for the current preset. It only suggests: **it never changes anything by itself**. There is no timer and no action on preset load; it measures only while it is on.
- **Ctrl+9** turns the meter on or off. It adds two lines to the corner card, for example `flash 2.1/s  motion 55%/s` and below it `-> Speed 70% · Sensitivity 100% · Anti-flicker: Soft`. Flashes per second come from the image on screen, motion is in % of screen width per second from the warp mesh, and the arrow shows the suggested values.
- **Ctrl+7** applies the shown suggestion to the current preset and saves it into the preset file like any calm change. Also in right-click, Motion: Calm meter, Apply suggestion. Both keys need a preset file and do nothing while a text prompt, the preset list or a K / Y prompt is open.
- **Suggestion rules:**
  - Flashes of 3 per second or more suggest Strong anti-flicker; 1.5 per second or more suggest at least Soft.
  - Motion above 40 % per second lowers Speed in proportion (for example 80 %/s halves it).
  - When the motion follows the bass, Sensitivity is trimmed too, but never below 50%, and not at all once it is at 50% or lower: Speed alone already brings the motion to the target, and the meter cannot tell whether a lower Sensitivity helped.
  - A suggestion never raises a value and never weakens Anti-flicker.
- **Limits:**
  - `meter not available` is shown when the GPU read-back of the image cannot be created.
  - The 40 %/s target was checked on Soup (217 %/s at 100% suggests Speed 20%; at 15% the motion is 21 %/s). Presets that swirl the whole image all the time can read high (300 %/s and more) even when they look smooth.
- **Code:** `features/calm.*` (flicker meter, mesh motion, suggestion).

### Dancing figure (phase 17)
A 3D skeleton figure that dances to the music, drawn on top of the picture. It is **off by default** and costs nothing while it is off: nothing is loaded until you turn it on.
- **What it does:** it follows the beat of the music and picks a dance from its library: 7 styles (House, Deep House, Hip-Hop, Chillout, Trance, AIST Pop and AIST House), each with several dances. The tempo is found from the audio. Silence, the first seconds of a song (warm-up) and loud peaks have their own moves. When the dance changes, the old and new moves blend smoothly. The figure is neon-coloured from the preset's wave colour.
- **Recorded dances:** besides the hand-made moves, the library has real dances recorded with motion capture:
  - six recordings from Rokoko's free dance packs, each a whole looping dance, in the House, Deep House, Hip-Hop and Chillout styles. Their single steps are in the menu only; the automatic choice plays whole dances;
  - two styles from the AIST++ dance data, **AIST Pop** (80-100 BPM, and in half time on 160-200) and **AIST House** (125-140 BPM, in half time: each move over two beats, because the recorded dancer moves about twice as fast as the other dances), three dances each.
- **The style follows the found beat:** a style picked at the start of a song, before the beat is found (while the tempo is still a guess), is picked again as soon as the beat is found, also when a Peak comes in between. Before, a style for 80-100 could keep dancing on 135 BPM music, 1.5 times too fast.
  - Recorded dances move at the dancer's own speed and may travel on the floor.
- **Facing:** the figure faces the camera. There is no automatic sway or slow turn any more; the body turns only when the dance turns it, including full spins. The rest pose of the shipped model stands turned about 12 degrees; the whole figure is turned once at the output so its chest faces the camera, and every dance keeps its own footwork.
- **Peak only on a real drop:** the Peak moves (arms up) come only when the music returns after a real breakdown or a short silence, also after a build-up. Before, rhythmic music (hip-hop) set them off every few seconds.
- **Feet stay on the floor in the knee bounce:** the knee bounce (and the Hip-Hop bounce) bends 10% less and drops the hips to match, so at the bottom of the bounce neither foot lifts or sinks more than 1% of the figure's height. With the lighter smoothing used since the recorded dances, the left foot rose 1.4%.
- **A lost beat keeps the dance going:** when the beat is lost for a while, the figure keeps dancing its style on its own clock instead of switching to a separate sway. A tempo that matches the remembered one, or a musical ratio of it (half, double, 2/3, 3/4 and so on), counts as the same beat.
- **Keys:**
  - **Ctrl+Shift+5** turns the figure on or off (saved in `milk2.ini` as `bFigure`).
  - **Ctrl+5** sets it for the current preset: follow the global setting, on, or off. The choice is saved in the preset file (`nFigure`).
  - **Ctrl+6** locks the dance style: Auto, then each style in turn. The lock is kept only until you quit.
  - The keys do nothing while a text prompt, the preset list or a menu is open. With no model, they show `Figure: no model`; Ctrl+5 with no preset file loaded shows `Figure: no preset file`. Holding a figure key acts once (no auto-repeat).
- **Two characters (2026-11-30):** **Figure, Character** picks who dances: **Skeleton** (the default) or **Dancer**, a stylized woman in a top and trousers made with Meshy AI. Both are drawn in the same neon look and dance the same dances. The figure changes at once; the choice is saved in `milk2.ini` as `szFigureCharacter`. Each character is a subfolder of `models\` with one `.glb`, so a model of your own goes in a new subfolder and shows up in the menu (up to 4).
- **Menu:** right-click, Figure. It has For this preset (Follow global, On, Off), On for all presets, Character, Style, Activity (Low, Medium, High; saved as `nFigureActivity`, default Medium), Dance mode (Flow, Classic) and Reload dance content. Style has Auto and a submenu per style: **All dances** locks the style, and each dance under it locks that one dance (it starts at the next beat). Everything is greyed out when there is no model.
- **Info card (F5):** when the card is shown, it has a line such as `Figure: House · basic-eight · 124 BPM`, with `free` when the dance runs without the beat and `(locked)` when a style is locked. It shows `Figure: Silence`, `Figure: Warm-up` or `Figure: Peak` in those states. It also shows the beat tracker's tempo and confidence, as `[beat X BPM, conf Y]`.
- **`figure-trace.csv`:** a diagnostics file next to `milk2.ini`, written when the beat is lost. It holds the beat tracker's input and output for the last 2 minutes.
- **Content and model:**
  - The dance library is in `content/dance/` (JSON files) and is copied to `plugins\Milkdrop2\dance`.
  - The models are `skeleton/skeleton-30k-slim.glb` and `dancer/dancer-30k-slim.glb` from `content/models/`, copied to `plugins\Milkdrop2\models`. The dancer was slimmed with `tools/slim-glb.py --rename-clip Idle_03=Idle_02 --rest-fingers Idle_02`: its idle clip gets the name the neutral pose uses, and its fingers keep the model's open hand (the idle clip clenched them, and the dance never moves fingers, so the hands looked like swollen claws). The build and the package copy only the models listed in `content/models/SHIPPED.txt` (`tools/stage-models.ps1`); a build also deletes any other `.glb` from its `models` folder, so an old or local copy is never picked. You can add your own model there (see the user guide).
  - A broken or missing file never stops the visualizer: the figure turns off with one message.
- **Packaging and licence:** both zips contain `dance\` and `models\`. The model's licence is **non-commercial**, so every copy of `models\` also carries `MODELS-LICENSE.md`. Read it before you use the program commercially.
- **`dance-errors.txt`:** when the dance content has errors, a readable list is written next to `milk2.ini` and the figure stays off with the toast `Figure: dance content has errors (see dance-errors.txt)`. The file is deleted after the next successful load.
- **Flow dance (the default):** the figure cuts the recorded dances into 4-count pieces and walks a graph of smooth joins between them, matched to the music's tempo and energy. It stays at least 16 counts in one recording before it jumps to another, and never goes back to a piece it played in the last 16 counts while it has another way. **Figure, Dance mode** switches between **Flow** and **Classic** (the phrase library); the choice is saved in `milk2.ini` as `bFigureFlow` (default Flow) and takes effect on the next beat. The info card adds `flow` while a flow piece plays. A model that cannot play the pieces dances Classic.
- **Reload dance content** (right-click, Figure): loads the dance files again while MilkDrop runs, without a restart and without loading the model again.
  - If a file has an error, the old dances keep playing, a message points to `dance-errors.txt`, and the file lists each error with its code, file and place in the file.
  - If the files are good, the new dances start at the end of the current dance, with a smooth fade. While the figure is off, they are ready at once.
  - If a style you had locked is gone, the figure goes back to Auto and says so.
  - The timing and state numbers of `tuning.json` apply the next time the figure is turned on.
- **Hardening:**
  - The move curves are prepared once when the files load, so each frame does less work.
  - One dance update takes about 0.06 ms in 95% of the frames on the shipped model; the limit is 2 ms. Shaping the model takes about 1.2 ms.
  - `timing.freeRunAfterSec` must now be at least 0.5 s.
  - More tests reject bad values in style and character files.
  - A guide for people who write dance content: [docs/dance/content-authoring.md](docs/dance/content-authoring.md).
- **Tools:** `tools/dance-lab/` has the converters that made the recorded content (`rokoko_to_content.py`, `aistpp_to_content.py`, `flow_build.py`) and a capture-from-video tool (`video_to_content.py`). `tools/dance-lab/music/` has 14 test tracks with their tempo expectations; `unit_tests.exe --dance-music` runs the engine on a track the way MilkDrop feeds it. Source recordings (FBX, video, datasets) never go into the repository. `content/dance/local/` is for dance content whose licence forbids redistribution: it is git-ignored, loaded only when present, and removed from the package.
- **Code:** `code/vis_milk2/dance/` (the pure engine) and `code/vis_milk2/figure/` (session, skinning, placement and the D3D renderer). Design: [docs/dance/architecture.md](docs/dance/architecture.md).

## Content

- **`content/presets/`:** 10,557 presets. Upstream ships no presets.
  - 9,795 from the "Cream of the Crop" pack by ISOSCELES, as distributed by projectM (top level).
  - 762 from the Milkdrop2077 folder that ships with Milkwave (`content/presets/Milkdrop2077/`).
- **`content/textures/`:** 98 textures: 67 from projectM's Milkdrop Texture Pack and 31 from Milkwave (used by the Milkdrop2077 presets).
- **`content/dance/` and `content/models/`:** the dancing figure's dance library and its two characters (see [Dancing figure](#dancing-figure-phase-17)).
- **More details:** the sources and licenses are in [content/PROVENANCE.md](content/PROVENANCE.md).

## Documentation

- **New guides:** `code/resources/Milkdrop2/docs/user-guide.html` and `preset-authoring.html` are offline HTML guides that open from the Help menu.
- **`LICENSE.txt`:** the MilkDrop 2 and MilkDrop3/BeatDrop licenses in one file, plus the license of this build's changes (BSD 3-Clause) and notes on the third-party files.
- **`README.md`:** a new one, replacing upstream's README.
- **The package** also includes `PROVENANCE.md` and Microsoft's D3DX license as `D3DX9-LICENSE.txt`.

## Work plans

The project was planned on top of the upstream commit above, as a roadmap of phases. Each phase was approved separately before it was built.

| Document | Contents |
|---|---|
| [Roadmap](docs/superpowers/plans/2026-10-24-milkdrop-suri-roadmap.md) | The full plan: phases -1 (cleanup), 0 (infrastructure), 2 (audio), 3–10, 13 and 14–15, with each phase's status |
| [Phases 3–4](docs/superpowers/plans/2026-10-24-phase-3-4-commands-and-context-menu.md) | Command table and right-click menu |
| [Phases 5–7](docs/superpowers/plans/2026-10-25-phase-5-7-effects-screens-desktop.md) | Effects, friendlier screens and Desktop mode |
| [Phases 8–9](docs/superpowers/plans/2026-10-25-phase-8-9-now-playing-sprites.md) | Song info, sprites and messages |
| [Phase 10 design](docs/superpowers/specs/2026-10-25-phase-10-drag-drop-playlist-design.md) and [plan](docs/superpowers/plans/2026-10-25-phase-10-drag-drop-playlist.md) | Drag & drop and Playlist |
| [Phase 13](docs/superpowers/plans/2026-10-27-phase-13-packaging.md) | Packaging |
| [Phases 14-15](docs/superpowers/plans/2026-10-27-phase-14-calm-motion.md) | Calm motion and the calm meter (done; manual test 2026-11-06/07, two fix rounds) |
| [Phase 17 design](docs/superpowers/specs/2026-11-07-phase-17-dance-engine-design.md) | The dancing figure: the design |
| Phase 17 plans: [M3b library](docs/superpowers/plans/2026-11-09-phase-17-m3b-library.md), [layer blend](docs/superpowers/plans/2026-11-10-phase-17-layer-blend.md), [M5 integration](docs/superpowers/plans/2026-11-10-phase-17-m5-integration.md) | The dance library, the blend at layer switches, and putting the figure into MilkDrop (earlier milestones: `2026-11-07-phase-17-m0-foundation.md` to `2026-11-08-phase-17-m4-choreography.md` in the same folder) |

Not built, by decision: webcam input, sending the image to other programs (Spout), and an x64 build. The Audio device menu is postponed until the audio code exposes device selection.

## Known issues

- VJ mode (`vj_mode=1` in `[settings]`, inherited from MilkDrop 2) has no menu item and was not tested in this build.
