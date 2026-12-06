#!/bin/bash
# Run from the copied tutorial GHRD directory, passing the game fpga directory.
set -euo pipefail
src=$(realpath "${1:?Pass the Champion Town fpga directory}")
test -f soc_system.qsys
test -f DE10_NANO_SoC_GHRD.qpf
if [[ -f output_files/array_sum.rbf && "$PWD" == "$HOME/de10/ghrd" ]]; then
    echo "Run this build in a copy of the tutorial GHRD." >&2
    exit 1
fi
mkdir -p ip/champion_video
cp "$src"/rtl/*.v "$src"/ip/video_engine_hw.tcl ip/champion_video/
python3 - <<'PY'
from pathlib import Path
p=Path('DE10_NANO_SoC_GHRD.v')
s=p.read_text()
anchor='soc_system u0('
if '.hdmi_d(' not in s:
    if s.count(anchor)!=1: raise SystemExit('Cannot locate soc_system instance')
    pairs=[('d','TX_D'),('de','TX_DE'),('hs','TX_HS'),('vs','TX_VS'),('clk','TX_CLK'),('scl','I2C_SCL'),('sda','I2C_SDA'),('int','TX_INT')]
    p.write_text(s.replace(anchor,anchor+'\n'+'\n'.join('    .hdmi_'+port+'(HDMI_'+pin+'),' for port,pin in pairs)))
PY
if ! grep -q 'name="video_engine_0"' soc_system.qsys; then
    qsys-script --system-file=soc_system.qsys --script="$src/add_engine.tcl" --search-path='ip/**/*,$'
fi
qsys-generate soc_system.qsys --synthesis=VERILOG --search-path='ip/**/*,$'
quartus_sh --flow compile DE10_NANO_SoC_GHRD
quartus_cpf -c -o bitstream_compression=on output_files/DE10_NANO_SoC_GHRD.sof output_files/champion_town.rbf
dtc -@ -I dts -O dtb -o output_files/champion_town.dtbo "$src/champion_town.dts"
