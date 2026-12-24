#!/bin/sh
# Started at power-on by /etc/init.d/S50ui in place of the stock menu.
# If a USB stick holds menu/menu.sh, run that; afterwards, or without a
# stick, start the stock menu.
u=/tmp/usb
mkdir -p $u
i=0
while [ $i -lt 20 ]; do          # the stick can take a while to show up
 for b in /dev/sda1 /dev/sda /dev/sdb1; do
  [ -b $b ] && mount -t vfat -o noatime $b $u 2>/dev/null && i=99 && break
 done
 [ $i = 99 ] && break
 i=$((i+1)); sleep 1
done
if [ -f $u/menu/menu.sh ]; then
 sh $u/menu/menu.sh
 sync
fi
umount $u 2>/dev/null
exec /usr/bin/game
