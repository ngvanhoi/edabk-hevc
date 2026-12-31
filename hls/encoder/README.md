# HEVC Main 8-bit integration

## Source map

Run the existing Python and Tcl entry points here. The synthesizable kernels
and their local testbenches are grouped by function.

| Block | Responsibility |
|---|---|
| [preanalysis](blocks/preanalysis) | Gradient candidates, SATD and CTU table |
| [decision](blocks/decision) | MPM, mode ranking, CU tree and TU emission |
| [tq](blocks/tq) | Parallel quantization, TU scheduling and trial benches |
| [reconstruction](blocks/reconstruction) | Pixels, neighbour samples and inter-CTU reference RAM |
| [filters](blocks/filters) | Deblocking and SAO |
| [cabac](blocks/cabac) | Entropy self-test using [CABAC RTL](../../rtl/cabac) |
| [dma](blocks/dma) | AXI transfer, status and host driver tests |

The board flows use the root paths [intra_tq.sv](intra_tq.sv),
[parallel_axis.sv](parallel_axis.sv) and [tu_tile.sv](tu_tile.sv).
Keep the generated HLS projects and ROMs out of version control.

The hardware work lives on nguyen-ba-duc. Its reference is the detached
model-gen2.2 worktree of ngvanhoi/edabk-hevc at 7400f1b9630764537bb9052fdecd59f617ce21b7.
See [PLAN.md](PLAN.md), [interfaces](INTERFACE.md) and [measurements](../../docs/reports/gen22-fpga.md).

## M2.2 CTU search

Run the build below first. The tests need the staged PreAnalysis objects
from `verify.py` and synthesized PreAnalysis, shortlist and cu_search IPs.
Point HEVC_RACE at RaceHorses_416x240_30.yuv with RaceHorses_832x480_30.yuv
in the same folder. Set HEVC_HM to the HM decoder path in WSL for replay.

    python cu_search.py --live-pre
    vivado -mode batch -source blocks/decision/rmd_synth.tcl
    vivado -mode batch -source ctu_refs.tcl -tclargs search
    python cu_search_results.py --route

The live test connects the PreAnalysis write port to the mode selector for
one 64×64 CTU. The full suite also replays all CTU tables and compares each
MPM, ordered mode list, CU decision, rate, distortion and reconstructed word.
See [the interface](INTERFACE.md) for inputs still supplied by the model.
Use --smoke for the two smallest QP32 crops, --capture-only to build vectors
and --reuse-capture only with unmodified inputs and model hooks.
The summary checks HM and both stall settings. Its --route option additionally
requires the live run and both Vivado reports.

## Build and repeat

Use Windows PowerShell with MinGW g++ 13, Ninja, CMake, Python 3.10,
Vivado 2024.2 and Vitis 2024.2 on PATH. Run from this directory.
The local decoder dependency is only needed for byte comparisons.

    python -m pip install --target build/decoder imageio-ffmpeg==0.8.2
    python verify.py
    python verify.py --hls --rtl --synth

The second verification command repeats the CPU checks, rebuilds Intra
and all HLS tops, runs RTL simulation, then synthesizes the DirectParallel
TU path. Project reset replaces generated project files. Use a separate
working copy for manual HLS edits. Build products live in build/, hls_*/
and ../intra/work/. Keep the model-gen2.2 worktree clean. stage.py generates
C++14-compatible files locally for Vitis, preserving the upstream source.
It expands constexpr ROMs and makes access to separate memories explicit.
Only initialized regions of scratch RAM are used. host.py builds adapters
against the two reference libraries in build/ref22. No model file is edited.

To rebuild one IP after staging, set HEVC_TOP in the Vitis command prompt.

    set HEVC_TOP=preanalysis
    vitis-run --mode hls --tcl run.tcl

## Interface and ownership

* preanalysis takes a 64-byte stride luma CTU, valid width/height and QP.
  The 4774-word table contains 341 rows of 13 words (valid, five angular
  modes, seven SATDs in Planar, DC, angular order), 85 CU split vetoes and
  256 transform-skip flags. Slots follow CtuPreAnalysisTable::puSlotIndex.
  gradient and score expose lower-level tests and late scoring.
* shortlist derives three MPMs from the two neighbor modes, deduplicates
  candidates and selects three for 8x8 or two otherwise. Supply missing
  neighbors as -1 and mask the upper CTU edge. The rate pair is
  intraLumaPredModeBits in Q15. decide ranks up to five completed trials.
  The software still supplies fractional bit estimates and candidate order.
* partition reduces 85 spatial slots from 8x8 up to 64x64, with separate
  split-flag costs. Provide padded dimensions divisible by eight. TU words
  are x, y, side, CU slot from low byte to high. The host checks the
  reduced tree against FlatEncCu before its emergency bin budget. Host
  traversal and rollback remain active.
* references uses a 65x65 pre-filter window with top-left at index zero.
  The caller derives neighbor availability. reconstruct writes clipped
  samples into a 64-stride component canvas only when commit is true.
* intra_tq.sv combines the prior Intra predictor, RTL forward transform,
  quantization, dequantization, inverse transform and clipping. Hold the
  configuration until done. Sample memories are synchronous, one cycle.
  The two outputs have independent backpressure. With DIRECT_PARALLEL
  enabled, rtl.py builds tq_parallel.sv from the existing TQ wrapper, and
  parallel_axis.sv buffers one TU for the parallel_quant HLS core.
  Load prices from packRates and both scan ROMs from getTUEntropyCodingParameters.
  Hold the memory output when its read enable is low. Use the effective
  component QP for scaling and the luma slice QP for pricing.
* deblock uses four rows of p3..p0,q0..q3 and intra strength 2. Transpose
  horizontal edges on input and output. sao uses a 66-stride immutable
  source with one halo pixel, 64-stride destination and 32 resolved offsets.
  Mask bits 0..7 are left, right, top, bottom, TL, TR, BL, BR. Software
  schedules the delayed edges, calculates SAO statistics and picks parameters.
* transfer is a 32-bit AXI master for byte samples with an AXI-Lite control port. DDR
  points to the top-left byte of one component rectangle. capacity counts
  bytes from there. stride is in bytes. The tile memory uses stride 64.
  This is a standalone mover. It needs a PS memory port, address mapping,
  and cache management for board use. transfer_driver.h supplies a polling
  API for ordered PS MMIO. The application must reserve DMA-accessible,
  word-padded memory, including any bus-aligned reads outside the logical
  rectangle. Preserve buffer ownership after timeouts until the IP is idle.

## Simulation boundaries

The host tests call C++ implementations. XSim executes generated Verilog
and existing SystemVerilog. cabac.py injects a syntax trace into a generated
host build, executes cabac_tile_top and substitutes its RBSP before NAL
packing. With --joint, the direct rtl.py snapshot must already exist.
The host then consumes recorded RTL levels and reconstructed pixels for
the trials. This file replay is a verification path. It has no live
backpressure between the encoder host and the CABAC command source.

## Frozen model checks

Place the model clone next to rtl-fpga under the name model. The scripts
create detached sibling worktrees and require both tagged commits locally.
Use the following after verify.py --rtl. The full exports include the
1080p trace and require several GB of free disk space.

    python golden.py --version 21 --full
    python golden.py --version 22 --full
    python replay_vectors.py
    vivado -mode batch -nolog -nojournal -source tu.tcl -tclargs route

Set HEVC_HM to an absolute native path or a WSL path to TAppDecoderStatic.
Set HEVC_RACE to the Windows path of RaceHorses_416x240_30.yuv only for
the final two commands. Both CABAC tests and replay_vectors.py reuse
simulator files. Run the commands sequentially.

    python tiles.py
    python cabac.py --joint
    python benchmark.py
    python cabac.py

The paired CPU benchmark uses eight frames, one warmup and five runs for
each QP and build. It measures wall time including startup and file I/O.
The CABAC test uses the first frame, including two resized copies.
The bitrate in benchmark.py uses the complete Annex B file size.

## Cycle comparison with commit 368274c

See [the updated issue #18 measurements](../../docs/reports/issue-18-fast.md)
for the cycle counts, workloads and resource tradeoffs.

Clear HEVC_RACE for the deterministic synthetic workload. Rebuild the
changed HLS projects (parallel_quant, gradient, score and preanalysis)
after running stage.py. The full verify.py --hls --rtl command also
rebuilds these projects. verify.py --rtl uses the existing HLS RTL.
profile_cycles.py checks the two joint replay hashes and writes
build/cycles.csv using direct.log, trials.log and pre.log. The testbench
retains its periodic stalls on both output channels. The reported changes
refer to the same inputs and the same stall policy for both versions.

The RDOQ core reads the packed prices RAM on demand. Keep prices, scan,
groups and configuration stable from start through done. The prediction
and SATD implementation in satd.h supports only the Main 8-bit square
luma PUs supplied by the pinned model, including 64x64 preanalysis.

## Transform width and concurrent TU trials

See [the four configurations](../../docs/reports/issue-18-tu.md). From an
existing build with Intra synthesized, clear HEVC_RACE, set HEVC_HM and run

    python verify.py
    $env:HEVC_TOP = 'parallel_quant'
    vitis-run --mode hls --tcl run.tcl
    python quant_rtl.py
    python sweep_tu.py
    vivado -mode batch -nolog -nojournal -source tu.tcl -tclargs route
    vivado -mode batch -nolog -nojournal -source tu.tcl -tclargs route wide

The sweep rebuilds the trace host and XSim snapshots. It writes
build/tu_sweep.csv and leaves the four-lane snapshots active. For a
single eight-lane run use python rtl.py --wide --paired followed by
python cabac.py --joint --paired. Omit --paired on the second command
for one TU engine. Each route command targets one intra_tq, writing
reports in build/ and build/wide/ respectively. Only the internal matrix
width changes. Each stream still transfers at most one sample per clock.

## Banked RDOQ, TU pipeline and two-pixel SATD

See [issue #18 P0 results](../../docs/reports/issue-18-p0.md) and the
[slot and RAM interface](INTERFACE.md). Start with the existing synthesized
Intra predictor, clear HEVC_RACE and set HEVC_HM as above. Rebuild the
changed HLS kernels before running the RTL tests. The new quantizer needs
the extra gt and mag ports wired by parallel_axis.sv.

    python verify.py
    foreach ($name in 'parallel_quant','preanalysis','gradient','score') {
        $env:HEVC_TOP = $name
        vitis-run --mode hls --tcl run.tcl
    }
    python host.py --trace
    python quant_rtl.py
    python rtl.py --paired --pipe
    python pre_rtl.py
    python profile_p0.py
    vivado -mode batch -nolog -nojournal -source tu.tcl -tclargs route
    vivado -mode batch -nolog -nojournal -source tu.tcl -tclargs route pipe

The pipeline snapshot uses four lanes. rtl.py --paired --pipe builds the
serial, two-engine and pipelined snapshots and tests 56 synthetic TUs
with long stalls. profile_p0.py runs joint replay on all three snapshots,
checks both hashes after each run and writes build/p0_cycles.csv.
The route commands write single-engine reports in build/ and build/pipe/.
Do not regenerate the snapshots between the three replays.

## System profiling

See the [Gen 2.2 profile](../../docs/reports/issue-18-system.md) for the
measurement boundaries, pinned revisions and results. Use the P0 builds
above, plus the synthesized deblock, sao and transfer kernels. Set HEVC_HM
for decoder validation and HEVC_RACE to RaceHorses_416x240_30.yuv with
RaceHorses_832x480_30.yuv in the same directory.

    python system_cpu.py
    python system_rtl.py

The first script builds separate Release, counter and timed encoders. The
second runs XSim and accepts any subset of `pre trace io entropy`. Results
are written to build/system. The per-stage RTL measurements use independent
testbenches. Only the CPU measurements cover the entire encoding process.
