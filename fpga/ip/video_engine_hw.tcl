# Platform Designer (Qsys) component for the Champion Town video engine.
# Copy video_engine_hw.tcl, video_engine.v and adv7513_init.v together into
# the Quartus project folder; the component then appears in Platform
# Designer as "Champion Town Video Engine".
package require -exact qsys 16.1

set_module_property NAME champion_video_engine
set_module_property DISPLAY_NAME "Champion Town Video Engine"
set_module_property VERSION 1.0
set_module_property GROUP "Champion Town"
set_module_property EDITABLE false

add_fileset QUARTUS_SYNTH QUARTUS_SYNTH "" ""
set_fileset_property QUARTUS_SYNTH TOP_LEVEL video_engine
add_fileset_file video_engine.v  VERILOG PATH video_engine.v TOP_LEVEL_FILE
add_fileset_file adv7513_init.v  VERILOG PATH adv7513_init.v

# clock / reset
add_interface clock clock end
set_interface_property clock clockRate 50000000
add_interface_port clock clk clk Input 1

add_interface reset reset end
set_interface_property reset associatedClock clock
set_interface_property reset synchronousEdges DEASSERT
add_interface_port reset reset reset Input 1

# Avalon-MM slave: 512 KB, 32-bit words, fixed read latency 1
add_interface s0 avalon end
set_interface_property s0 addressUnits WORDS
set_interface_property s0 associatedClock clock
set_interface_property s0 associatedReset reset
set_interface_property s0 readLatency 1
set_interface_property s0 readWaitTime 0
set_interface_property s0 writeWaitTime 0
set_interface_property s0 maximumPendingReadTransactions 0
add_interface_port s0 avs_address   address   Input 17
add_interface_port s0 avs_write     write     Input 1
add_interface_port s0 avs_writedata writedata Input 32
add_interface_port s0 avs_read      read      Input 1
add_interface_port s0 avs_readdata  readdata  Output 32

# HDMI pins (export this conduit, e.g. as "hdmi")
add_interface hdmi conduit end
set_interface_property hdmi associatedClock clock
add_interface_port hdmi hdmi_d   d   Output 24
add_interface_port hdmi hdmi_de  de  Output 1
add_interface_port hdmi hdmi_hs  hs  Output 1
add_interface_port hdmi hdmi_vs  vs  Output 1
add_interface_port hdmi hdmi_clk clk Output 1
add_interface_port hdmi hdmi_scl scl Bidir 1
add_interface_port hdmi hdmi_sda sda Bidir 1
add_interface_port hdmi hdmi_int int Input 1
