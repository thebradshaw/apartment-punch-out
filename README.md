# Apartment Punch-Out

A native PC port of NES Punch-Out!! for Windows and Steam Deck, built for
two-player turn-based co-op, 120 fps presentation, widescreen and very low
input lag.

**This repository contains no game data.** You need your own copy of one of
these ROMs. The program checks which one you have when it loads it:

| Version | Chip |
|---|---|
| Punch-Out!! featuring Mr. Dream (USA) | MMC2 |
| Mike Tyson's Punch-Out!! (Rev 1) | MMC2 |
| Punch-Out!! Gold Edition (Japan) | MMC2 |

ROM files are ignored by git (`*.nes`). Never commit them.

## Build

```
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

SDL3 is downloaded automatically if it is not installed. GitHub Actions builds
Windows and Linux (Steam Deck) binaries on every push; download them from the
run's Artifacts.

### Native code

`apo_recomp` translates the program code in your own ROM to C, which is built
into one module per game. The program loads the module when it is next to the
executable and otherwise interprets the ROM; both play identically.

```
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release "-DAPO_NATIVE_ROMS=C:/roms/one.nes;C:/roms/two.nes"
```

The modules and the generated C contain game code. They stay in your build
folder: never commit or share them.

`apo_native_test <rom> <module>` plays both ways at once and stops at the
first difference.

## Run

Start `apartment_punch_out`. The launcher opens first. Put your ROMs next to
the program (or in a `roms` folder beside it), drag them onto the window, or
choose them from the launcher. Each ROM is recognised and stored under its
version, so you can switch between the three games from the launcher.

Settings are saved between runs. Esc in game returns to the launcher.

| NES | Keyboard | Gamepad |
|---|---|---|
| A (right punch) | X or L | B / Y |
| B (left punch) | Z or K | A / X |
| Start | Enter | Start |
| Select | Right Shift | Back |
| D-pad | Arrows or WASD | D-pad or left stick |

### Two players

Both kinds are on the launcher's main menu. Two players share one career and
swap after every fight, or only after a loss.

- **Two players, same room:** each player presses a button on their own
  controller to claim it. The keyboard counts as a controller. Only the player
  whose turn it is has control.
- **Two players, online:** one player starts a game and gets a 4-letter code,
  the other types it in. Both need the same ROM. Whoever has the controls plays
  with no added delay; the other watches the same fight a moment later. If
  someone drops out they can come back with the same code.

When a fight ends, the bottom right corner shows whose turn it is, or
"Switching to Player 2", for a few seconds.

### 3D view

Set View to 3D on the launcher's settings page, or press V (or click the left
stick) in the game to switch between the flat picture and the
3D view at any moment. It is built live from the picture the game draws, and
play is the same in both.

| Camera | Keyboard and mouse | Gamepad |
|---|---|---|
| Next ready-made view | C | RB (LB for the previous one) |
| Turn | Drag with the left button | Right stick |
| Zoom | Wheel | |
| Reset | Right click | Click the right stick |

F11 toggles fullscreen. F5 saves a state file of the exact moment (to send
with bug reports) and F8 loads the last one. On Windows the files are in
`%APPDATA%\ApartmentPunchOut\ApartmentPunchOut\states`.

`apo_headless <rom> [frames] [shot_every] [prefix]` runs the game without a
window and writes screenshots, for automated testing.

## Roadmap

See [docs/PLAN.md](docs/PLAN.md).

## Controllers

XInput and DirectInput pads both work. Layouts come from SDL and from the
community [SDL_GameControllerDB](https://github.com/mdqinc/SDL_GameControllerDB)
(zlib licence, embedded in `src/app/pad_db.h` by `tools/make_pad_db.py`). When a
pad is in neither, pressing a button on it in the launcher opens a setup screen;
the result is kept in `controllers.txt` beside the settings. Settings > "Set up a
controller" opens the same screen for any pad.

## Saved careers

The career saves itself between rounds and fights: one per game for one player,
one for two (shared by same-room and online play, kept by the host's computer).
Choose it again in the launcher to continue. Leaving during a round goes back to
just before its bell, and a game over removes the save. The files are in the
`careers` folder beside the settings. They are tied to the save state version
(`kStateVersion` in `src/core/nes.cpp`): raising it makes old careers unreadable.

`apo_career_test <rom>` checks all of this with a scripted player.
