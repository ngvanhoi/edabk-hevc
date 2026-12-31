set root [file normalize [file join [file dirname [info script]] ../..]]
set src $root/hls_shortlist/solution/syn/verilog
file mkdir $root/build/system/rmd_table
cd $root/build/system/rmd_table
foreach rom [glob -nocomplain $src/*.dat] {file copy -force $rom .}
read_verilog [glob $src/*.v]
read_verilog -sv $root/blocks/decision/rmd_table.sv
synth_design -top rmd_table -part xczu7ev-ffvc1156-2-e -mode out_of_context
report_utilization -file util.rpt
exit
