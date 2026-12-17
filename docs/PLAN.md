# Plan

Agreed 2026-12-17.

## 1. Faithful core (in progress)
- [x] ROM loader that identifies the three supported versions by SHA-1
- [x] MMC2 (mapper 9) and MMC4 (mapper 10) with tile-triggered graphics latches
- [x] Reference 6502 interpreter
- [x] Picture chip (PPU) that keeps pattern fetches in hardware order
- [x] Headless runner; all three versions boot to a fight
- [x] SDL3 window with keyboard and gamepad
- [x] Audio (APU) through SDL3, queue kept to about two frames
- [ ] Static recompiler: translate the game code to C at build time from the
      player's ROM (generated code is never committed), with the interpreter as
      fallback and as the test oracle
- [ ] Frame-by-frame comparison tests against a trusted emulator's output
- [ ] Run-ahead to remove the game's built-in frame of input lag

## 2. Modern presentation and launcher
- Game logic at 60 Hz, display at 120 fps
- Widescreen: extend the arena and crowd using the game's own tiles at runtime
- CRT and scanline filters, optional borders
- Launcher to pick the version, display and co-op options

## 3. Two-player co-op
- Players swap after every win and every loss; one shared career
- Local hot-seat first, then online on the same Cloudflare-style infrastructure
  as the Excite Truck project

## 4. Later: 3D mode
- Voxel mode in the style of 3dSen, built from the player's ROM graphics
