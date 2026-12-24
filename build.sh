#!/bin/bash
# Build prboom_libretro.so for the cabinet (Linux or WSL).
#   ROOTFS=/path/to/rootfs ./build.sh
set -e
here=$(cd "$(dirname "$0")" && pwd)
: "${ROOTFS:?set ROOTFS to the unpacked root file system of the cabinet}"
export ROOTFS
COMMIT=da07ec6b27b9bce52d19ae2abb185336180da5e3
W=${WORK:-$here/build}; mkdir -p "$W"
[ -d "$W/src/.git" ] || git clone -q "${ENGINE:-https://github.com/libretro/libretro-prboom.git}" "$W/src"
cd "$W/src"
git -c advice.detachedHead=false checkout -q -f $COMMIT
for p in "$here"/patches/*.patch; do git apply "$p"; done
cp "$here/tools/device-cc" "$here/tools/glibc229.c" "$W/"; chmod +x "$W/device-cc"
make -j${JOBS:-1} platform=unix CC="$W/device-cc" HAVE_HW_RENDER=0 HAVE_HW_GL=0 HAVE_HW_VULKAN=0 HAVE_NEON=1 >"$W/build.log" 2>&1 || { tail -30 "$W/build.log"; exit 1; }
arm-linux-gnueabihf-strip -o "$W/prboom_libretro.so" prboom_libretro.so

# the standalone loader
L="$ROOTFS/lib"
arm-linux-gnueabihf-gcc -O2 -Wall -U_TIME_BITS -U_FILE_OFFSET_BITS -marm -mcpu=cortex-a7 -mfpu=neon-vfpv4 -mfloat-abi=hard \
  $LOADER_FLAGS -fno-stack-protector -fno-pie -no-pie -nostartfiles -nodefaultlibs -DSDL_DISABLE_IMMINTRIN_H -DSDL_DISABLE_MMINTRIN_H -DSDL_DISABLE_XMMINTRIN_H -DSDL_DISABLE_EMMINTRIN_H -DSDL_DISABLE_PMMINTRIN_H -Ilibretro/libretro-common/include ${SDL_CFLAGS:--idirafter /usr/include -idirafter /usr/include/x86_64-linux-gnu} \
  -o "$W/doomboot" "$here/loader/start.S" "$here/loader/doomboot.c" "$here/tools/glibc229.c" \
  -Wl,--as-needed -Wl,-rpath-link="$L:$ROOTFS/usr/lib" -Wl,--allow-shlib-undefined \
  "$L/libc.so.6" "$L/libdl.so.2" "$ROOTFS/usr/lib/libSDL2-2.0.so.0" -lgcc
arm-linux-gnueabihf-strip "$W/doomboot"

# what goes on the USB stick
rm -rf "$W/usb"; mkdir -p "$W/usb/menu/wad" "$W/usb/menu/save"
cp "$here/usb/menu/menu.sh" "$W/doomboot" "$W/prboom_libretro.so" "$W/usb/menu/"
for f in doomboot prboom_libretro.so; do
  new=$(arm-linux-gnueabihf-readelf -V "$W/$f" | grep -o 'GLIBC_2\.[0-9]*' | sort -uV | tail -1)
  echo "$f: $(stat -c %s "$W/$f") bytes, needs up to $new"
done
echo "copy $W/usb/menu to the root of a FAT32 USB stick, then add your WADs to menu/wad"
