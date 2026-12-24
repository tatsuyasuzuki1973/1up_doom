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
ls -l "$W/prboom_libretro.so"
arm-linux-gnueabihf-readelf -V "$W/prboom_libretro.so" | grep -o 'GLIBC_[0-9.]*' | sort -uV | tail -3
arm-linux-gnueabihf-readelf -d "$W/prboom_libretro.so" | grep NEEDED
