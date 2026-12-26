# All-Intra integration results

Reference ngvanhoi/edabk-hevc main 16c126d756cf65161d30bb49a31596df034bff6e.
Hardware nguyen-ba-duc c69be26 with local additions under hls/encoder.
Main 8 bit 4:2:0, encoder_intra_main.cfg, fast, Gradient10,
DirectParallelRdoq, 64x64 CTU, min CU 8, min TU 4. Vitis and Vivado
2024.2, xczu7ev-ffvc1156-2-e. CPU reference CMake Release MinGW g++ 13.2,
host adapters C++17 -O2, C++14 synthesis sources staged by stage.py.
Reproduction commands and memory contracts are in
[the integration guide](../../hls/encoder/README.md).

## Tests by boundary

| Boundary | Evidence | Result |
|---|---|---|
| CPU kernel tests | Transfer and overflow, 1536 SAO type/mask cases, 624 transposed DBF windows, QP 0..51 RD ties and MPM, 200 reference patterns, reconstruction, 64 padded partition geometries | Pass |
| Preanalysis CPU | Constant, ramp, seeded noise and cropped noise, 420 valid PU rows, 2940 SATDs | Pass |
| Preanalysis RTL | XSim, all 4774 output words checked for each of four CTUs without resetting between CTUs | Pass |
| Intra, transform, quantization, dequantization, inverse transform and reconstruction RTL | 28 luma trials per path, log2 sizes 2..5, modes 0/1/10/15/18/26/34, QP 0/32/51, stalls on both output channels | Pass |
| DBF and SAO RTL | XSim, 156 filter windows covering Y/Cb/Cr QP 0..51, 24 SAO blocks across OFF, BO and four EO types | Pass |
| DDR transfer RTL | AXI-Lite writes and status reads, 32-bit AXI memory model, 61x64 byte rectangle, stride 73, 4 KiB boundary, stalls, checked padding and one-byte-short rejection | Pass |
| Driver | C11 mock MMIO, 64-bit addresses, busy, timeout, reject, range and wrap checks | Pass |
| CABAC RTL | PS-generated syntax trace, independent XSim CABAC stream replay before NAL packing, QP 32 | Pass |
| Joint candidate and CABAC replay | 64x64 synthetic picture QP 32, 1678 trial TUs with 86752 samples and 1471 CABAC bytes | Pass |

The direct and sequential quantizers gave different levels for 18 of the
28 synthetic TUs. The direct configuration uses the arithmetic of
quantIntParallelRdoq from the pinned source and preserves the existing
legacy RTL path. The algorithm name does not imply a particular RTL lane
count. The adapter buffers a TU and loads the rates and ROM indices.

## Host integration and bitstream comparison

compare.py uses seed 311, one random frame except two frames for each Tile
case. Auto padding is enabled. The host build consumes the C++ preanalysis
table, verifies MPM ranking, substitutes fixed-point luma trial costs,
parallel quantization, references, reconstruction, DBF and SAO kernels, and
checks partition rate, distortion and ordered TU locations before applying
the emergency bin cap. Every output .bin and .yuv matched unmodified main
byte for byte. FFmpeg from imageio-ffmpeg 0.8.2 decoded each .bin to the
same .yuv. No HM decoder was used.

| Width x height | QP | Tiles | Frames |
|---|---|---|---:|
| 64x64 | 32 | 1 | 1 |
| 66x66 | 22 | 1 | 1 |
| 128x128 | 0 and 51 | 1 | 1 per QP |
| 416x240 | 32 | 1 | 1 |
| 512x256 | 27 | 2x1 | 2 |
| 512x256 | 31 | 2x2 | 2 |
| 1920x1080 | 37 | 1 | 1 |

cabac.py uses a deterministic spatial pattern and seed 1 for the
backpressure generator. The CABAC RTL returned 5670 bytes in 68306 cycles
for 128x128 and 33812 bytes in 418916 cycles for 416x240. Each replay
matched the complete reference bitstream and reconstruction. For 64x64,
cabac.py --joint first recorded the candidate list, then XSim checked
every quantized level, absolute sum, final sample and last signal.
The host consumed those RTL levels and samples on a second encoding pass.
The replay also substituted the separately verified CABAC RBSP. The final
12288-bit stream and YUV matched main. This is deterministic file replay
with software scheduling, not a measurement of a live FPGA encoder.

## Performance

At a 4 ns requested period the measured preanalysis RTL latencies were
44516 cycles (8x8 valid area, QP 0), 209128 (16x24, QP 51),
568921 (64x64 flat, QP 32) and 3473438 (64x64 noise, QP 32).
These exceed the 2500 cycles/CTU design goal even for a flat CTU.
The initial implementation is for verification. Profile repeated SATD
work, memory initialization and candidate count before adding Tiles.

| HLS block | LUT | FF | DSP | BRAM18K |
|---|---:|---:|---:|---:|
| preanalysis | 35146 | 15234 | 7 | 108 |
| gradient | 15794 | 6848 | 0 | 20 |
| score | 18309 | 8087 | 7 | 88 |
| shortlist | 2384 | 1515 | 1 | 0 |
| decide | 843 | 652 | 1 | 0 |
| partition | 4108 | 2514 | 2 | 4 |
| parallel_quant | 30242 | 11950 | 34 | 57 |
| references | 1578 | 888 | 0 | 9 |
| reconstruct | 1123 | 719 | 6 | 0 |
| deblock | 6600 | 1785 | 0 | 0 |
| sao | 4750 | 1804 | 0 | 6 |
| transfer | 2517 | 2034 | 4 | 3 |

These estimates overlap. gradient and score are also available as isolated
tests. The direct TU RTL path includes its own reconstruction adder.
Vivado out-of-context synthesis of intra_tq with DIRECT_PARALLEL gave
19097 LUT, 10932 registers, 77 DSP and 38.5 BRAM tiles. Zero I/O delay,
4 ns target, setup WNS +0.272 ns and hold WHS -0.076 ns with 622 failing
hold endpoints. The worst hold path starts at top1[0]. No routing or
timing closure is claimed. HD.CLK_SRC remains unset. HLS also warns about
possible indexing beyond the DBF window. The fixed intra windows passed
the tests above. Wider profiles and alternate strengths were not tested.

## Remaining integration

The controller still depends on host CU trial scheduling, bit estimation,
chroma decisions, trial rollback, bin budget enforcement, reference
availability, frame canvas and line storage, filter scheduling, SAO
statistics, merge decisions, syntax serialization and NAL packing.
The standalone AXI mover has no live PS interconnect in this build.
No attached ZCU104/JTAG device appeared in the Windows device query.
Board bring-up, coherent buffer management, full encoder routing,
timing, multi-core throughput, power, BD-rate and HM decoding remain open.
