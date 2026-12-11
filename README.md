# EDABK HEVC

EDABK HEVC is a standalone C++17 scalar HEVC / H.265 (ISO/IEC 23008-2) encoder refactored from HM 20.0 (`ecca89f`) with a VTM-inspired library layout, designed as a hardware-ready Golden Model for FPGA (RTL / Hybrid) implementation.

See [docs/PROJECT_SPEC.md](docs/PROJECT_SPEC.md) for the full system specification (`FR` / `NFR` / `HW` / `VER`) and [CONTRIBUTING.md](CONTRIBUTING.md) for workflow, ownership boundaries, and PR verification rules.

## Operating Modes & Scope

- **Profile & format:** All-Intra Main, **YUV 4:2:0 8-bit** (`cfg/encoder_intra_main.cfg`).
- **`--mode=exact`** *(default)*: Verified bit-exact (`str.bin` and `rec.yuv`) against HM 20.0 (`ecca89f`) with `RDOQ=1`, `RDOQTS=1`, `TransformSkip=1`, Deblocking enabled, and `SAO=1`.
- **`--mode=fast`**: Hardware-ready Golden Model (`0` hot-path heap allocation, `0` recursion, `0` floating-point arithmetic, `0` CABAC calls in RDO/SAO), verified 100% byte-exact between `rec.yuv` and HM 20.0 `TAppDecoderStatic` output.

## Layout

- `source/Lib/CommonLib/` — Shared types, `constexpr` ROM tables (`Rom`), optional HW-load counters (`BenchCounters.h`), 2D coordinate/buffer views (`Area`, `Buffer`), coding structures (`Unit`, `PictureCodingStructure`, `Picture`, `ParameterSets`, `Slice`), Intra prediction, transform/quantization (`Quant`, `QuantRDOQ`, `FixedPointQuant`, `TrQuant`), `RdCost` (floating-point + 64-bit `FixedPointRdCost`), CABAC contexts/models, Deblocking, SAO, and bitstream buffer.
- `source/Lib/EncoderLib/` — Arithmetic coder/bit estimator (`BinEncoder`, `BitEstimator`), `CABACWriter`, `StaticRateEstimator`, `VLCWriter`, `NALWriter`, `IntraSearch`, `EncCu`, `FlatEncCu`, `EncSampleAdaptiveOffset` (exact + fixed-point fast path), `EncSlice` (`CtuCompressor`), `EncGOP`, and `EncLib` (shared `validateEncCfg`).
- `source/App/EncApp/` — Standalone CLI application (`EncApp`, `--mode=exact|fast`), All-Intra `.cfg` parser (`EncAppCfg`), and YUV 4:2:0 8-bit I/O (`YuvIO`).
- `source/App/ModelTests/` — Standalone C++17 unit tests (`ModelTests`).
- `cfg/encoder_intra_main.cfg` — Reference All-Intra Main configuration file.
- `docs/PROJECT_SPEC.md` & `docs/reports/` — System specification and milestone/benchmark reports.
- `test/` — Regression, HM 20.0 parity, and benchmark suites:
  - `test/test_cli_io.py` — CLI/I/O regression suite (registered with `ctest` as `CliIoRegression`).
  - `test/verify_standalone_all_intra.py` — Fast 6-case HM 20.0 bit-exact parity check.
  - `test/verify_hm_matrix.py` — Extended HM 20.0 parity matrix (`QP 0..51`, CU/TU geometry, tool flags, edge/stress).
  - `test/benchmark_edabk.py` — Standardized CPU, RAM, BD-rate (`exact`, `fast`, `libx265`), HM decode verification, and optional HW-load counter benchmark.

## Build & Test

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build -j4
ctest --test-dir build --output-on-failure
```

Output binaries are placed in `build/bin/`. To collect hardware-load counters (`TU/CTU`, `RDOQ/CTU`, `CABAC_est/CTU`, `estBit/CTU`) without affecting Release timing, configure a separate build directory with `-DEDABK_ENABLE_BENCH_COUNTERS=ON`.

Example encode (`exact` or `fast`):

```bash
./build/bin/EncApp \
  -c cfg/encoder_intra_main.cfg \
  --mode=fast \
  -i input.yuv -wdt 416 -hgt 240 -fr 30 -f 2 -q 32 \
  -b str.bin -o rec.yuv
```

Verify byte-exact parity against external HM 20.0 binaries:

```bash
python3 test/verify_standalone_all_intra.py \
  --encoder ./build/bin/EncApp \
  --hm-encoder /path/to/TAppEncoder \
  --hm-decoder /path/to/TAppDecoder

python3 test/verify_hm_matrix.py
```
