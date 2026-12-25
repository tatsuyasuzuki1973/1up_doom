# 1up_doom

Play your own copy of DOOM on a small Arcade1Up cabinet: one stick, two buttons, a screen that stands upright, and a map that is always on below the picture.

**[Take the tour](https://tatsuyasuzuki1973.github.io/1up_doom/)**: the controls, the board and the setup in pictures.

What is in here:

- a patch for [libretro-prboom](https://github.com/libretro/libretro-prboom) with a two-button layout and the map panel
- `doomboot`, a small standalone loader that starts DOOM on the cabinet with no menu system around it
- a build script that puts both together into a folder for a USB stick
- [how to get from the closed box to a running game](docs/cabinet.md): cables, backup, the one change to the cabinet, and recovery

**No game data and no Arcade1Up firmware are included.** You need your own WAD files, and you prepare the cabinet from a backup of your own machine.

## Status

| | |
|---|---|
| Cabinet | Arcade1Up PAC-MAN Partycade, **model 8223** (board GBX70-V01, Rockchip RK3032, 128 MB RAM). Other models are untested |
| Starting programs from a USB stick at power-on | Works on the real cabinet |
| DOOM and the loader | Run on the real cabinet, started from a homemade menu: about 56 frames/s on average, on a panel that shows about 59 |
| The standalone folder below | Run on the real cabinet with four WADs, from the list into a game and out again: 56.5 frames/s on average. **Not tried yet:** starting it on a cabinet prepared with this guide, a single WAD, and going back to the cabinet's own menu |

## Quick start

1. Prepare the cabinet once, so that it starts `menu/menu.sh` from a USB stick: [docs/cabinet.md](docs/cabinet.md).
2. Build (below).
3. Copy the `menu` folder from `build/usb` to the root of a FAT32 USB stick.
4. Put your WADs in `menu/wad`. With the Steam version of "DOOM + DOOM II", they are in the `base` folder of the installation.
5. Plug the stick into the cabinet through an OTG adapter and switch on.

```
USB stick
└─ menu
   ├─ menu.sh                 started by the cabinet
   ├─ doomboot                the loader
   ├─ prboom_libretro.so      the game engine
   ├─ wad                     your WAD files
   └─ save                    saved games
```

With one WAD the game starts straight away. With more you choose from a list. If something fails, the reason is written to `menu/doom-log.txt`.

## Controls

"1" is the left button and "2" the right one. "1P" and "2P" are the two small START GAME buttons.

| Input | In the game | In menus |
|---|---|---|
| Up, down | Move | Choose |
| Left, right | Strafe | Change a value |
| 1 | Fire | Confirm |
| 2 | Open doors, use switches | Back, close |
| Hold 2 + left, right | Turn. You can fire at the same time | |
| Tap 1P | Next weapon | |
| Hold 1P + left, right | Previous, next weapon | |
| Hold 1P + up, down | Zoom the map | |
| 2P | Menu | Close |
| 1P + 2P for 1.5 s, or 2P for 3 s | Leave the game | |
| Volume switch | Volume | Volume |

Leaving takes you back to the list, or to the cabinet's own menu if there is only one WAD. Leaving from the list also goes to the cabinet's own menu.

## The map

The space below the picture always shows the map. You stay in the middle and ahead is up. It shows only what you have seen, like the original automap. The floors are the game's own, seen from above; around them is dark rock.

## Build

On Linux or WSL:

```sh
sudo apt install git make gcc-arm-linux-gnueabihf libsdl2-dev
ROOTFS=/path/to/rootfs ./build.sh
```

`ROOTFS` is the unpacked root file system of your own cabinet; the programs are linked against its libraries (glibc 2.29, SDL 2.0.7). [docs/cabinet.md](docs/cabinet.md) shows how to get it. The result is in `build/usb`.

## Vertical Screen menu

The main menu has one more entry, **Vertical Screen**:

| Item | Choices |
|---|---|
| HUD | High: above the game. Mid: under the game. Low: under the map |
| Map | On, off |
| Map Floor | On: the map shows the floors as seen from above, and dark rock around them. Off: lines on black |

The settings are kept when you close the menu.

Drawing the floors takes time, so the loader has the map drawn every other frame. Run it with `DOOM_MAPHALF=0` to draw it every frame.

| On the cabinet, one run of 35 s each | Average frames/s | Worst second |
|---|---|---|
| Map Floor on (default) | 56.5 | 52 |
| Map Floor on, `DOOM_MAPHALF=0` | 55.9 | 47 |
| Map Floor off, `DOOM_MAPHALF=0` | 56.5 | 53 |

## Using only the engine

`build/prboom_libretro.so` also works in other libretro front ends for the same kind of machine. The additions are off by default:

| Core option | What it does |
|---|---|
| `prboom-two_buttons` | The layout above. 1 = B, 2 = A, 1P = SELECT, 2P = START |
| `prboom-turn_speed` | How fast the stick turns, in percent. The loader sets 150 |
| `prboom-map_panel` | The map panel. The picture grows from 320×200 to 320×340 |
| `prboom-map_half_rate` | Draws the map panel every other frame, for slow machines. The loader turns it on |

`tests/host.c` presses buttons at fixed frames and saves pictures; `tests/buttons.txt` is a script that goes through the buttons.

## License

GPL version 2 or later, see [COPYING](COPYING). PrBoom and libretro-prboom belong to their authors.

DOOM is a trademark of id Software / ZeniMax Media. This is an unofficial personal project, not affiliated with them or with Arcade1Up.
