set lib [file normalize build/lib]
set flags "-std=c++14 -DNDEBUG -I$lib -I$lib/CommonLib"
set name $::env(HEVC_TOP)
set project [expr {$name eq "preanalysis" ? "hls_ctu" : "hls_$name"}]
open_project -reset $project
set_top $name
set sources [glob -nocomplain -directory blocks */$name.cpp]
if {[llength $sources] != 1} {error "Expected one HLS source for $name"}
add_files [lindex $sources 0] -cflags $flags
if {$name in {preanalysis gradient score}} {
    foreach src {EncoderLib/IntraPreAnalysis CommonLib/IntraPrediction CommonLib/RdCost} {
        add_files $lib/$src.cpp -cflags $flags
    }
}
if {$name eq "deblock"} {add_files $lib/CommonLib/DeblockingFilter.cpp -cflags $flags}
if {$name eq "references"} {add_files $lib/CommonLib/IntraPrediction.cpp -cflags $flags}
open_solution -reset solution -flow_target vivado
set_part xczu7ev-ffvc1156-2-e
create_clock -period 4
config_compile -pipeline_loops 0
csynth_design
exit
