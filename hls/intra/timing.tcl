set root [file dirname [file normalize [info script]]]
set top hevc_intra
set dest $root/work/routed
if {[lsearch -exact $argv registered] >= 0} {
    set top timing_shell
    set dest $root/work/registered
}
file mkdir $dest
cd $dest
foreach src [glob ../solution/syn/verilog/hevc_intra*.v ../solution/syn/verilog/*.dat] {
    file copy -force $src .
}
read_verilog [glob hevc_intra*.v]
if {$top eq "timing_shell"} {source $root/shell.tcl}
set f [open intra.xdc w]
puts $f {create_clock -period 4.000 [get_ports ap_clk]}
if {$top eq "hevc_intra"} {
puts $f {set_input_delay 0 -clock ap_clk [get_ports -filter {DIRECTION == IN && NAME != ap_clk} *]}
puts $f {set_output_delay 0 -clock ap_clk [all_outputs]}
}
close $f
read_xdc intra.xdc
synth_design -mode out_of_context -top $top -part xczu7ev-ffvc1156-2-e
opt_design
place_design
phys_opt_design
route_design
report_timing_summary -file timing.rpt
report_utilization -file utilization.rpt
report_route_status -file route.rpt
exit
