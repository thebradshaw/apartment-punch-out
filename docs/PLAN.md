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
- [x] Static recompiler (`apo_recomp`): translates the game code to C from the
      player's ROM (generated code is never committed). The interpreter is the
      fallback around interrupts, and the test oracle: `apo_native_test` plays
      both side by side and compares memory, registers, cycles, picture and
      sound after every frame
- [ ] Frame-by-frame comparison tests against a trusted emulator's output
- [x] Run-ahead (0-2 frames) to remove the game's built-in input delay

## 2. Modern presentation and launcher
- [x] Game logic at 60 Hz on its own clock; frames shown on the next refresh of 120 Hz+ displays; VSync off option
- [x] Widescreen v2: continues each screen's own tile patterns (row period, diagonal repeat, borrowing from matching rows)
- [x] Pixel shape: TV 8:7 or square
- [x] Scanline and CRT filters, optional plain bezel border
- [x] Launcher: game version, ROM per version (auto-detected), display and latency options, saved settings
- [x] Punch button layout option (X = left, A = right on Xbox pads)
- [x] Controller check in the launcher (measured report rate, direct-read input path)
- [x] Program icon (original pixel-art pizza slice with a pair of boxing gloves hung over the crust)
- [x] Widescreen v3: per-side most-common tiles, diagonal repeat from clean rows, crowd band replaces posts and side stands
- [x] Overscan hidden by default (top and bottom 8 lines, as on a TV)
- [x] Launcher works fully with controller (stick or D-pad) and mouse; live controller report rate
- [x] Widescreen v4: scored row memory, crowd chosen away from opponent and posts, post sprites cleared, wall texture for score-box rows
- [x] Save state files (F5 / F8) for exact bug reports
- [x] Training scene drawn across the full width from the game's own map
- [x] Fights drawn from the ring's fixed tile layout instead of guessed patterns
- [x] Referee walks in and out at the widescreen edges
- [ ] Widescreen refinement per screen, from playtesting

## 3. Two-player co-op
- One shared career. Player modes: 1 player; 2 players swapping after every win
  and loss; 2 players swapping only after a loss
- [x] Local hot-seat with the three modes
- [x] Launcher look: original logo (tools/make_logo.py), a low poly model per option, settings page
- [x] Guided setup in the launcher (who, when to swap, controllers or code)
- [x] Online through the Excite Truck project's Cloudflare relay: the player
  whose turn it is runs the game with no added delay and streams the buttons;
  the other copy follows. Rejoin and late join by code

- [x] Career saved automatically and continued from the launcher, for one player and
  for two (same room or online)
- Version 1.0 is everything above

## 4. After 1.0: 3D mode (in progress)
- [x] Fights: opponent, Mac and referee as voxel figures, real ropes and
  posts, raised crowd and score boxes, shadows. All taken from the picture the
  game draws (src/app/scene3d.cpp), so timing and play don't change
- [x] Other screens as reliefs: lettering, portraits and sprites stand out
- [x] Switch between 2D and 3D at any moment; free camera and six ready views
- [x] 3D or 2D chosen on the launcher's settings page
- [ ] Refinement per screen and opponent, from playtesting
