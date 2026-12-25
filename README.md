# 1up_doom

Play your own copy of DOOM on the **Arcade1Up PAC-MAN Partycade (model 8223)**: one stick, two buttons, a screen that stands upright, and a map that is always on below the picture.

Other Arcade1Up models can have different boards inside. Check the model number on your cabinet first.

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
| Cabinet | Arcade1Up PAC-MAN Partycade, also sold as "PAC-MAN 8-in-1 Party-Cade", **model 8223** (board GBX70-V01, Rockchip RK3032, 128 MB RAM). Other models are untested |
| Starting programs from a USB stick at power-on | Works on the real cabinet |
| DOOM and the loader | Run on the real cabinet at 384×288, started from a homemade menu: about 56 frames/s on average, on a panel that shows about 59 |
| Recorded demos | A run through all 36 levels of The Ultimate DOOM plays back correctly on a PC. **Not confirmed yet** on the cabinet |
| The standalone folder below | The previous version, at 320×200, ran on the real cabinet with four WADs, from the list into a game and out again: 56.5 frames/s on average. **Not tried yet:** starting it on a cabinet prepared with this guide, a single WAD, and going back to the cabinet's own menu |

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

With one WAD the game starts straight away. With more you choose from a list. A recorded demo (`.lmp`) in the same folder is listed too. If something fails, the reason is written to `menu/doom-log.txt`.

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

## The picture

The game is drawn at 384×288, and the panel shows every pixel at exactly twice its size, so nothing is blurred. The status bar and the text are smaller than at 320×200. Set `DOOM_RES=320` to go back to 320×200, stretched to fill the screen.

## Recorded demos

Put a demo into `menu/wad`, next to the WAD it was recorded with. The name can have at most 8 letters before `.lmp`. It plays over and over until you leave with 1P + 2P. If the demo names its WAD at the end of the file, that WAD is used. **No demos are included.**

Old demos only play back correctly if the monsters behave as in the original game. The patch corrects three slips in the engine that also change normal play: pistol zombies fired too often, imps and other monsters that can claw sometimes held their fire at close range, and revenants fired too rarely from afar. The revenant correction has not been checked against a DOOM II demo.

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

The loader has the map drawn every other frame. Run it with `DOOM_MAPHALF=0` to draw it every frame; at 384×288 that made no clear difference in speed.

| On the cabinet, one run of 35 s each | Average frames/s | Worst second |
|---|---|---|
| 384×288 (default) | 56.2 | 52 |
| 384×288, `DOOM_MAPHALF=0` | 56.2 | 53 |
| 320×200 (`DOOM_RES=320`), `DOOM_MAPHALF=0` | 56.7 | 54 |

These were measured just before demo playback and the monster corrections were added.

## Using only the engine

`build/prboom_libretro.so` also works in other libretro front ends for the same kind of machine. The additions are off by default:

| Core option | What it does |
|---|---|
| `prboom-two_buttons` | The layout above. 1 = B, 2 = A, 1P = SELECT, 2P = START |
| `prboom-turn_speed` | How fast the stick turns, in percent. The loader sets 150 |
| `prboom-map_panel` | The map panel. The picture grows from 320×200 to 320×340, or from 384×288 to 384×490 |
| `prboom-resolution` | Has one more size, `384x288`. The loader sets it |
| `prboom-profile` | Prints on leaving where the time of a frame went |
| `prboom-map_half_rate` | Draws the map panel every other frame, for slow machines. The loader turns it on |

`tests/host.c` presses buttons at fixed frames and saves pictures; `tests/buttons.txt` is a script that goes through the buttons.

## License

GPL version 2 or later, see [COPYING](COPYING). PrBoom and libretro-prboom belong to their authors.

DOOM is a trademark of id Software / ZeniMax Media. This is an unofficial personal project, not affiliated with them or with Arcade1Up.
