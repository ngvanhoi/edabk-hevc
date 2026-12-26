# EDABK HEVC

EDABK HEVC is a standalone C++17 scalar HEVC / H.265 (ISO/IEC 23008-2) encoder refactored from HM 20.0 (`ecca89f`) with a VTM-inspired library layout, built as a Golden Model for FPGA (RTL or Hybrid) implementation.

See [docs/PROJECT_SPEC.md](docs/PROJECT_SPEC.md) for the system specification (`FR`, `NFR`, `HW`, `VER`) and [CONTRIBUTING.md](CONTRIBUTING.md) for workflow, ownership boundaries, and PR verification rules.

## Operating modes and scope

- Profile and format: All-Intra Main, YUV 4:2:0 8-bit (`cfg/encoder_intra_main.cfg`), supporting Tiles, WPP, and Multi-Slice.
- `--mode=exact` (default): verified bit-exact (`str.bin`, and `rec.yuv` except the `NFR-01.2` / `MODE-07` `TestSAODisableAtPictureLevel=1` case, which matches HM 20.0 Decoder output) against HM 20.0 (`ecca89f`) with `RDOQ=1`, `RDOQTS=1`, `TransformSkip=1`, Deblocking enabled, and `SAO=1`.
- `--mode=fast`: Golden Model for FPGA using a 1-pass CTU streaming pipeline (`CtuStreamPipeline`), flat iterative CU search (`FlatEncCu`), fixed-point arithmetic (`0 float/double`), zero CABAC calls in RDO/SAO, zero recursion, and zero per-CTU heap allocations (CABAC substream buffers pre-reserved up to `16 KiB/CTU` for worst-case 8-bit `QP=0`). Verified 100% byte-exact between `rec.yuv` and HM 20.0 `TAppDecoderStatic` output.

## Layout

- `source/Lib/CommonLib/`: shared types, immutable/`constexpr` ROM tables (`Rom`), optional HW-load counters (`BenchCounters.h`), 2D coordinate and buffer views (`Area`, `Buffer`), coding structures (`Unit`, `PictureCodingStructure`, `Picture`, `ParameterSets`, `Slice`), Intra prediction, transform and quantization (`Quant`, `QuantRDOQ`, `FixedPointQuant`, `TrQuant`), `RdCost` (floating-point and 64-bit `FixedPointRdCost`), CABAC contexts/models, Deblocking, SAO, and bitstream buffer.
- `source/Lib/EncoderLib/`: arithmetic coder and bit estimator (`BinEncoder`, `BitEstimator`), `CABACWriter`, `StaticRateEstimator`, `VLCWriter`, `NALWriter`, `IntraSearch`, `IntraPreAnalysis`, `IntraRdoSearch`, `EncCu`, `FlatEncCu`, `EncSampleAdaptiveOffset` (exact and streaming fixed-point path), `EncSlice`, `CtuStreamPipeline`, `EncGOP`, and `EncLib` (shared `validateEncCfg`).
- `source/App/EncApp/`: standalone CLI application (`EncApp`, `--mode=exact|fast`), All-Intra `.cfg` parser (`EncAppCfg`), and YUV 4:2:0 8-bit I/O (`YuvIO`).
- `source/App/ModelTests/`: standalone C++17 unit tests (`ModelTests`).
- `cfg/encoder_intra_main.cfg`: reference All-Intra Main configuration file.
- `docs/PROJECT_SPEC.md` and `docs/reports/`: system specification and milestone/benchmark reports.
- `test/`: regression, HM 20.0 parity, and benchmark suites:
  - `test/test_cli_io.py`: CLI/I/O regression suite (registered with `ctest` as `CliIoRegression`).
  - `test/verify_standalone_all_intra.py`: fast 6-case HM 20.0 bit-exact parity check.
  - `test/verify_hm_matrix.py`: extended HM 20.0 parity matrix (`QP 0..51`, CU/TU geometry, tool flags, edge/stress).
  - `test/benchmark_edabk.py`: standardized CPU, RAM, BD-rate (`exact`, `fast`, `libx265`, SSIM), HM decode verification, and optional HW-load counter benchmark.
  - `test/test_benchmark_edabk.py`: unit tests for benchmark helpers and BD-rate/SSIM aggregation (registered with `ctest` as `BenchmarkUtilsTest`).

## Build and test

Use CMake 3.13+ and a C++17 compiler. Tests require Python 3.10+ and HM 20.0.
Set `HM_DECODER` to the absolute path of `TAppDecoderStatic` if HM is outside the
sibling `HM/bin` or `HEVC_reference_software/bin` directory. Use `-DBUILD_TESTING=OFF`
to build the encoder alone.

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build -j4
ctest --test-dir build --output-on-failure
```

Output binaries are placed in `build/bin/`. To collect hardware-load counters (`TU/CTU`, `RDOQ/CTU`, `RMD/CTU`, `SATD/CTU`, `CABAC bins/bytes/CTU`, `Tile_*_imbalance`, `CABAC_est/CTU`, `estBit/CTU`) without affecting Release timing, configure a separate build directory with `-DEDABK_ENABLE_BENCH_COUNTERS=ON`.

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
