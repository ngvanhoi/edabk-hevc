open_project -reset work
set_top hevc_intra
add_files intra.cpp
set lib [file normalize ../../../model-gen2.2/source/Lib]
if {[exec git -C $lib rev-parse HEAD] ne "7400f1b9630764537bb9052fdecd59f617ce21b7"} {
    error "Run encoder/verify.py to prepare the pinned Gen 2.2 worktree"
}
set flags "-std=c++17 -I$lib"
add_files -tb tb.cpp -cflags $flags
add_files -tb $lib/CommonLib/IntraPrediction.cpp -cflags $flags
open_solution -reset solution -flow_target vivado
set_part xczu7ev-ffvc1156-2-e
create_clock -period 4
csim_design
csynth_design
exit
