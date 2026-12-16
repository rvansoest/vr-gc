# Virtua Racing for the GameCube

An unofficial port of the arcade game Virtua Racing (Sega Model 1, 1992), running on the GameCube hardware at the
arcade's speed: 3D on the GameCube's graphics chip, sound, the cabinet controls mapped to a controller,
and records saved to the SD card.

**No game data is included. You need your own ROM set.** Virtua Racing is a game by SEGA; this project is not
affiliated with or endorsed by SEGA.

| | |
|---|---|
| ![Start](screenshots/02-go.png) | ![Bay Bridge](screenshots/03-bay-bridge-start.png) |
| ![Acropolis](screenshots/05-acropolis-coast.png) | ![Sand Park, extra course](screenshots/09-sand-park-banking.png) |

## What you need
- A GameCube with [Swiss](https://github.com/emukidid/swiss-gc) or another homebrew loader.
- An SD card adapter: SD2SP2, SD Gecko (slot A or B) or GC Loader.
- The `vr` ROM set from MAME (`vr.zip`; if your set is split, also `vformula.zip`).

## Install
1. Unzip the release to the root of the SD card. You get `apps/vrbench/`.
2. Copy `vr.zip` (and `vformula.zip`) into `apps/vrbench/roms/`. Do not unpack them.
3. Start `apps/vrbench/default.dol`.

The first start converts the ROMs and prepares the start-up logo. This takes about a minute; do not power off.
Later starts go straight to the game.

## Extra courses (optional)
[vr-complete](https://github.com/brunodpoliveira/vr-complete) can build a set with the courses of the 32X version
(Sand Park and Highland) with direction and weather selection. Build its `arcade32x` pack yourself from your own
ROMs and disc image, and copy the resulting `vr.zip` to `apps/vrbench/roms/extended/`. After the next start you
can choose it under **Settings -> Courses**.

## Saturn courses (optional)
The same tools can build a set with the seven courses of the Saturn version (Alpine, Amazon Falls, Diablo
Canyon, Metropolis, Pacific Coast, Surfers Oval, Surfers Road), each in both directions, next to the three arcade
courses. You need your own ROM set and your own **European** Saturn disc image:

```
vrtools build --roms ROMS --saturn "Virtua Racing (Europe).cue" --out SET
```

Copy `SET/vr.zip` to `apps/vrbench/roms/saturn/` (not to `roms/extended/`). After the next start choose
**Settings -> Courses -> SATURN**.

## Controls
| Input | Action |
|---|---|
| Control Stick | steering (and choosing on the select screens) |
| R or A | accelerate |
| L or B | brake |
| START | start (inserts a coin itself); during a race: pause menu |
| Z | insert coin |
| X, Y, D-pad left/right | the four camera views |
| D-pad down / up | shift down / up (manual) |
| L + START | menu outside a race |
| Z + START, held 1 s | quit |

For a manual gearbox hold START while pressing the accelerator on the select screen.

## Settings
Effects and music volume, 4:3 or 16:9, picture filter (normal, sharp, soft, scanlines), brightness, draw distance
and course set. **Game settings** opens the arcade cabinet's own test menu.

PAL consoles run at 60 Hz. Hold B while starting to keep 50 Hz (the game then runs slower than the arcade).

## Building
`./build.sh` (needs Docker or Podman). The program contains no code or data taken from the ROMs: the program for
the cabinet's math chip is translated to PowerPC on the GameCube itself, from your ROM, when the game starts.

## Licences
BSD-3-Clause for the port; see `LICENSE` and `THIRD_PARTY_NOTICES.md`. Parts of the emulation come from MAME.
