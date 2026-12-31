# Standalone OOC comparison, optionally pass a saved syn/verilog directory.
set root [file dirname [file normalize [info script]]]
set v $root/hls_sao/solution/syn/verilog
if {[llength $argv]} {set v [file normalize [lindex $argv 0]]}
if {![file exists $v/sao.v]} {error "Synthesize sao first"}
read_verilog [glob $v/*.v]
set top sao
if {![llength $argv]} {
    read_verilog -sv $root/blocks/filters/sao_window.sv
    set top sao_window
}
set f [open sao.xdc w]
puts $f {create_clock -period 4.000 [get_ports ap_clk]}
puts $f {set_input_delay 0 -clock ap_clk [get_ports -filter {DIRECTION == IN && NAME != ap_clk} *]}
puts $f {set_output_delay 0 -clock ap_clk [all_outputs]}
close $f
read_xdc sao.xdc
synth_design -top $top -part xczu7ev-ffvc1156-2-e -mode out_of_context
opt_design
place_design
phys_opt_design
route_design
report_route_status -file sao_status.rpt
report_timing_summary -file sao_timing.rpt
report_utilization -file sao_util.rpt
exit
