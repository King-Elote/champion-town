#!/bin/sh
# Load an FPGA image from Linux on the DE10-Nano and enable the HPS-FPGA
# bridges. Usage:  sh load_fpga.sh champion_town.rbf
# If your SD card's FPGA tutorial uses a different command, use that instead;
# the only requirement is that the HPS-to-FPGA bridge is enabled afterwards.
RBF=${1:-champion_town.rbf}
[ -f "$RBF" ] || { echo "missing $RBF"; exit 1; }

for b in /sys/class/fpga-bridge/*/enable; do [ -e "$b" ] && echo 0 > "$b"; done
if [ -e /dev/fpga0 ]; then
    dd if="$RBF" of=/dev/fpga0 bs=1M && echo "FPGA programmed via /dev/fpga0"
elif [ -d /sys/class/fpga_manager/fpga0 ]; then
    mkdir -p /lib/firmware && cp "$RBF" /lib/firmware/
    echo "$(basename "$RBF")" > /sys/class/fpga_manager/fpga0/firmware && echo "FPGA programmed via fpga_manager"
else
    echo "No FPGA manager found; use the method from your FPGA tutorial."; exit 1
fi
for b in /sys/class/fpga-bridge/*/enable; do [ -e "$b" ] && echo 1 > "$b"; done
cat /sys/class/fpga-bridge/*/enable 2>/dev/null
