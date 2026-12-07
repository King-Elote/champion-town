> Historical design notes from before the Quartus build. For the current board-tested image, keyboard, audio and launch commands, see [README.md](README.md).

# Champion Town: handoff guide (ARM vs FPGA speedup)

**Project goal:** show a noticeable speedup from moving the game's graphics
from the ARM CPU into custom FPGA hardware on the DE10-Nano.

## Where things stand

| Piece | State |
|---|---|
| Game (ARM only), `src/` | **Done and tested on the board.** About 59 fps on the DE10-Nano Computer FPGA image (old SD card). |
| FPGA video engine, `fpga/rtl/` | **Written and tested in simulation only** (Vivado xsim). It has not been through Quartus yet. |
| ARM driver for the engine, `src/engine.c` | Written and compile-checked on a PC, **not run on the board yet**. |
| Benchmark, `./champion_town --engine-bench` | Written, **not run yet**. It prints the comparison table. |
| Quartus build | **Your part.** Steps below. |

Simulation results are in `fpga/sim/results/`. They show a frame rendered
in FPGA mode (scrolling tile map, sprites with transparency, flipping and
edge clipping, HUD overlay) and in ARM mode. They also show the I2C writes
that set up the HDMI chip. The worst line takes 792 clocks to render, out of
a budget of 3,200.

## How the comparison works

Both modes run on **the same FPGA image**, so the test is fair:

* **ARM mode:** the ARM draws every pixel of the town in software and copies
  the whole 320x240 frame (76.8 KB) to the FPGA each frame.
* **FPGA mode:** the hardware draws the scrolling tile map and the people
  (sprites) itself, one line ahead of the HDMI beam. The ARM only writes the
  scroll position and 4 sprite words per frame. The HUD and dialog box are an
  overlay that is re-sent only when it changes.

`--engine-bench` times the ARM's work per frame in both modes while the
player walks around town. It prints milliseconds per frame, the speedup, and
the FPGA's own render time per line, read from hardware counters.

## Files

```
src/                  game source (C). engine.c = driver for the FPGA engine
Makefile              builds champion_town on the board (gcc)
deploy.ps1            Windows: uploads src + builds on the board over COM17
fpga/rtl/video_engine.v   the engine: Avalon slave, RAMs, line renderer, HDMI out
fpga/rtl/adv7513_init.v   I2C setup of the ADV7513 HDMI transmitter
fpga/ip/video_engine_hw.tcl  Platform Designer component
fpga/add_engine.tcl   qsys-script that adds the engine to the GHRD system
fpga/load_fpga.sh     loads an .rbf from Linux and enables the bridges
fpga/sim/             testbench + results (PPM/PNG frames)
README.md             game description and controls
```

## Step 1: Quartus project

1. Start from the **Terasic DE10-Nano GHRD** (in the DE10-Nano System CD,
   `Demonstrations/SoC_FPGA/DE10_NANO_SoC_GHRD`). It already has the HPS set
   up for this board and pin assignments for the HDMI pins. Open it in
   Quartus Prime Lite (18.1 works; let Quartus upgrade the IP if it asks).
2. Copy these four files straight into the GHRD project folder (the folder
   with `soc_system.qsys`): `fpga/ip/video_engine_hw.tcl`,
   `fpga/rtl/video_engine.v`, `fpga/rtl/adv7513_init.v` and `fpga/add_engine.tcl`.
3. Add the engine to the system. Either:
   * run `qsys-script --script=add_engine.tcl` in the project folder, or
   * in Platform Designer, add **Champion Town Video Engine**, connect clock
     to `clk_0.clk`, reset to `clk_0.clk_reset`, `s0` to
     **`hps_0.h2f_axi_master`** at base address **`0x0400_0000`**, and export
     the `hdmi` conduit as `hdmi`.

   The base address matters: the game expects the engine at physical
   **0xC4000000**. If you use another address, run
   `./champion_town --engine <hexaddress>`. The benchmark always uses
   0xC4000000.
4. Generate HDL (Platform Designer: Generate, or
   `qsys-generate soc_system.qsys --synthesis=VERILOG`).
5. In the top-level Verilog (`DE10_NANO_SoC_GHRD.v`), add these ports to the
   `soc_system u0 (...)` instance. Remove or comment out anything else in the
   top level that already drives these HDMI pins (for example the GHRD's own
   HDMI/I2C logic, if present).
   ```verilog
   .hdmi_d   (HDMI_TX_D),
   .hdmi_de  (HDMI_TX_DE),
   .hdmi_hs  (HDMI_TX_HS),
   .hdmi_vs  (HDMI_TX_VS),
   .hdmi_clk (HDMI_TX_CLK),
   .hdmi_scl (HDMI_I2C_SCL),
   .hdmi_sda (HDMI_I2C_SDA),
   .hdmi_int (HDMI_TX_INT),
   ```
   The GHRD's `.qsf` should already have pin assignments for all these
   `HDMI_*` names. If a name is not declared in the top-level port list, copy
   it from the System CD's `DE10_NANO_HDMI_TX` demo.
6. Compile. Check timing (everything runs on the 50 MHz clock) and that the
   memories became block RAM (about 1.3 Mbit of M10K; the chip has 5.5 Mbit).
7. Convert to `.rbf` the same way your FPGA tutorial does. Usually:
   ```
   quartus_cpf -c -o bitstream_compression=on output_files/DE10_NANO_SoC_GHRD.sof champion_town.rbf
   ```
   Use the same compression setting as the `.rbf` files that already load on
   your SD card.

## Step 2: get the game onto the new SD card

1. Boot the board with the new card. Log in on COM17 with PuTTY (115200),
   then close PuTTY. The login stays active.
2. On the laptop, in `Final_Project`, run `.\deploy.ps1 -Port COM17`. It
   uploads `src/` and runs `make` on the board, in `/home/root/Final_Project`.
   The board needs `gcc` and `make`. If it can't see the laptop's COM port,
   copy the folder over by USB stick or `scp` instead.
3. Copy `champion_town.rbf` and `fpga/load_fpga.sh` to the board the same way
   (or with your hot-swap tutorial's method).

## Step 3: load the FPGA image and run

```sh
sh load_fpga.sh champion_town.rbf     # or your tutorial's load command
cd /home/root/Final_Project
./champion_town --engine-bench 600     # prints the ARM vs FPGA table
./champion_town --engine               # play: town drawn by FPGA, minigames by ARM
```

The monitor should show the game at 640x480. The engine also re-sends the
HDMI setup about once a second, so a monitor plugged in late still works.

## If something doesn't work

* **`no video engine at 0xC4000000`:** the image isn't loaded, the bridge
  isn't enabled, or the base address is different (see Step 1.3).
* **Bus error / board hangs on start:** the HPS-to-FPGA bridge is not
  enabled. Use your tutorial's bridge-enable step.
* **No picture, but the benchmark runs:** check the HDMI pin connections
  in the top level (Step 1.5), and that nothing else drives the HDMI pins.
  The I2C setup was verified only in simulation.
* **Colours are swapped:** in `video_engine.v`, `hdmi_d[23:16]` is red,
  `[15:8]` green, `[7:0]` blue. Swap the order there if your board differs.
* **The old ARM-only build (DE10-Nano Computer image):**
  `./champion_town` with no flags still works on that image, and
  `./champion_town --bench 300` gives ARM-only timings for each scene.

## Register map (for the report)

The base address is 0xC4000000. All accesses are 32-bit.

| Offset | Contents |
|---|---|
| 0x00000 | Framebuffer / overlay, 320x240 bytes (RGB332), stride 320 |
| 0x20000 | 256 tiles, 16x16 bytes each |
| 0x30000 | 64 sprite patterns, 16x16 bytes each |
| 0x34000 | Tile map, 64x64 bytes |
| 0x35000 | 64 sprite words: x[9:0], y[19:10], pattern[25:20], flip[26], enable[31] |
| 0x36000 | MODE (0 = ARM, 1 = FPGA), +4 SCROLL_X, +8 SCROLL_Y, +C KEY (transparent colour 0xE3) |
| 0x36010 | FRAME counter, +14 vblank, +18 last line clocks, +1C worst line clocks, +20 ID "TILE" |
