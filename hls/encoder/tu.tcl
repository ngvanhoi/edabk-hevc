# Run rtl.py in direct mode before this script. Simulation stages HLS ROMs and tq_parallel.
set root [file dirname [file normalize [info script]]]
cd $root/build
set defines [list DIRECT_PARALLEL]
set top intra_tq
if {[lsearch -exact $argv dual] >= 0} {
    if {[lsearch -exact $argv pipe] >= 0 || [lsearch -exact $argv wide] >= 0} {
        error "dual uses two direct four-lane engines"
    }
    set top tu_tile
    file mkdir dual
    foreach rom [glob *.dat] {file copy -force $rom dual}
    cd dual
}
if {[lsearch -exact $argv pipe] >= 0} {
    if {[lsearch -exact $argv wide] >= 0} {error "tu_pipe uses four lanes"}
    set top tu_pipe
    file mkdir pipe
    foreach rom [glob *.dat] {file copy -force $rom pipe}
    cd pipe
}
if {[lsearch -exact $argv wide] >= 0} {
    lappend defines WIDE_TRANSFORM
    file mkdir wide
    foreach rom [glob *.dat] {file copy -force $rom wide}
    cd wide
}
set rtl [file normalize $root/../../rtl]
read_verilog [glob $root/../intra/work/solution/syn/verilog/hevc_intra*.v]
read_verilog [glob $root/hls_parallel_quant/solution/syn/verilog/*.v]
set_property include_dirs [list $rtl/common $rtl/cabac] [current_fileset]
read_verilog -sv [list $rtl/transform/hevc_transform.sv $rtl/transform/hevc_dequant.sv $root/parallel_axis.sv]
if {$top ne "tu_pipe"} {read_verilog -sv $root/build/tq_parallel.sv}
if {$top eq "tu_tile"} {read_verilog -sv $root/intra_tq.sv}
set top_dir [expr {$top eq "tu_pipe" ? "$root/blocks/tq" : $root}]
read_verilog -sv $top_dir/$top.sv
set f [open tu.xdc w]
puts $f {create_clock -period 4.000 [get_ports clk]}
puts $f {set_input_delay 0 -clock clk [get_ports -filter {DIRECTION == IN && NAME != clk} *]}
puts $f {set_output_delay 0 -clock clk [all_outputs]}
close $f
read_xdc tu.xdc
synth_design -verilog_define $defines -top $top -part xczu7ev-ffvc1156-2-e -mode out_of_context
report_utilization -file tu_utilization.rpt
report_timing_summary -file tu_synth_timing.rpt
if {[lsearch -exact $argv route] >= 0} {
    opt_design
    place_design
    phys_opt_design
    route_design
    report_timing_summary -file tu_route_timing.rpt
    report_utilization -file tu_route_util.rpt
    report_route_status -file tu_route.rpt
    report_timing -from [all_registers] -to [all_registers] -delay_type max -file tu_internal_max.rpt
    report_timing -from [all_registers] -to [all_registers] -delay_type min -file tu_internal_min.rpt
}
exit
