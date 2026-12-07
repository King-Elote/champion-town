# Adds the Champion Town video engine to the Terasic DE10-Nano GHRD system.
# Run from the GHRD Quartus project folder (where soc_system.qsys lives),
# after copying fpga/ip/video_engine_hw.tcl and fpga/rtl/*.v there:
#
#   qsys-script --script=add_engine.tcl
#   qsys-generate soc_system.qsys --synthesis=VERILOG
#
# Instance names below (hps_0, clk_0) are the GHRD defaults. If your system
# uses other names, change them here.
package require -exact qsys 16.1

if {[lsearch -exact [get_instances] array_sum_0] >= 0} { remove_instance array_sum_0 }

add_instance video_engine_0 champion_video_engine
add_connection clk_0.clk       video_engine_0.clock
add_connection clk_0.clk_reset video_engine_0.reset
add_connection hps_0.h2f_axi_master video_engine_0.s0
# HPS-to-FPGA bridge window starts at 0xC0000000 -> engine at 0xC4000000
set_connection_parameter_value hps_0.h2f_axi_master/video_engine_0.s0 baseAddress 0x04000000

add_interface hdmi conduit end
set_interface_property hdmi EXPORT_OF video_engine_0.hdmi

save_system
