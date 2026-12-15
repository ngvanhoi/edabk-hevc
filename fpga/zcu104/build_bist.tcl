# Launch Vivado in the ROM output directory. Argument is the PL clock (MHz).
set here [file dirname [file normalize [info script]]]
set rtl [file normalize [file join $here ../../rtl]]
set mhz [lindex $argv 0]
if {$mhz ni {200 250}} { error "Choose 200 or 250 MHz" }
set name "zcu104_bist_${mhz}"
if {[file exists "${name}.bit"]} {
    error "Use a fresh build directory to avoid stale bitstreams"
}
foreach file {bist_sizes.svh command.mem payload.mem config.mem source.mem level.mem residual.mem} {
    if {![file isfile $file]} { error "Missing $file. Run bist_vectors.py first." }
}
set_param general.maxThreads 4
read_verilog -sv [glob $rtl/cabac/*.sv $rtl/transform/*.sv]
read_verilog -sv [list $here/hevc_bist.sv $here/zcu104_bist.sv]
read_xdc $here/bist.xdc
synth_design -part xczu7ev-ffvc1156-2-e -top zcu104_bist -generic OUT_DIV=[expr {1000/$mhz}] \
    -include_dirs [list [pwd] $rtl/common $rtl/cabac $rtl/transform]
opt_design
place_design
phys_opt_design
route_design
report_route_status -file "${name}_route.rpt"
report_timing_summary -report_unconstrained -file "${name}_timing.rpt"
report_utilization -file "${name}_util.rpt"
report_drc -file "${name}_drc.rpt"
write_checkpoint -force "${name}.dcp"
foreach type {max min} {
    set paths [get_timing_paths -delay_type $type -max_paths 1]
    if {[llength $paths] != 1 || [get_property SLACK $paths] < 0} {
        error "Timing failed ($type). Check ${name}_timing.rpt"
    }
}
source [file join $here verify_bist.tcl]
verify_bist $here $name
write_bitstream "${name}.bit"
