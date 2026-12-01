# MilkDrop 3.0.S (SURI build)

[![MilkDrop 3.0.S: live visuals for any music you play, with a 3D skeleton dancing to the beat](docs/images/milkdrop-3.0.S-banner.png)](https://github.com/SaarSin/MilkDrop3-SURI/releases)

A standalone Windows music visualizer. It shows MilkDrop presets reacting to whatever is playing through your speakers (Spotify, YouTube, any player), captured with WASAPI loopback. No Winamp or plugin host is needed.

This build is based on [milkdrop2077/MilkDrop3](https://github.com/milkdrop2077/MilkDrop3) (version 3.0.A, commit `6b39088`), which is itself based on MilkDrop 2 and BeatDrop. Everything that changed since is listed in [CHANGES.md](CHANGES.md).

## Demo

[![Demo video: a skeleton and a dancer dancing to trance in MilkDrop 3.0.S](https://img.youtube.com/vi/5zqaBC60CkI/maxresdefault.jpg)](https://www.youtube.com/watch?v=5zqaBC60CkI)

▶ [Watch the demo on YouTube](https://www.youtube.com/watch?v=5zqaBC60CkI): one minute recorded straight from the program, with the figure dancing to the beat as the presets change.

## What 3.0.S adds to upstream 3.0.A

Upstream `milkdrop2077/MilkDrop3` has not changed since the commit this build started from, so everything below is on top of the latest upstream version.

### New features

- **Right-click menu** for presets, effects, view, motion, the dancing figure, sprites, messages and help. All keyboard shortcuts still work; the keys, the menu and the tray icon run the same commands.
- **Real-time effects**: 11 effects you can combine — mirrors, kaleidoscope, ripple, zoom, swap axes, tunnel, invert, mono, posterize and hue spin, plus brightness and contrast. They work on any preset and are never saved into the preset file.
- **Friendlier screens**: card-style info, messages and paged F1 help; text sizes follow the screen's DPI.
- **Desktop mode**: the visualization becomes your animated wallpaper, behind the desktop icons. Turn it on with Ctrl+Alt+Shift+D or from the View menu. A tray icon appears while it's on, and your own wallpaper is never changed.
- **Now Playing**: shows the title and artist of the current song, from the Windows media controls.
- **Sprites and messages**: PNG, GIF and JPG images over the visualization. Move them with the mouse, resize them with the wheel, and save them with the preset.
- **Drag & drop and Playlist**: drop presets or folders onto the window, and build playlists with the P key (`.m3u` save and load).
- **Search in the preset list**: type in the list (L) to show only the matching presets and folders; `*` and `?` work as wildcards.
- **Calm motion**: per-preset Speed (Ctrl+Shift+ + / -), Sensitivity (Ctrl+ + / -) and Anti-flicker (right-click, Motion) to tame presets that move too fast or flicker. Presets never run faster than 60 steps per second, even on a 144 Hz display.
- **Calm meter**: Ctrl+9 measures flashes and motion on screen and suggests calm values; Ctrl+7 applies them. It never changes anything by itself.
- **Dancing figure**: a neon 3D figure that dances to the beat over the picture (off by default; Ctrl+Shift+5 or right-click, Figure). 7 dance styles, including dances recorded with motion capture, a tempo tracker, smooth joins between moves, and two characters to choose from: Skeleton and Dancer.
- **Stable audio**: capture recovers when the audio device changes or is unplugged, and works on multichannel (7.1) devices that made upstream exit silently.

### Fixes to inherited bugs

- "Preset not found" on every Space after one failed load.
- The preset list showing another folder's presets when L was pressed during the start-up scan.
- A hang when closing the window during the preset scan.
- Stretched sprites in non-4:3 windows.
- After K, the digit keys kept launching sprites until a restart; Ctrl+Y (stop the message) did nothing.
- A crash when a random message was requested and none were defined.
- A clear error message and a log file (`MilkDrop3.log`) instead of a silent exit when audio fails.

### Content

- **10,557 presets**: 9,795 from projectM's "Cream of the Crop" pack and 762 MilkDrop2077 presets from Milkwave (in the `Milkdrop2077` folder). Upstream ships no presets.
- **98 textures** from projectM's Milkdrop Texture Pack and Milkwave.
- **The dance library and two 3D characters** for the dancing figure.
- **New offline guides** (user guide and preset authoring) under Help in the menu.

### Build and cleanup

- Builds with Visual Studio 2022 from one command (`build.ps1`), downloads D3DX9 by itself, and has unit tests for the logic of every new feature.
- Packaged as ready-to-run zips (no installer: unzip and run).
- Removed: the Winamp layer and player commands, the Linux launcher, project files for old Visual Studio versions, prebuilt binaries and unused code and strings.
- Not built, by decision: webcam input, Spout output and an x64 build.

The full list, with every key, setting and limit, is in [CHANGES.md](CHANGES.md).

## Download and run

1. Download a zip from [Releases](https://github.com/SaarSin/MilkDrop3-SURI/releases):
   - `MilkDrop3-SURI-3.0.S-win32.zip` has all the presets.
   - `MilkDrop3-SURI-3.0.S-win32-curated.zip` has 500 selected presets.
2. Unzip it into any folder.
3. Run `MilkDrop3.exe`, then play music.

It needs Windows 10 or 11. Press **F1** for help, **Space** for the next preset, or right-click for the menu. The full user guide is under Help in the menu.

**Official downloads are only on this repository's [Releases](https://github.com/SaarSin/MilkDrop3-SURI/releases) page** (github.com/SaarSin/MilkDrop3-SURI). Copies offered on other sites are not from this project and may have been changed.

If you enjoy it, you can [buy me a coffee](https://buymeacoffee.com/saarsin). The link is also under Help in the menu.

## Build from source

You need Visual Studio 2022 with "Desktop development with C++".

```powershell
.\build.ps1            # Release build -> build\Release\MilkDrop3.exe
.\build.ps1 -Run       # build and run
.\build.ps1 -Test      # build and run the unit tests
.\build.ps1 -Package   # build the release zips in dist\
```

The build downloads D3DX9 from NuGet automatically. See [docs/PROJECT_STATUS.md](docs/PROJECT_STATUS.md) for the code layout and notes, and [docs/superpowers/](docs/superpowers/) for the plans each feature was built from.

## License and credits

- **Code:** BSD licenses. MilkDrop 2 is © Nullsoft, MilkDrop3 / BeatDrop is © Maxim Volskiy and contributors, and the changes in this build are © SaarSin. See [LICENSE.txt](LICENSE.txt).
- **Presets and textures:** from the projectM community packs and Milkwave. They are credited to their authors by file name. See [content/PROVENANCE.md](content/PROVENANCE.md). If you are a preset author and want your work removed, please open an issue.
- **3D character model:** generated with [Meshy AI](https://www.meshy.ai) (paid plan), with animations from Meshy's library. For non-commercial use only; see [content/MODELS-LICENSE.md](content/MODELS-LICENSE.md).
- **D3DX9 runtime DLLs:** redistributed under Microsoft's terms, which are included in the package.
