# From the closed box to a running game

These are notes from one Arcade1Up PAC-MAN Partycade, **model 8223**. The goal is a cabinet that starts `menu/menu.sh` from a USB stick when you switch it on, and its own menu when there is no stick.

> **This rewrites part of the cabinet's internal flash. It can leave the cabinet dead, and it is at your own risk.** Make the backup first and keep it. Do not use these addresses on another model.

## The hardware

| | |
|---|---|
| Board | GBX70-V01 (2020_04_18), in the metal box inside the cabinet |
| Chip | Rockchip RK3032: 2 × Cortex-A7, Mali-400, 128 MB RAM |
| Flash | Winbond W25N01GV, SPI NAND, 128 MB |
| Screen | 1024×768, mounted on its side |
| System | Linux 4.4.194, glibc 2.29, SDL 2.0.7 with KMSDRM |
| Buttons | input device `uart-keys` |

![The board in its open box, with the rear switch on the left](img/02-box-open.jpg)

The board has a DC jack, the ribbon cable from the stick and buttons, the two-wire cable of the rear power switch, and **one micro-USB port next to the DC jack**. That port does both jobs: it connects to a PC for writing, and it takes the USB stick for playing. Not at the same time.

Flash layout, in 512-byte sectors (LBA):

| Name | First | Last |
|---|---:|---:|
| IDBlock | 64 | 959 |
| uboot | 1024 | 2047 |
| boot | 2048 | 11263 |
| rootfs (SquashFS) | 11264 | 60415 |
| data | 60416 | 220638 |

## What you need

- a USB cable from the PC to micro-USB that carries data, not a charging cable
- a micro-USB OTG adapter and a FAT32 USB stick. If you add a hub or a network adapter, use one with its own power supply
- a Windows PC with Rockchip's USB driver and `upgrade_tool` (2.46 was used here)
- a USB loader for the RK3032, a file that the tool sends to the cabinet's memory. The one used here came with Arcade1Up's own updater for model 8274. Reading also worked with a loader built from `RK3032MINIALL_SLC.ini` in Rockchip's [rkbin](https://github.com/rockchip-linux/rkbin). Only the loader can be shared between models. **Never write the 8274 update itself to an 8223**
- Linux or WSL with `squashfs-tools`

## 1. Connect the PC

1. Unplug the DC power.
2. Set the rear switch to OFF.
3. Connect the PC straight to the micro-USB port, **without the OTG adapter**. With the adapter in between, the cabinet does not show up.

<img src="img/04-rear-switch.jpg" width="380" alt="The rear switch"> <img src="img/06-pc-cable.jpg" width="440" alt="The PC cable next to the DC plug">

The screen stays dark. Windows shows a device with `VID_2207&PID_301A`. Check it, then load the USB loader:

```
upgrade_tool LD
upgrade_tool DB loader.bin
```

`LD` should list exactly one device.

## 2. Back up

```
upgrade_tool RL 0 65536 dump1.img
upgrade_tool RL 0 65536 dump2.img
```

Compare the SHA-256 of the two files; they must match. Keep a copy somewhere else.

**Only the first 32 MiB (65536 sectors) can be read this way.** Beyond that the loader returns `0xCC` instead of data and still reports success, so a longer dump looks complete and is not. The root file system lies fully inside the readable part. Most of `data`, which holds the high scores, does not.

## 3. Make the new root file system

On Linux or WSL:

```sh
sudo cabinet/make-rootfs.sh dump1.img out
```

It changes two things and nothing else:

- in `/etc/init.d/S50ui`, `/usr/bin/game` becomes `/usr/bin/usb-boot.sh`
- it adds [`/usr/bin/usb-boot.sh`](../cabinet/usb-boot.sh), which waits up to 20 seconds for a stick, runs `menu/menu.sh`, and then starts the stock menu

The cabinet here runs a version of this script with extra logging. The simplified one in this repository has been checked on a PC, but its image has not been written to a cabinet yet.

You get two files of the same length: `rootfs-usb.img`, and `rootfs-stock.img` to go back. The script prints their length in sectors.

For building, unpack the stock one and use it as `ROOTFS`:

```sh
sudo unsquashfs -d rootfs out/rootfs-stock.img
```

## 4. Write it

```
upgrade_tool WL 11264 rootfs-usb.img
upgrade_tool RL 11264 SECTORS check.img
```

`SECTORS` is the number the script printed. The SHA-256 of `check.img` must equal that of `rootfs-usb.img`. **Do not switch the cabinet on until it does.** If it does not, write `rootfs-stock.img` the same way and check that.

## 5. Start from the stick

1. Unplug the PC.
2. Plug the USB stick into the micro-USB port through the OTG adapter.
3. Connect the DC power and set the rear switch to ON.

DOOM starts, or the list of your WADs. Without a stick, the stock menu appears after about 20 seconds.

Before pulling out the stick, leave the game first, so that saved games are written.

## If it does not start

| What you see | What to do |
|---|---|
| The stock menu after 20 seconds | The stick was not found. Use FAT32, check that `menu/menu.sh` is at the root, try another stick or adapter |
| The stock menu after a few seconds | The loader gave up. Read `menu/doom-log.txt` on the stick |
| "PUT YOUR WAD FILES IN THE WAD FOLDER" | There is no `.wad` file in `menu/wad` |
| Dark screen | Connect the PC as in step 1 and write `rootfs-stock.img` |

### When the PC cannot see it either

This happened here once, after changing the device tree in the `boot` partition. U-Boot checks a SHA-1 of the device tree that is stored in the resource image inside `boot`. If you change the tree without updating that hash, U-Boot stops with a dark screen. The steps above never touch `boot`; leave it alone.

What brought the cabinet back needs a steady hand and is the last resort:

1. Take the board out and remove the metal shield on its front. It is held by clips and glue.
2. Find the flash chip, the Winbond next to the Rockchip. Pin 1 has a dot. Pin 6 is the clock.
3. With no DC power, hold **pin 6** to ground and connect the PC to micro-USB. **Pin 8 is 3.3 V: never let it touch ground.**
4. U-Boot no longer finds the flash and offers USB instead. Take the wire off pin 6.
5. `upgrade_tool RD 3` switches to Maskrom mode. Then `DB loader.bin`, and write back the damaged part from your backup. For `boot` that is 9216 sectors from LBA 2048.

[jdistler/the-yard](https://github.com/jdistler/the-yard) documents a related RK3032 board in depth and explained the hash problem.

## Writing your own `menu.sh`

`menu/menu.sh` runs as root and may start any program. When it returns, the stock menu starts. Things worth knowing:

- set `SDL_VIDEODRIVER=KMSDRM`; the screen is 1024×768 and has to be drawn rotated by 270°
- programs built against a glibc newer than 2.29 do not start; see `tools/device-cc` and `loader/start.S`
- button codes: stick `KEY_UP` `KEY_DOWN` `KEY_LEFT` `KEY_RIGHT`, 1 = `0x130`, 2 = `0x131`, 1P = `0x136`, 2P = `0x137`, volume = `KEY_VOLUMEUP` `KEY_VOLUMEDOWN`
- after a restart without cutting the power, the buttons may stop answering. Switch off and on instead
