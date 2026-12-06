#!/bin/bash
# Run in Ubuntu to use the PC speakers and keyboard with the physical board.
set -eu
board=root@192.168.7.1
game=/home/root/Final_Project/champion-demo/champion_town
mode=${1:---engine}
case "$mode" in --engine|--engine-cpu) ;; *) exit 2 ;; esac
command -v aplay >/dev/null
session=$(ssh "$board" 'mktemp -d /tmp/champion-sound-XXXXXX')
case "$session" in /tmp/champion-sound-??????) ;; *) exit 1 ;; esac
pipe=$session/pcm
trap 'ssh -n "$board" "rm -f $pipe; rmdir $session" </dev/null || true' EXIT
ssh "$board" "mkfifo -m 600 $pipe"
ssh -nT "$board" "cat $pipe" | aplay -q -t raw -f S16_LE -c 1 -r 12000 --buffer-time=80000 &
run="cd $game && CHAMPION_AUDIO=pipe:$pipe exec ./champion_town $mode"
controller="$(dirname "$(realpath "$0")")/vm_controls.py"
if [[ -n ${DISPLAY:-}${WAYLAND_DISPLAY:-} && -f $controller ]] &&
    /usr/bin/python3 -c 'import gi; gi.require_version("Gtk", "3.0")' 2>/dev/null; then
    /usr/bin/python3 "$controller" "$board" "$run"
else
    ssh -t "$board" "$run"
fi
