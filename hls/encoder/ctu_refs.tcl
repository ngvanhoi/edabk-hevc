# Standalone measurement. Keep port timing and register paths separate.
set root [file dirname [file normalize [info script]]]
set top ctu_refs
if {[lsearch -exact $argv bist]>=0} {set top ctu_refs_bist}
if {[lsearch -exact $argv search]>=0} {set top cu_commit}
set work $root/build/system/$top
file mkdir $work/route
cd $work/route
read_verilog -sv $root/blocks/reconstruction/ctu_refs.sv
if {$top eq "cu_commit"} {
    set src $root/hls_cu_search/solution/syn/verilog
    foreach rom [glob -nocomplain $src/*.dat] {file copy -force $rom .}
    read_verilog [glob $src/*.v]
    read_verilog -sv $root/blocks/decision/cu_commit.sv
}
if {$top eq "ctu_refs_bist"} {
    foreach rom {refs.mem pixels.mem} {file copy -force $work/$rom .}
    read_verilog -sv $root/blocks/reconstruction/ctu_refs_bist.sv
}
set f [open ctu_refs.xdc w]
puts $f {create_clock -period 4.000 [get_ports clk]}
puts $f {set_input_delay 0 -clock clk [get_ports -filter {DIRECTION == IN && NAME != clk} *]}
puts $f {set_output_delay 0 -clock clk [all_outputs]}
close $f
read_xdc ctu_refs.xdc
synth_design -top $top -part xczu7ev-ffvc1156-2-e -mode out_of_context
opt_design
place_design
phys_opt_design
route_design
report_timing_summary -file timing.rpt
report_utilization -file util.rpt
report_route_status -file route.rpt
foreach delay {min max} {
    report_timing -from [all_registers] -to [all_registers] -delay_type $delay -file internal_$delay.rpt
}
exit
