# Intra prediction HLS verification

Vitis 2024.2, Vivado flow, xczu7ev-ffvc1156-2-e, 4 ns target.
Golden source at c69be26 on nguyen-ba-duc. Run hls/intra/run.tcl from
its directory. The test uses synthetic blocks with MT19937 seed 311.
QP and video clips do not apply to this pre-quantization kernel.

C simulation passed 4480 blocks across 35 modes, four sizes (4 to 32),
four profiles (chroma, luma unfiltered references, ordinary and strong
smoothing enabled) and eight patterns per combination. Checks cover each
prediction, signed residual, stream length, byte enables and TLAST.
Two invalid configurations were also rejected.

## Optimization at a 4 ns target

The reference filter shifts a three-sample window along each edge. Reusing
two reads cuts the reference loop II from 2 to 1. The angular projection
multiply uses fabric to avoid a DSP pre-adder on the critical path.
Both builds achieve pixel II=1. External memories are excluded.

| Vitis HLS estimate | Initial | Optimized |
|---|---:|---:|
| Period (ns) | 3.392 | 2.831 |
| Scheduling budget after uncertainty (ns) | 2.920 | 2.920 |
| LUT | 4068 | 4249 |
| FF | 2702 | 2829 |
| DSP | 14 | 11 |
| BRAM / URAM | 0 / 0 | 0 / 0 |

## XSim measurements

One transaction per direction, modes 0 through 34 weighted equally.
Luma, smoothing and strong enabled, reference 128, original 100,
TREADY high. bench.sv checks residual -28, count and TLAST. Latency
counts rising edges from start acceptance to completion. No gaps between
transactions are included in these figures.

| TU | Initial mean cycles | Optimized mean | Optimized min..max | Mean reduction |
|---|---:|---:|---:|---:|
| 4x4 | 63.60 | 52.60 | 52..55 | 17.3% |
| 8x8 | 128.40 | 109.40 | 108..115 | 14.8% |
| 16x16 | 353.83 | 318.83 | 316..331 | 9.9% |
| 32x32 | 1188.80 | 1121.80 | 1116..1147 | 5.6% |

At 250 MHz a single lane can emit at most 250 million samples/s.
3840 x 2160 at 60 fps needs 497.664 million luma samples/s or 746.496
million samples/s including 4:2:0 chroma, even with only one prediction
per sample. With the observed 32x32 mean, one lane would deliver about
228 million samples/s before controller gaps. Multiple candidates, smaller
TUs and downstream stalls reduce effective throughput further.

## Throughput in the encoder

The existing [TQ replay](issue-17-transform-quant.md) reports configuration
intervals of 265-503, 265-1483, 1033-6024 and 4105-28420 cycles respectively
for N=4,8,16,32. These are different test vectors and a different metric
from isolated Intra latency. They suggest measuring TQ backpressure before
replicating Intra. The [system replay](issue-16-17-zcu104.md) reports
655479 TQ cycles/CTU on one FourPeople frame against a design goal of 2500.

Prioritize reducing the candidates reaching RDOQ with the model owner.
Evaluate candidate screening against bitrate and reconstruction quality
before changing encoder decisions. For repeated modes of the same TU,
cache both filtered and raw edges and invalidate on reconstruction changes.
A FIFO can hide short stalls but cannot increase sustained TQ throughput.

## Vivado 2024.2 post-route checks

The standalone kernel uses 1504 CLB LUTs, 1220 CLB registers, 11 DSPs
and zero BRAM tiles. All 2595 routable nets were routed. With zero
external input and output delays at 4 ns, setup WNS was +1.187 ns.
Hold failed at 124 endpoints (WHS -0.080 ns, THS -4.955 ns).
The worst path starts at above_q0[7] and ends at the first load register.
The router reported fixed or dedicated paths where it could not add delay.
Lowering clock frequency alone does not correct a hold violation.

The registered test uses a timing-only shell. It checks synchronous
register-to-register paths including launch and capture registers at the
kernel boundary. Ports outside those registers have no delay constraints.
The shell is unsuitable for functional integration because it changes
handshake and memory latency. Verify hold again with real memories,
controller and AXI connections. No board or full encoder test was run.

Registered post-route at 4 ns passed all 4949 timed endpoints with setup
WNS +1.456 ns, hold WHS +0.034 ns and zero routing errors. Vivado warns
that HD.CLK_SRC is unset in the isolated design. Clock distribution and
skew must be checked in the integrated design before claiming closure.
