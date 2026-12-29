# Usage: vivado -mode batch -source measure_core.tcl -tclargs <top> <period ns> ?synth?
set root [file normalize [file join [file dirname [info script]] ../..]]
set top [lindex $argv 0]
set period [lindex $argv 1]
set clock_port clk
set args_with_includes {}
switch -- $top {
    cabac_timing_probe - cabac_tile_top - bac_core - hevc_rbsp_escape {
        read_verilog -sv [glob $root/rtl/cabac/*.sv]
        if {$top eq "cabac_timing_probe"} {
            read_verilog -sv $root/fpga/zcu104/cabac_timing_probe.sv
        }
        set args_with_includes [list -include_dirs [list $root/rtl/cabac $root/rtl/common]]
    }
    hevc_transform - hevc_dequant - hevc_quant_rdoq - hevc_tq_top {
        if {$top eq "hevc_tq_top"} {
            read_verilog -sv [glob $root/rtl/transform/*.sv]
        } else {
            read_verilog -sv $root/rtl/transform/$top.sv
        }
        set args_with_includes [list -include_dirs [list $root/rtl/cabac $root/rtl/common $root/rtl/transform]]
    }
    default { error "unknown core '$top'" }
}

# The clock is defined before synthesis. Data paths are internal to the core
# and registered by its AXI-Stream producer/consumer in the integrated design.
set constraints [open "${top}.xdc" w]
puts $constraints "create_clock -period $period -name core_clock \[get_ports $clock_port\]"
if {[info exists ::env(EDABK_CORE_PORT_TIMING)]} {
    puts $constraints "set_input_delay -clock core_clock 0.0 \[get_ports -filter {DIRECTION == IN && NAME != $clock_port}\]"
    puts $constraints "set_output_delay -clock core_clock 0.0 \[get_ports -filter {DIRECTION == OUT}\]"
}
close $constraints
read_xdc "${top}.xdc"
set mode {}
if {$top eq "cabac_tile_top" && [lsearch -exact $argv buffered] >= 0} {
    lappend args_with_includes -generic BUFFER_IO=1
}
if {[info exists ::env(EDABK_CORE_PORT_TIMING)]} { set mode [list -mode out_of_context] }
synth_design -top $top -part xczu7ev-ffvc1156-2-e {*}$args_with_includes {*}$mode
report_utilization -file "${top}_synth_util.rpt"
report_timing_summary -file "${top}_synth_timing.rpt"
if {[lindex $argv 2] eq "synth"} { exit }
opt_design
place_design
phys_opt_design
route_design
report_route_status -file "${top}_route_status.rpt"
report_timing -from [all_registers] -to [all_registers] -delay_type max -max_paths 10 -file "${top}_internal_max.rpt"
report_timing -from [all_registers] -to [all_registers] -delay_type min -max_paths 10 -file "${top}_internal_min.rpt"
report_utilization -file "${top}_route_util.rpt"
report_timing_summary -file "${top}_route_timing.rpt"
write_checkpoint -force "${top}_routed.dcp"
