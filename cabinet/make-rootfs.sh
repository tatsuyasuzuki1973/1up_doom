#!/bin/bash
# Turn a dump of your own cabinet (model 8223) into a root file system that
# starts menu/menu.sh from a USB stick.  Nothing is written to the cabinet.
#   sudo ./make-rootfs.sh dump.img OUTDIR
# dump.img: the first 32 MiB of the flash (65536 sectors from LBA 0).
# Needs squashfs-tools.  Run as root so owners and device nodes survive.
set -e
here=$(cd "$(dirname "$0")" && pwd)
dump=${1:?dump.img}; out=${2:?output directory}
START=11264; SECTORS=49152       # the rootfs partition
[ "$(id -u)" = 0 ] || { echo "run as root"; exit 1; }
[ "$(stat -c %s "$dump")" -ge $(((START + SECTORS) * 512)) ] || { echo "the dump is too short"; exit 1; }
[ "$(dd if="$dump" bs=512 skip=$START count=1 status=none | head -c 4)" = hsqs ] || { echo "no root file system at LBA $START: not this model?"; exit 1; }
mkdir -p "$out"; w=$(mktemp -d); trap 'rm -rf "$w"' EXIT
dd if="$dump" of="$w/stock.img" bs=512 skip=$START count=$SECTORS status=none
unsquashfs -no-progress -d "$w/root" "$w/stock.img" >/dev/null
ui=$w/root/etc/init.d/S50ui
[ "$(grep -c '/usr/bin/game &' "$ui")" = 1 ] || { echo "S50ui is not the stock one"; exit 1; }
sed -i 's#/usr/bin/game &#/usr/bin/usb-boot.sh \&#' "$ui"
sed 's/\r$//' "$here/usb-boot.sh" >"$w/root/usr/bin/usb-boot.sh"
chown 0:0 "$w/root/usr/bin/usb-boot.sh"; chmod 755 "$w/root/usr/bin/usb-boot.sh"
mksquashfs "$w/root" "$w/new.img" -noappend -no-progress -comp gzip -b 131072 >/dev/null

# both images get the same length, in whole 128 KiB flash blocks
used() { od -An -tu8 -j40 -N8 "$1" | tr -d ' '; }
a=$(used "$w/stock.img"); b=$(used "$w/new.img"); [ "$a" -gt "$b" ] || a=$b
n=$(((a + 131071) / 131072 * 256))
[ $n -le $SECTORS ] || { echo "the new root file system does not fit"; exit 1; }
head -c $((n * 512)) "$w/stock.img" >"$out/rootfs-stock.img"
cp "$w/new.img" "$out/rootfs-usb.img"; truncate -s $((n * 512)) "$out/rootfs-usb.img"
echo "LBA $START, $n sectors"
(cd "$out" && sha256sum rootfs-stock.img rootfs-usb.img)
