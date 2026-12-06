#!/usr/bin/python3
"""Forward the Ubuntu window's movement key state to Champion Town over SSH."""
import sys
import subprocess

import gi
gi.require_version("Gtk", "3.0")
gi.require_version("Gdk", "3.0")
from gi.repository import Gdk, GLib, Gtk


directions = {"w": 1, "Up": 1, "s": 2, "Down": 2,
              "a": 4, "Left": 4, "d": 8, "Right": 8}
actions = {"space": b" ", "Return": b"\r", "KP_Enter": b"\r",
           "BackSpace": b"x", "Escape": b"x", "x": b"x", "k": b"k",
           "j": b"j", "z": b"z", "p": b"p"}
held = {}
game = subprocess.Popen(["ssh", "-tt", *sys.argv[1:]], stdin=subprocess.PIPE)


def send(data):
    try:
        game.stdin.write(data)
        game.stdin.flush()
    except BrokenPipeError:
        Gtk.main_quit()
        return False
    return True


def send_directions():
    if game.poll() is not None:
        Gtk.main_quit()
        return False
    mask = 0
    for direction in held.values():
        mask |= direction
    return send(bytes([0x80 | mask]))


def press(window, event):
    name = Gdk.keyval_name(event.keyval)
    key = Gdk.keyval_name(Gdk.keyval_to_lower(event.keyval))
    if key in directions:
        held[event.hardware_keycode] = directions[key]
        send_directions()
    elif name == "Q" or (key == "c" and event.state & Gdk.ModifierType.CONTROL_MASK):
        send(b"Q")
    elif key in actions:
        send(actions[key])
    return True


def release(window, event):
    if held.pop(event.hardware_keycode, None) is not None:
        send_directions()
    return True


def clear(window, event):
    held.clear()
    send_directions()
    return False


def close(window, event):
    send(b"Q")
    return True


window = Gtk.Window(title="Champion Town controls")
window.set_border_width(20)
window.add(Gtk.Label(label="Watch the board monitor and play from this window.\n"
                     "Move: WASD or arrows     Action: Space     Back: X\n"
                     "Start: Enter     Quit: Shift+Q"))
window.connect("key-press-event", press)
window.connect("key-release-event", release)
window.connect("focus-out-event", clear)
window.connect("delete-event", close)
window.show_all()
GLib.timeout_add(50, send_directions)
Gtk.main()
game.stdin.close()
sys.exit(game.wait())
