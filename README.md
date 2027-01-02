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
| ![The game's main menu with the ONLINE and QUIT rows](docs/screenshots/main-menu.jpg) | ![Eight-player Versus](docs/screenshots/eight-players.jpg) |
| *The game's main menu, with ONLINE and QUIT* | *Eight-player Versus: each controller is a player, the rest are the computer* |
| ![Online rooms](docs/screenshots/online-rooms.jpg) | ![Choosing the story camera](docs/screenshots/camera-choice.jpg) |
| *Online rooms: pick a name, then host or join* | *Choosing the story camera when you start* |
| ![PC OPTIONS inside the game's Option screen](docs/screenshots/pc-options.jpg) | ![The launcher](docs/screenshots/launcher.jpg) |
| *PC OPTIONS inside the game's own Option screen* | *The launcher* |

## Download and play

Get the latest **ShaolinRecomp_x.y.zip** from the [Releases](../../releases) page, unzip it, and run `ShaolinRecomp.exe`.

1. Optional: **Install folder** picks where the game goes (about 6 GB), on any drive. The default is `%LOCALAPPDATA%\ShaolinRecomp`.
2. **Find your game (.bin)**: pick your own disc image (.bin/.cue or .iso, European version). A modified copy or a different game is turned away, and until your disc passes the check the launcher uses nothing from the game.
3. The first setup downloads the pinned build tools (about 250 MB from the psxrecomp project's public releases), then compiles the game on your PC's cores. This takes about 5-20 minutes depending on your PC, only the first time. Keep the window open.
4. Press **Play**.

Requirements: Windows 10 or 11 (64-bit), about 6 GB of disk space, and an internet connection for the first setup. After that the game runs offline. Your saves are in the game folder's `saves\`. To move an installed game to another folder or drive later, choose **Game installation > Game folder**: saves, settings and build tools go with it.

Some antivirus programs (Norton, for example) hold a newly built, unsigned exe on its first launch, so the game looks frozen. Wait, or close it and press Play again, or add an exclusion for your game folder.

## What's new compared with the PlayStation version

### Frame rate and speed
- **60 Hz timing.** The European disc runs at 50 Hz; this runs it at 60 Hz, the speed of the original 60 Hz release. Menus run at 60, and fights and the story keep the game's own 30 frames a second, as on the PlayStation. **Original (50 Hz)** is one option away if you want the PAL timing back.
- **Fights hold their speed.** Crowded four-fighter fights get extra CPU time, so they never slow down.
- **Built for speed.** The game is compiled with link-time optimisation and a speed profile (`recipe/game.profdata`) recorded from real play, which leaves far more headroom on slower PCs.
- **Fast loading.** Loads finish much sooner. Music and speech still play at normal speed. Can be switched off.

### Picture
- **Widescreen 16:9 and 21:9.** A real wider view of the 3D world (not stretched), with the HUD kept in shape. Title, menus and loading screens are painted for 4:3, so they stay 4:3 with a soft blur of themselves at the sides instead of black bars.
- **Render resolution** from native up to 4K, **anti-aliasing** (FXAA, FXAA HQ) and **texture filters** (Sharp, Smooth, xBR). Window, borderless or fullscreen.
- **HD HUD and lettering.** Text, icons and HUD frames are redrawn smooth at your resolution, and painted art like the portraits is smoothed. **Original** brings back the PlayStation's pixels.
- **No more swimming textures.** Wall and floor textures stay put as the camera moves, instead of bending like they did on the PS1.
- **Smooth shadows.** Rounded shadow edges instead of blocky steps, in the story and in fights.
- **Lifebar colour.** Keep the game's green lifebars or make them red, blue, pink, yellow, orange, purple, cyan or white (**Options > Lifebar colour**). Online, everyone sees their own choice.

### Multiplayer and online
- **Up to 8 players.** The game's own VS. FOUR PLAYERS and VS. EIGHT PLAYERS work as they did with multitaps on the PlayStation. Plug in up to four controllers and each one is its own player; any seat nobody takes is played by the computer.
- **Online play.** Choose **Online** in the launcher, or **ONLINE** on the game's main menu, to host a room or join one. Rooms take up to 8 players, have a ready-up and a chat, and the seats nobody fills are played by the computer. An online game goes straight to Versus Mode Select, and there's no way back to the title or the story from there. Everyone's game runs the same, so online always uses 60 Hz timing and fast loading, with no cheats.
- **Every character online.** Online, all 57 fighters are unlocked for everyone: Jun, Alex, the masters and the people from the story.
- **Gauntlet.** A new mode in Versus, next to VS. COMPUTER: one fight that never stops. Opponents from all over the game walk in one after another, up to three at once, with a boss on their own every tenth, and they all want you. They take turns attacking, each knock-out gives you a little health back, and it lasts until you go down. Then the game shows how many you defeated and your best so far, and you can go again or quit. Not available online.
- **Practice.** Next to Gauntlet in Versus: train against one opponent who stands still, blocks or fights back. Nobody is knocked out and health comes back on its own. Your button presses, the hits in a row and their damage show on screen. START opens a menu to change the opponent, their style and what they do, and to read the moves of your style, straight from your disc. Not available online.
- **The bosses' style.** Luo Tai and the other bosses fight in a seventh style the game never lets you pick. In Versus (and online), Player Select now has a seventh icon, **BOSS**: press Right past the last style or Left past the first. Every fighter can use it. It isn't offered in the story or TIME ATTACK.

### Story
- **Third-person camera (experimental).** When you pick NEW GAME or CONTINUE, the game asks which camera you want: **TOP-DOWN** (the original view) or **THIRD PERSON**, a camera behind your character looking ahead. It adjusts as your character grows up, buildings in the way turn see-through, and L2 still shows the overview of the whole town. Villagers appear from further away, so they don't pop in. It's still experimental: the game was only ever made for the top-down view, so expect the odd rough edge. Your choice is remembered for next time.
- **Cheats** (all off to start): unlimited vitality, unlimited endurance, max money, max level and stats, and **all characters in Versus**.

### Achievements
- **22 achievements, 460 points.** Start a story, buy your first meal at a restaurant, sleep at an inn 10 times, grow up, reach level 15 and 30, fill your purse (1,000 and 9,999 copper), reach the Black Lotus Temple, beat Bao Shan Mei, take the dark path at the end of the T'ai Chi Chuan story, finish a story, finish it in each of the six schools (and all six), win a Versus fight, win an eight-fighter fight and fight online. A small card at the top left of the game shows each one as you earn it (it waits until a fight is over), and **Pop-ups** under **Achievements** in the launcher turns the cards off. **Achievements** in the launcher lists them all with your progress. Story achievements count only with the story cheats off. They're kept in `achievements.ini` in the game folder, and `achievements.json` there lists them with their points for other launchers.

### Quality of life
- **PC OPTIONS** inside the game's own Option menu, in the game's font. Frame rate, screen, resolution, filter, HUD and loading, all applied without leaving the game.
- **ONLINE and QUIT** on the game's main menu.
- **Install anywhere.** Choose the game's folder and drive before you install, or move it later from Game installation. A folder that already holds the game (after reinstalling Windows, say) is simply picked up.
- **Automatic updates.** The launcher checks GitHub for a new version when it starts, updates itself and rebuilds your game if the new version needs it. Your saves and settings are left alone. Set `auto_update=0` in `launcher.ini` to turn it off.
- **Controllers.** Any Xbox-style controller works in the launcher and the game. Player 1 uses the first controller (the keyboard works alongside it), player 2 the second, and so on up to player 4.
- **Keyboard and mouse.** A PC keyboard layout out of the box, a classic layout, or your own keys. In the menus, scroll to move, click to choose and right-click to go back.

## Known limitations

- Windows only, and only the European release (SLES-01658).
- The story and fights run at the game's own 30 frames a second, as on the PlayStation. The game's logic moves a fixed amount every frame, so running it faster would just make everything faster.
- The third-person camera is experimental (see above).
- The faint motion trail over a fight's winning pose is left out, as it looked like a blocky copy of the scene at higher resolutions.
- 21:9 hasn't been fully tested.
- Online play is new. It needs the internet, and rooms go through the psxrecomp project's public lobby server. Updating an older install needs a rebuild, which the launcher does for you.
- Some antivirus programs flag the launcher when it updates itself, because it is a new, unsigned program replacing itself. If yours does, allow the ShaolinRecomp folder.

## How it works (for the curious)

| Piece | What it does |
| --- | --- |
| `source/launcher.c` | The launcher: disc check, first-run setup, options, Play. Its look is drawn in code (no game art). |
| `tools/setup_game.py` | Verifies and unpacks the pinned psxrecomp framework, builds the generic recompiler. |
| `tools/install_game.py` | Recompiles `SLES_016.58` and the `OVER.FLD` modules from your disc and builds the game. |
| `tools/overlay_profile.py`, `recipe/overlays.json` | Where each `OVER.FLD` module is linked (addresses and SHA-256 digests only). |
| `source/shaolin_pc.c` | 60 Hz timing, fast loading, cheats, and the battles' CPU-time gate. |
| `source/sh_camera.c`, `sh_ghost.c`, `sh_villagers.c` | Third-person story camera, see-through walls (and the win-pose trail and 2D-screen checks), villagers placed further out. |
| `source/sh_mainmenu.c` | The main menu's ONLINE and QUIT rows and camera question, drawn with the game's own letters and font; online, the way straight to Versus and no way back out. |
| `source/pc_menu.c` | The PC OPTIONS page inside the game. |
| `source/sh_achievements.c`, `sh_achievements.h` | Achievements: what the game is watched for, the banner, and `achievements.ini` / `achievements.json` (the list and points are shared with the launcher). |
| `source/sh_lifebar.c` | The lifebar colour: recolours the lifebars' two shaded quads while the GPU draws them, then puts the game's memory back. |
| `source/sh_bossstyle.c`, `tools/make_boss_art.py`, `art/` | The BOSS style in Versus: the seventh icon and its picture, and the fight taking the bosses' style. `make_boss_art.py` turns the two pictures in `art/` into `source/sh_boss_art.h`. |
| `source/sh_gauntlet.c` | Gauntlet: the row in Mode Select, opponents read from your disc during the fight, who may attack when, and the ending with REPLAY and QUIT. |
| `source/sh_practice.c`, `source/sh_fight.h` | Practice: the opponent, its menu in the pause box, the buttons and hits on screen, and the move lists read from your disc. `sh_fight.h` is what it shares with Gauntlet. |
| `source/runtime-CMakeLists.txt` | Builds the game; patches copies of the runtime's GPU and renderer files (widescreen HUD, HD HUD, smooth shadows, menu sides) and, for player builds, leaves out the developer debug port. |
| `tools/stage_overlay_toolchain.py` | Lets the game compile code it loads later, using the tools setup installed. |
| `recipe/game.profdata`, `source/sh_pgo.c` | The speed profile: how often each compiled function and branch ran in a training session (function names, hashes and counts; no game code or data), and the training build's recorder. |
| `recipe/toolkit.json` | The pinned build tools (URL, size, SHA-256). |
| `recipe/online.json` | The pinned online components setup downloads: recomp-ui (launcher rooms), recomp-net (netplay) and retcomm-rbengine (rollback), all MIT. |

Building the launcher: `powershell -File Build-Launcher.ps1` (uses the clang that setup installs).

## Licence

The launcher and tools are LGPL-2.1-or-later; the Way of the Fist logo (`docs/logo.png`, `source/logo.png`) and icon are the project's artwork (see `LICENSE`). psxrecomp and its components keep their own licences (`licences/`), as do recomp-ui, recomp-net and retcomm-rbengine (MIT), which setup downloads from the RetroPortingToolKit project. Shaolin is © 1999 Polygon Magic / THQ; this project is not affiliated with them.
