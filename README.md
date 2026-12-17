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
| Punch-Out!! Gold Edition (Japan) | MMC4 |

ROM files are ignored by git (`*.nes`). Never commit them.

## Build

```
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

SDL3 is downloaded automatically if it is not installed. GitHub Actions builds
Windows and Linux (Steam Deck) binaries on every push; download them from the
run's Artifacts.

## Run

```
apartment_punch_out path/to/your-rom.nes
```

| NES | Keyboard | Gamepad |
|---|---|---|
| A (right punch) | X or L | B / Y |
| B (left punch) | Z or K | A / X |
| Start | Enter | Start |
| Select | Right Shift | Back |
| D-pad | Arrows or WASD | D-pad or left stick |

F11 toggles fullscreen, Esc quits.

`apo_headless <rom> [frames] [shot_every] [prefix]` runs the game without a
window and writes screenshots, for automated testing.

## Roadmap

See [docs/PLAN.md](docs/PLAN.md).
