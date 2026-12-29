# Run from hls/encoder after partition_bist.py. Standalone PL stage, no pins.
set root [file dirname [file normalize [info script]]]
cd $root/build/system/partition_bist
read_verilog [glob $root/hls_partition/solution/syn/verilog/*.v]
set_property include_dirs [list [pwd]] [current_fileset]
read_verilog -sv [list $root/partition_axis.sv $root/partition_bist.sv]
set f [open bist.xdc w]
puts $f {create_clock -period 4.000 [get_ports clk]}
puts $f {set_input_delay 0 -clock clk [get_ports rst_n]}
puts $f {set_output_delay 0 -clock clk [all_outputs]}
close $f
read_xdc bist.xdc
synth_design -top partition_bist -part xczu7ev-ffvc1156-2-e -mode out_of_context
opt_design
place_design
phys_opt_design
route_design
report_timing_summary -report_unconstrained -file bist_timing.rpt
report_utilization -file bist_util.rpt
report_route_status -file bist_route.rpt
exit
