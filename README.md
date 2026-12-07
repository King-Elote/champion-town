# Champion Town

An original top-down sports adventure for the DE10-Nano. Walk around a small
town, step into each sports building, and win its minigame to earn a trophy.
Collect all four trophies to fill the Hall of Champions.

## Run the board demo

Use the course DE10-Nano Xfce hot-swap SD image, a board monitor on HDMI, and an Ubuntu VM with the board's USB OTG network device attached. The commands below run in Ubuntu. They assume SSH access to `root@192.168.7.1`, GCC and Make on the board, and Python 3, GTK 3 (PyGObject) and `aplay` in the VM.

```bash
git clone https://github.com/achong2318/champion-town.git
cd champion-town
board=root@192.168.7.1
demo=/home/root/Final_Project/champion-demo
ssh "$board" "mkdir -p '$demo/champion_town'"
scp -r src Makefile "$board:$demo/champion_town/"
scp fpga/demo/* "$board:$demo/"
ssh "$board" "cd '$demo/champion_town' && make -B"
ssh "$board" "cd '$demo' && sh apply.sh"
bash play_from_vm.sh
```

Click **Champion Town controls** in Ubuntu, press **Enter**, and watch the board monitor. WASD and the arrow keys support held movement. Space performs an action, X goes back, and Shift+Q quits. Audio plays through Ubuntu. For the CPU-rendered version, run `bash play_from_vm.sh --engine-cpu`. Both modes use the supplied game FPGA image for display. After a board power cycle, run the `apply.sh` command again before starting the game.

To try a game-code edit, quit the game, repeat the source copy and Make commands, then relaunch. For FPGA design edits, use the Quartus Prime Lite 22.1 toolchain with Cyclone V support and `dtc`. From the repository root run `(cd fpga/quartus && bash ../build_game.sh ..)`. This stages the custom IP, generates the Platform Designer system, and builds the RBF and DTBO in `fpga/quartus/output_files/`. The ready-to-load files in `fpga/demo/` are the compiled demo hardware.

## Sports

| Building | Minigame | How to win |
|---|---|---|
| Kickoff Stadium (green roof) | Penalty shootout. Shoot only after the referee's whistle, before the shot clock runs out. On defence, dive LEFT/RIGHT (or jump UP) as the shooter kicks | Lead after 5 paired rounds or sudden death |
| Hoops Gym (orange roof) | Free shooting: pick angle, time the power meter. Over the backboard is out | Make 4/5/6/7 of 10 (by difficulty) |
| Racket Club (blue roof) | LEFT/RIGHT to move, UP to run to the net, DOWN to back off. Tap Z or Space to return. Hit before the bounce for a volley; harder pros lob net rushers | First to 5 points |
| Sprint Arena (red roof) | 100 m dash: alternate LEFT/RIGHT as fast as you can. False starts cost time on Hard/Pro | Finish 1st |

### Difficulty

Each level changes how the game plays, not just a speed number. The intro
screen shows a one-line summary of the selected level.

| | Easy | Medium | Hard | Pro |
|---|---|---|---|---|
| Penalties | slow aim, no shot clock, early presses ignored, shooter's target shown | 8 s shot clock, early shot = retake, target shown at the kick | 5 s clock, early shot = kick lost, no target, keeper guesses better | 3.5 s clock, fastest shots, shooter switches sides if you dive early |
| Hoops | need 4, close spots, full arc preview | need 5, mid range, short aim line | need 6, long shots, faster meter | need 7, deep shots, no guide |
| Tennis | big racket, long swing window, slow pro, no lobs | pro sometimes aims away, occasional lobs | small racket, fast pro, aims away often | tiny timing window, pro always aims away and lobs net rushers |
| Sprint | rivals need ~6.5 taps/s to beat | ~7.5 taps/s | ~9 taps/s, false starts freeze you | ~10 taps/s, harsh stumbles |

## Hall of Fame

Walk north through the central Hall of Fame doors, or face the doors and press Z or Space. The gallery displays four sport statues and plays its own victory fanfare. Browse Easy,
Medium, Hard, and Pro with Left/Right. Press Z or X to return to town.
Penalties and tennis rank completed matches by goal or point margin, then
by points scored. Basketball ranks baskets made, with fewer attempts breaking
ties. Sprint keeps the fastest finished 100 m time. Quitting a match early
does not set a record. Earned trophies are saved across difficulties.
Both renderers use the same save file, `$HOME/.champion-town-records`.
On the board, run both modes under the same Linux account to share records.

## Original pixel-buffer hardware and approach

Built on what the midterm already proved works: Linux on the HPS with the
**DE10-Nano Computer** FPGA system (loaded at boot), which drives HDMI from a
320x240, 8-bit RGB332, double-buffered pixel buffer.

* `src/hw.c` maps the pixel DMA controller (`0xFF203020`), both pixel buffers
  (`0xC8000000` / `0xC8020000`, 512-byte row stride) and the character buffer
  through `/dev/mem`, renders each frame in RAM and copies it to the back
  buffer, then swaps on vsync. No kernel module is needed. Runs at ~59 fps.
* `src/input.c` reads a **USB keyboard on the board's OTG port** through Linux
  evdev (`/dev/input/eventN`), grabs it so keys don't reach a login console,
  and rescans every 1.5 s so the keyboard can be plugged in while the game
  runs. The serial console also works as a keyboard for testing.
* `src/gfx.c` has the drawing primitives, a 5x7 font, and the character sprites.
* `src/world.c` is the overworld; `soccer.c`, `hoops.c`, `tennis.c`, `dash.c` are
  the minigames; `main.c` runs the title screen, transitions and 60 Hz loop.

On each minigame intro, select Easy, Medium, Hard, or Pro with Left/Right. The setting starts at Medium and carries over between events during the session.

## Controls

| Key | Action |
|---|---|
| Arrows or WASD | Move / aim |
| Z, Space or J | Talk, confirm, shoot |
| Enter | Confirm / start |
| X, Esc or Backspace | Back / leave a minigame; hold while walking to run |
| P or F12 | Save a screenshot to `/tmp/shot_NNN.ppm` |
| F10 or Ctrl+C | Quit |

## Original pixel-buffer build over serial

From Windows, with the board on COM17 (no network needed):

```powershell
.\deploy.ps1 -Port COM17
```

This uploads the sources over the serial console as base64, unpacks them in
`/home/root/Final_Project` and runs `make` on the board.

Then on the board (serial console, as root):

```sh
cd /home/root/Final_Project
./champion_town            # full game
./champion_town --game 2   # jump straight to a minigame (0-3), handy for demos
```

## Original version tested on the board

Built with the board's gcc 4.6.3 (no warnings), and run over COM17: the title
screen, overworld, and all four minigames render on the pixel buffer at
~59 fps, verified with in-game screenshots. Gameplay was driven through the
serial console. The USB keyboard path has not been exercised yet because no
keyboard was attached to the board during testing.

### Sound
Both rendering modes use the same 12 kHz mixer. Each place has its own
music loop (town, Hall of Fame, and one per sport) built from a small step
sequencer with lead, bass and drums. Effects include a referee whistle and
foul double blast, kicks, keeper dives and glove catches, posts, crowd cheers
and groans, racket swings, hits and bounces, rim clangs and net swishes,
countdown beeps and a starter's pistol, footsteps, and win/lose jingles. Linux uses the default ALSA output. Set CHAMPION_AUDIO to an
ALSA PCM name to select a different device, or to off for silent play.
With a bitstream known to contain the course Audio Core at 0xFF203040
and its physical output connected, use CHAMPION_AUDIO=lab-fifo.
To hear the mix independently of video, run
`./champion_town --audio-preview > preview.wav` and play the WAV.
