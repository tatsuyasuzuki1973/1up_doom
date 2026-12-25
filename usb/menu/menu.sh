#!/bin/sh
# Started by the cabinet at power-on (cabinet/usb-boot.sh): DOOM and nothing
# else.  Returning from here lets the cabinet start its own menu.
M=$(cd "$(dirname "$0")" && pwd)
mkdir -p "$M/save" "$M/wad"
log=/tmp/doom.log
export SDL_VIDEODRIVER=KMSDRM
mount -o remount,noatime,flush "$(dirname "$M")" 2>/dev/null
echo 0 >/sys/module/kernel/parameters/consoleblank 2>/dev/null
fails=0
while :; do
 "$M/doomboot" "$M/prboom_libretro.so" "$M/wad" "$M/save" >$log 2>&1
 rc=$?
 echo "exit $rc" >>$log
 case $rc in
  0) fails=0;;                          # game left: back to the picker
  9) break;;                            # left from the picker: stock menu
  *) cp $log "$M/doom-log.txt"; fails=$((fails + 1)); [ $fails -ge 3 ] && break; sleep 1;;
 esac
 # with a single WAD and no demo there is no picker to go back to
 [ $rc = 0 ] && [ "$(ls "$M/wad" | grep -icE '\.(wad|lmp)$')" -le 1 ] && break
done
sync
