<p align="center">
  <img src="docs/logo.png" alt="Way of the Fist" width="640">
</p>

# Shaolin Recomp

An unofficial native PC port of **Shaolin** (PlayStation, 1999, European version SLES-01658), built by **static recompilation** with the open-source [psxrecomp](https://github.com/RetroPortingToolKit/psxrecomp) toolkit, the same way as [Jailbreak Recomp](https://github.com/Hotwire114/jailbreak-recomp). The PlayStation game code is translated into C ahead of time and compiled for Windows. It isn't an emulator running the game image: the game runs as native code, which is what makes widescreen, high resolutions and the PC features below possible.

**You need your own copy of the game.** This repository contains no game code, no game assets and no Sony BIOS. The launcher reads your disc image, checks it's the supported European release, and compiles the native game on your PC from it. Nothing from the game is ever downloaded or distributed.

## Screenshots

| | |
| --- | --- |
| ![The story in 16:9 with the third-person camera](docs/screenshots/story-third-person.jpg) | ![A four-fighter fight in 16:9](docs/screenshots/fight-widescreen.jpg) |
| *The story in 16:9 with the third-person camera* | *A four-fighter fight in 16:9 with the HD HUD* |
| ![The game's main menu with the QUIT row](docs/screenshots/main-menu.jpg) | ![Choosing the story camera](docs/screenshots/camera-choice.jpg) |
| *The game's main menu, with QUIT* | *Choosing the story camera when you start* |
| ![PC OPTIONS inside the game's Option screen](docs/screenshots/pc-options.jpg) | ![The launcher](docs/screenshots/launcher.jpg) |
| *PC OPTIONS inside the game's own Option screen* | *The launcher* |

## Download and play

Get the latest **ShaolinRecomp_x.y.zip** from the [Releases](../../releases) page, unzip it, and run `ShaolinRecomp.exe`.

1. **Find your game (.bin)**: pick your own disc image (.bin/.cue or .iso, European version). A modified copy or a different game is turned away, and until your disc passes the check the launcher uses nothing from the game.
2. The first setup downloads the pinned build tools (about 210 MB from the psxrecomp project's public releases), then compiles the game on your PC's cores. This takes about 5-20 minutes depending on your PC, only the first time. Keep the window open.
3. Press **Play**.

Requirements: Windows 10 or 11 (64-bit), about 6 GB of disk space, and an internet connection for the first setup. After that the game runs offline. Data lives in `%LOCALAPPDATA%\ShaolinRecomp` (saves in `saves\`).

Some antivirus programs (Norton, for example) hold a newly built, unsigned exe on its first launch, so the game looks frozen. Wait, or close it and press Play again, or add an exclusion for that folder.

## What's new compared with the PlayStation version

### Frame rate and speed
- **60 Hz timing.** The European disc runs at 50 Hz; this runs it at 60 Hz, the speed of the original 60 Hz release. Menus run at 60, and fights and the story keep the game's own 30 frames a second, as on the PlayStation. **Original (50 Hz)** is one option away if you want the PAL timing back.
- **Fights hold their speed.** Crowded four-fighter fights get extra CPU time, so they never slow down.
- **Fast loading.** Fights load in about 5 seconds instead of 14. Music and speech still play at normal speed. Can be switched off.

### Picture
- **Widescreen 16:9 and 21:9.** A real wider view of the 3D world (not stretched), with the HUD kept in shape. Title, menus and loading screens are painted for 4:3, so they stay 4:3 with a soft blur of themselves at the sides instead of black bars.
- **Render resolution** from native up to 4K, **anti-aliasing** (FXAA, FXAA HQ) and **texture filters** (Sharp, Smooth, xBR). Window, borderless or fullscreen.
- **HD HUD and lettering.** Text, icons and HUD frames are redrawn smooth at your resolution, and painted art like the portraits is smoothed. **Original** brings back the PlayStation's pixels.
- **No more swimming textures.** Wall and floor textures stay put as the camera moves, instead of bending like they did on the PS1.
- **Smooth shadows.** Rounded shadow edges instead of blocky steps, in the story and in fights.

### Story
- **Third-person camera (experimental).** When you pick NEW GAME or CONTINUE, the game asks which camera you want: **TOP-DOWN** (the original view) or **THIRD PERSON**, a camera behind your character looking ahead. It adjusts as your character grows up, buildings in the way turn see-through, and L2 still shows the overview of the whole town. Villagers appear from further away, so they don't pop in. It's still experimental: the game was only ever made for the top-down view, so expect the odd rough edge. Your choice is remembered for next time.
- **Cheats** (all off to start): unlimited vitality, unlimited endurance, max money, max level and stats.

### Quality of life
- **PC OPTIONS** inside the game's own Option menu, in the game's font. Frame rate, screen, resolution, filter, HUD and loading, all applied without leaving the game.
- **QUIT** on the game's main menu.
- **Controllers.** Any Xbox-style controller works in the launcher and the game. Player 1 uses the first controller (the keyboard works alongside it), player 2 the second.
- **Keyboard and mouse.** A PC keyboard layout out of the box, a classic layout, or your own keys. In the menus, scroll to move, click to choose and right-click to go back.

## Known limitations

- Windows only, and only the European release (SLES-01658).
- The story and fights run at the game's own 30 frames a second, as on the PlayStation. The game's logic moves a fixed amount every frame, so running it faster would just make everything faster.
- The third-person camera is experimental (see above).
- The faint motion trail over a fight's winning pose is left out, as it looked like a blocky copy of the scene at higher resolutions.
- 21:9 hasn't been fully tested.

## How it works (for the curious)

| Piece | What it does |
| --- | --- |
| `source/launcher.c` | The launcher: disc check, first-run setup, options, Play. Its look is drawn in code (no game art). |
| `tools/setup_game.py` | Verifies and unpacks the pinned psxrecomp framework, builds the generic recompiler. |
| `tools/install_game.py` | Recompiles `SLES_016.58` and the `OVER.FLD` modules from your disc and builds the game. |
| `tools/overlay_profile.py`, `recipe/overlays.json` | Where each `OVER.FLD` module is linked (addresses and SHA-256 digests only). |
| `source/shaolin_pc.c` | 60 Hz timing, fast loading, cheats, and the battles' CPU-time gate. |
| `source/sh_camera.c`, `sh_ghost.c`, `sh_villagers.c` | Third-person story camera, see-through walls (and the win-pose trail and 2D-screen checks), villagers placed further out. |
| `source/sh_mainmenu.c` | The main menu's QUIT row and camera question, drawn with the game's own letters and font. |
| `source/pc_menu.c` | The PC OPTIONS page inside the game. |
| `source/runtime-CMakeLists.txt` | Builds the game; patches copies of the runtime's GPU and renderer files (widescreen HUD, HD HUD, smooth shadows, menu sides) and, for player builds, leaves out the developer debug port. |
| `tools/stage_overlay_toolchain.py` | Lets the game compile code it loads later, using the tools setup installed. |
| `recipe/toolkit.json` | The pinned build tools (URL, size, SHA-256). |

Building the launcher: `powershell -File Build-Launcher.ps1` (uses the clang that setup installs).

## Licence

The launcher and tools are LGPL-2.1-or-later; the Way of the Fist logo (`docs/logo.png`, `source/logo.png`) and icon are the project's artwork (see `LICENSE`). psxrecomp and its components keep their own licences (`licences/`). Shaolin is © 1999 Polygon Magic / THQ; this project is not affiliated with them.
