#!/bin/sh
# Run on the course Xfce image as root; project firmware is in this directory.
set -eu
overlays=/sys/kernel/config/device-tree/overlays
fw=/lib/firmware
manager=/sys/class/fpga_manager/fpga0/state
die() { echo "$*" >&2; exit 1; }
test "$(cat "$manager")" = operating || die "FPGA manager is not operating"
set -- "$overlays"/*
test "$#" = 1 && test -d "$1" || die "Expected one active overlay"
old=$1
test "$(cat "$old/status")" = applied || die "Active overlay is not applied"
case "${old##*/}" in
    de10-nano.dtbo|array_sum|champion_town) ;;
    *) die "Unrecognized active overlay: $old" ;;
esac
echo "Current overlay: $old"
oldpath=$(cat "$old/path")
test -r "$fw/$oldpath" || die "Cannot locate previous overlay $oldpath for recovery"
test -s champion_town.rbf && test -s champion_town.dtbo
test -x /home/root/fpga_irqs_off || gcc -O2 -Wall -o fpga_irqs_off fpga_irqs_off.c
mask=/home/root/fpga_irqs_off
test -x "$mask" || mask=./fpga_irqs_off
new=$overlays/champion_town
if [ "$old" != "$new" ]; then
    cp champion_town.rbf champion_town.dtbo "$fw/"
    if [ "${old##*/}" = de10-nano.dtbo ]; then
        systemctl stop de10-nano-xfce-init.service de10-nano-fpga-leds.service de10-nano-fftsw-init.service
        if grep -q '^fft_driver ' /proc/modules; then rmmod fft_driver; fi
        for item in leds-gpio:leds gpio-keys:keys; do
            driver=/sys/bus/platform/drivers/${item%:*}
            device=soc:base-fpga-region:${item#*:}
            if [ -e "$driver/$device" ]; then echo "$device" > "$driver/unbind"; fi
        done
    fi
    rmdir "$old"
    if "$mask" && mkdir "$new" && echo champion_town.dtbo > "$new/path" && [ "$(cat "$new/status")" = applied ]; then
        echo "Game overlay applied"
    else
        echo "Game swap failed; attempting to restore $oldpath" >&2
        if [ -d "$new" ]; then rmdir "$new"; fi
        "$mask"
        mkdir "$old"
        echo "$oldpath" > "$old/path"
        exit 1
    fi
fi
test "$(cat "$manager")" = operating
python - <<'PY'
import os,mmap,struct,time
fd=os.open('/dev/mem',os.O_RDWR|os.O_SYNC)
try:
    m=mmap.mmap(fd,4096,mmap.MAP_SHARED,mmap.PROT_READ,offset=0xc4036000)
    def reg(i):return struct.unpack_from('<I',m,4*i)[0]
    ident=reg(8)
    assert ident==0x54494c45, 'Unexpected video ID 0x%x'%ident
    start=reg(4);time.sleep(.25);end=reg(4)
    assert end!=start, 'Video frame counter stopped'
    print('TILE ID verified; frame counter advanced by %d'%((end-start)&0xffffffff))
    m.close()
finally:os.close(fd)
PY
