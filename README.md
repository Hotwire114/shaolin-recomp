<p align="center">
  <img src="docs/logo.png" alt="Way of the Fist" width="640"><br>
  <b>Shaolin native recomp</b>
</p>

An unofficial native PC port of **Shaolin** (PlayStation, 1999/2000, European version SLES-01658), built by **static recompilation** with the open-source [psxrecomp](https://github.com/RetroPortingToolKit/psxrecomp) toolkit, the same way as [Jailbreak Recomp](https://github.com/Hotwire114/jailbreak-recomp). The game's PlayStation code is translated into C ahead of time and compiled for Windows: the game runs as native code, not in an emulator.

**You need your own copy of the game.** This repository contains no game code, no game assets and no Sony BIOS. The launcher reads your disc image, checks that it is the supported European release, and compiles the native game on your PC from it. Nothing from the game is ever downloaded or distributed.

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

1. Get the latest **ShaolinRecomp_x.y.zip** from the [Releases](../../releases) page, unzip it, and run `ShaolinRecomp.exe`.
2. **Find your game (.bin)**: pick the .bin, .cue or .iso of your Shaolin disc (Europe, SLES-01658). The launcher reads the image and checks the game file against the original release; a modified or damaged copy, or a different game, is turned away. Until it passes the check, the launcher shows only its own logo and uses nothing from the game.
3. The first setup downloads the pinned build tools (about 210 MB from the psxrecomp project's public releases), checks them, then compiles the game on your PC's cores. This takes about 5 to 20 minutes depending on your PC, and only happens once. Keep the window open.
4. Press **Play**.

Requirements: Windows 10 or 11 (64-bit), about 6 GB of free disk space, and an internet connection for the first setup. Your game lives in `%LOCALAPPDATA%\ShaolinRecomp` (saves in `saves\`).

Some antivirus programs (Norton, for example) hold a newly built, unsigned exe on its first start, so the game looks frozen for a moment. Wait, or start it again, or add an exclusion for that folder.

## What's different from the PlayStation version

- **Fights at the right speed.** Fights and the story run at the game's own pace (30 game steps a second, as on the PlayStation), with extra CPU time per frame so crowded 4-fighter fights hold it.
- **60 Hz timing.** The European disc runs at 50 Hz; the port runs it on 60 Hz timing, the speed of the original 60 Hz release. Menus draw at 60; fights and the story keep their own 30 game frames a second, as on the PlayStation. **Options > Frame rate > Original (50 Hz)** restores the PAL disc's own timing.
- **Widescreen 16:9 and 21:9.** A wider view of the 3D world, not a stretched picture: the 3D projection is widened, the game's own off-screen culling is widened when your game is compiled, and the HUD keeps its shape. Title, menus and loading cards are pictures painted for 4:3, so they stay 4:3 in the middle with a soft, darkened blur of themselves filling the sides instead of black bars. Movies stay 4:3 with black bars.
- **Render resolution** up to 4K, **anti-aliasing** (FXAA, FXAA HQ), **texture filters** (Sharp, Smooth, xBR), **Window / Borderless / Fullscreen** and V-Sync, all from the launcher.
- **HD HUD and text** (on by default). Letters, HUD frames, icons and menu text are redrawn smooth at your render resolution, outlines included, by an edge-directed pixel-art upscaler (xBR level 2) that runs on the graphics card for 2D sprites only. Painted 2D art (character portraits, the Style Select and menu backdrops) is smoothed with a Catmull-Rom filter instead, which removes the pixel steps without redrawing anything; cut-out outlines are smoothed too. The 3D world and movies keep your own texture filter. **Options > HUD and text > Original** brings back the PlayStation's pixels. No measurable cost: a 4-fighter battle holds 60 at 4K either way.
- **Textures in true perspective.** On the PlayStation, wall and floor textures swim and bend as the camera moves. The port keeps the exact depth of every 3D vertex in the game's own drawing code and maps textures with full perspective, everywhere, at no cost to the frame rate.
- **Third-person story camera.** When you choose NEW GAME or CONTINUE, the game asks which camera you want: TOP-DOWN (the PlayStation's own high view) or THIRD PERSON (behind you at the hero's height, looking ahead). Your answer is remembered for next time. The third-person camera grows with the hero from child to adult, and buildings or walls between you and the camera turn see-through. L2 still rises to the game's overview of the whole town, and back. Villagers are placed out to about three times the original distance in this view, so they are already standing in the street ahead instead of popping in (the game keeps two villagers loaded at a time; the two nearest get them, and people who stand together, like the twins, appear together).
- **Smooth shadows** (Options > Shadows). Character shadows get smooth, rounded outlines instead of the blocky steps of their tiny texture, in the story and in fights. Shows at raised render resolutions; Original keeps the PlayStation's edges.
- **Keyboard and mouse.** A PC keyboard layout out of the box (WASD or arrows, K/Enter confirm, I/Backspace back, J/L the other face buttons, U O Y P shoulders, Esc Start), a classic layout, or your own keys (Controls). In the menus the mouse wheel moves, left click chooses and right click goes back; on the Option and PC OPTION screens you can point at a row.
- **Fast loading** (on by default). Disc reads run 8x faster and loading screens run unthrottled, so a fight loads in about 5 seconds instead of 14 and the Option screen in 2 instead of 5. Music and speech streams still play at their own speed. **Options > Fast loading > Off** gives the original disc timing.
- **QUIT on the main menu.** A QUIT row under OPTION, in the menu's own lettering, closes the game.
- **PC options in the game.** Main menu > OPTION has a **PC OPTIONS** row, drawn in the game's own font, for frame rate, screen shape, display mode, resolution, filter, smoothing, HUD and loading. Changes apply at once and are saved for the launcher too.
- **Cheats** for the story (launcher > Cheats): unlimited vitality, unlimited endurance, max money, max level and stats. All off by default.
- **Native code everywhere.** The boot executable and all 46 code modules in `BIN/OVER.FLD` are compiled ahead of time. Code the game loads later from its character and stage packages is compiled in the background the first time it runs, with the same build tools.
- **Controllers:** any XInput controller (Xbox-style pads), in the launcher and in the game. Player 1 takes the first pad connected, with the keyboard working alongside it; player 2 takes the second.

## Known limitations

- Windows only, and only the European release (SLES-01658) is supported.
- The story and fights draw the game's own 30 new pictures a second, as on the PlayStation (menus draw at 60). The game's logic steps a fixed amount per frame, so running it faster would make everything faster.
- The faint motion trail the game lays over a fight's winning pose is left out: at raised render resolutions it showed as a blocky, shifted copy of the scene.
- 21:9 has not been checked in the game.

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
