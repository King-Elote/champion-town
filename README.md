# Champion Town

An original top-down sports adventure for the DE10-Nano. Walk around a small
town, step into each sports building, and win its minigame to earn a trophy.
Collect all four trophies to fill the Hall of Champions.

## FPGA acceleration (ENEB 454 final project)

**One application, two ways.** The town is drawn either

* **CPU-only** (`--engine-cpu`): the ARM renders all 320x240 pixels in
  software into an ordinary cached RAM frame, then copies the 76.8 KB frame
  to the FPGA, which only scans it out to HDMI; or
* **FPGA-accelerated** (`--engine`, the default): our Verilog engine
  (`fpga/rtl/video_engine.v`) draws the scrolling 64x64 tile map and the
  16x16 sprites itself, one line ahead of the HDMI beam. Per frame the ARM only
  writes 2 scroll registers and 4 sprite words over the HPS-to-FPGA bridge.
  Tiles, sprite patterns and the map are uploaded once at startup (setup,
  outside the timer). HUD and dialog text are an overlay re-sent only when
  they change.
* **All four minigames on the FPGA too**: the same engine,
  same bitstream. When the game starts, the ARM draws the static pitch, stands
  and goal once (6 variants: cheering stands and the flashing post), cuts them
  into tiles and uploads them with one 20x15 map per variant. The referee,
  keeper, ball, shooter and aim marks are drawn once per pose and cut into
  16x16 sprite patterns, cached in the engine's 64 pattern slots. Per frame the
  ARM writes only the sprite words (about 20), plus 75 map words when the
  background variant changes and the overlay when the scoreboard or text
  changes. `soccer.c` draws the CPU frame from exactly the same three layers, so
  both versions make the same picture. Hoops (gym = tiles; shooter, ball, aim
  dots and the power meter = sprites) and tennis (court = tiles; players, swing,
  ball and shadow = sprites) work the same way. The 100 m dash scrolls: its
  3,600 px track is cut into 225 tile columns (154 unique tiles), and the ARM
  streams each column into the engine's 64-column map as it comes into view
  (15 map words) while the scroll register follows the camera. Its runners,
  HUD digits and speed bar are sprites. The engine has one scroll register
  per frame, so the crowd now scrolls with the track (it used to scroll at a
  third of the speed) and repeats every 160 px.

Both versions run on the same hot-swapped FPGA image, so the comparison is
fair. The metric is **ARM time per frame** (and the frame rate it allows).
The display itself is locked to 60 Hz in both versions.

**Correctness first.** `--engine-bench` (and `--check` on a PC) render the same
walk frames both ways. The CPU frame from `world_draw()` is compared pixel by pixel with
the frame that a bit-exact C model of the RTL builds from exactly the data
the driver gave the engine. The engine's RAMs are write-only, so this is how
we can read the picture back. On the board it also reads the engine's own
`SPR_DRAWN` counter, which counts the sprite lines the hardware really drew,
and checks it against the model. It prints `MATCH` or `MISMATCH`. It then does
the same for each FPGA minigame: a scripted game (the same key presses every
run; for soccer this covers aiming, the shot clock running out, early fouls,
dives, saves and the cheering stands) is played for 1,000 frames on each
difficulty, and every frame is compared. A timing table per game follows the
town table.

**Measuring.** The same `clock_gettime(CLOCK_MONOTONIC)` timer is used for both
versions, built with `-O2`. Each version runs 5 times and the median is
reported, at 1, 2 and 4 people on screen. Inside the timer: all ARM work for
one frame. For CPU-only that means software render plus frame copy, and the
two are shown separately. For FPGA it means register and sprite writes. Outside the timer: bitstream load,
tile/sprite upload, and the vsync wait. The CPU version renders into normal
cached memory, which is its fastest layout. Only the final copy goes to the
FPGA's uncached bridge window, because the hardware needs the frame there.

**Results (board, median of 5).** CPU-only needs 4.89 to 4.92 ms of ARM time
per frame. The FPGA version needs 0.150 ms. That is a **32.7x** speedup at 1, 2 and
4 people. In the CPU-only version, 4.3 ms of the 4.9 ms goes to copying the
76.8 KB frame through the HPS-to-FPGA bridge, and the software render takes
only 0.57 to 0.60 ms. The FPGA version wins because it avoids both: it sends 6
words per frame instead of 19,200. The FPGA's worst line takes 792 of the
3,200 clocks it has, so the hardware has about 4x headroom. More people add
CPU render time (0.565 to 0.602 ms) but no FPGA time, because sprites cost the
hardware nothing extra per frame.

**Minigame results (board, median of 5, MEDIUM, same scripted play for both
versions).** Every game MATCHes on every difficulty: 1,000/1,000 frames
identical, and the hardware sprite-line counts match the model (20/20 checks).

| game   | CPU-only ms/frame (render + copy) | FPGA ms/frame | speedup | CPU-only FPS* |
|--------|-----------------------------------|---------------|---------|---------------|
| soccer | 4.7772 (0.436 + 4.341)            | 0.0179        | 267.5x  | 209           |
| hoops  | 4.4791 (0.161 + 4.318)            | 0.3545        | 12.6x   | 223           |
| tennis | 4.4968 (0.181 + 4.316)            | 0.0407        | 110.6x  | 222           |
| dash   | 4.4826 (0.161 + 4.321)            | 0.0897        | 50.0x   | 223           |

As in the town, about 4.3 ms of the CPU-only time is the 76.8 KB frame copy
through the bridge. The FPGA versions send only sprite words, map columns
(dash) and, when its text changes, the overlay. The overlay explains the spread:
soccer's text rarely changes, but in hoops the "ANGLE" readout changes while
UP/DOWN is held, so the overlay is re-sent on many frames. The dash re-sends 15
map words per new tile column. The worst minigame line takes 1,224 of the 3,200
clocks available. (An earlier soccer-only run with 2,000 frames per difficulty
gave the same picture: MATCH, 265x.)

**Live metric.** While playing, the top of the town screen (or the bottom of a
minigame) shows `FPGA 60 FPS  ARM 0.03 MS` or `ARM 60 FPS  ARM 9.80 MS`: frames shown in the last
second and the ARM's average work per frame. The terminal prints the same
numbers every 5 seconds. At startup the terminal says which renderer is active.

### Rebuild and run from the zip (Ubuntu 22.04 VM from tutorial 1)

Requirements: tutorial 1's VM with Quartus Prime Lite 22.1std (Cyclone V),
its `PATH` set up as in tutorial 1, and SSH to the board at `root@192.168.7.1`
over USB. Extra packages:

```bash
sudo apt install device-tree-compiler gcc make python3-gi gir1.2-gtk-3.0 alsa-utils
```

1. Unpack and enter the project:
   ```bash
   unzip champion-town.zip -d ~/champion-town && cd ~/champion-town
   ```
2. Optional PC check of the C code (no board needed). It should end with `Result : MATCH`:
   ```bash
   make && ./champion_town --check
   ```
3. Build the bitstream and the overlay (about 15 to 30 minutes):
   ```bash
   (cd fpga/quartus && bash ../build_game.sh ..)
   cp fpga/quartus/output_files/champion_town.rbf fpga/quartus/output_files/champion_town.dtbo fpga/demo/
   ```
   This adds `fpga/ip/video_engine_hw.tcl` and the Verilog to the Platform Designer system (`fpga/add_engine.tcl`), generates it, compiles
   `DE10_NANO_SoC_GHRD.qpf`, converts the `.sof` to `champion_town.rbf`, and
   compiles `fpga/champion_town.dts` into `champion_town.dtbo`. The repository
   already ships a compiled copy of both in `fpga/demo/`, so you can skip this step.
4. Copy everything to the board and build the C program there (gcc 4.6, `-O2`):
   ```bash
   board=root@192.168.7.1
   demo=/home/root/Final_Project/champion-demo
   ssh "$board" "mkdir -p '$demo/champion_town'"
   scp -r src Makefile "$board:$demo/champion_town/"
   scp fpga/demo/* "$board:$demo/"
   ssh "$board" "cd '$demo/champion_town' && make -B"
   ```
5. Hot swap the FPGA image while Linux keeps running:
   ```bash
   ssh "$board" "cd '$demo' && sh apply.sh"
   ```
   Expected: `Game overlay applied` and `TILE ID verified; frame counter advanced by 15`
   (or a similar number of frames).
6. Correctness and speedup, both versions:
   ```bash
   ssh "$board" "cd '$demo/champion_town' && ./champion_town --engine-bench"
   ```
   Measured on our DE10-Nano (Dec 7, 2026, 600 frames per walk):
   ```
   Correctness, 1 person: CPU frame vs FPGA frame MATCH (24/24 frames identical); hardware sprite lines MATCH (24/24)
   Correctness, 2 people: CPU frame vs FPGA frame MATCH (24/24 frames identical); hardware sprite lines MATCH (24/24)
   Correctness, 4 people: CPU frame vs FPGA frame MATCH (24/24 frames identical); hardware sprite lines MATCH (24/24)

   people       CPU ms/frame  (render+copy)    FPGA ms/frame    speedup  CPU FPS*
   1                  4.8923  0.565+4.327              0.1496     32.7x      204
   2                  4.8969  0.578+4.319              0.1499     32.7x      204
   4                  4.9166  0.602+4.315              0.1504     32.7x      203
   FPGA worst line render: 792 of 3200 clocks available
   Result : MATCH
   ```
   Your numbers should land within a few percent of these.

7. Play both versions, one after the other, with the live counter on screen:
   ```bash
   bash play_from_vm.sh               # FPGA-accelerated
   bash play_from_vm.sh --engine-cpu  # CPU-only
   ```
   Click **Champion Town controls**, press **Enter**, walk around town, and
   watch the counter. Shift+Q quits. On quit, the terminal prints how many frames the FPGA drew.

After a board power cycle, repeat step 5 before playing.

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
