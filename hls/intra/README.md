# HEVC Main 8-bit Intra prediction

Prepare the pinned model-gen2.2 worktree with ../encoder/verify.py first.
Run from this directory in a Vitis 2024.2 command prompt.

    vitis-run --mode hls --tcl run.tcl

The script recreates the local work project, runs C simulation against
CommonLib/IntraPrediction.cpp and generates RTL under work/solution/syn.
See ../../docs/reports/intra-hls.md for results.

## One transaction per square TU

Use ap_ctrl_hs with synchronous active-low reset. Keep configuration and input
memories stable until ap_done. Set log2_size to 2..5 and mode to the resolved
HEVC direction 0..34 (resolve chroma DM upstream). Invalid requests return
false without writing either output. Check ap_return at ap_done.

Supply prepared, unfiltered 8-bit references after availability substitution.
above[0] and left[0] must both contain the top-left corner. Entries 1..2N
extend right and down respectively. Use two synchronous read ports per
reference memory, one cycle latency. Set luma for Y, clear for Cb/Cr 4:2:0.
Set smoothing to enable reference filtering and strong to allow strong
32x32 smoothing. Angular edge filtering follows FlatEncCu with edgeFilter=true.

original and prediction use compact row-major addressing with stride N.
Retain prediction for reconstruction after inverse transform. The residual
stream carries signed original minus prediction in raster order, TLAST on
sample N*N-1. Connect residual_TDATA/TVALID/TLAST to hevc_tq_top
s_axis_tdata/tvalid/tlast and return s_axis_tready to residual_TREADY.
TKEEP and TSTRB are always 3. Use the same clock and accept the matching
TQ configuration before starting prediction. The controller must supply QP,
scan, DST, skip and other TQ settings separately.

Mode search, reference preparation, reconstruction and CABAC syntax generation
remain external. No direct stream from this block to CABAC is required.

## Cycle and timing checks

After synthesis, run these from PowerShell with Vivado 2024.2 on PATH.

    .\bench.ps1
    vivado -mode batch -nojournal -nolog -source timing.tcl

The XSim bench measures ap_start to ap_done in cycles for each mode, using
constant input samples and no stalls. Vivado routes only hevc_intra with
zero input and output delays. Reports are in work/routed. Run run.tcl first
to regenerate the project when changing kernel sources.


To isolate register-to-register timing with registered stimulus and capture,
run the following command. Reports are in work/registered.

    vivado -mode batch -nojournal -nolog -source timing.tcl -tclargs registered

shell.tcl generates a timing harness only. It leaves the outer ports
unconstrained. Do not instantiate this shell in the encoder. Its added
registers change handshakes and memory latency.
