# EDABK HEVC

EDABK HEVC is a standalone C++17 scalar HEVC encoder refactored from HM 20.0 (`ecca89f`) with a VTM-inspired library layout.

## Scope

- Profile & format: **All-Intra Main**, **YUV 4:2:0 8-bit** (`cfg/encoder_intra_main.cfg`).
- Verified bit-exact (`str.bin` and `rec.yuv`) against HM 20.0 (`ecca89f`) with `RDOQ=1`, `RDOQTS=1`, `TransformSkip=1`, Deblocking enabled, and `SAO=1`.

## Layout

- `source/Lib/CommonLib/` — Shared types, 2D coordinate/buffer views (`Area`, `Buffer`), coding structures (`Unit`, `PictureCodingStructure`, `Picture`, `ParameterSets`, `Slice`), Intra prediction, transform/quantization/RDOQ, `RdCost`, CABAC contexts/models, Deblocking, SAO, and bitstream buffer.
- `source/Lib/EncoderLib/` — Arithmetic coder/bit estimator (`BinEncoder`, `BitEstimator`), `CABACWriter`, `VLCWriter`, `NALWriter`, `IntraSearch`, `EncCu`, `EncSampleAdaptiveOffset`, `EncSlice`, `EncGOP`, and `EncLib`.
- `source/App/EncApp/` — Standalone CLI application (`EncApp`), All-Intra `.cfg` parser (`EncAppCfg`), and YUV 4:2:0 8-bit I/O (`YuvIO`).
- `source/App/ModelTests/` — Standalone C++17 unit tests (`ModelTests`).
- `cfg/encoder_intra_main.cfg` — Reference All-Intra Main configuration file.
- `test/verify_standalone_all_intra.py` — End-to-end parity verification script against external HM 20.0 `TAppEncoder` / `TAppDecoder`.

## Build & Test

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build -j4
ctest --test-dir build --output-on-failure
```

Output binaries are placed in `build/bin/`.

Example encode:

```bash
./build/bin/EncApp \
  -c cfg/encoder_intra_main.cfg \
  -i input.yuv -wdt 416 -hgt 240 -fr 30 -f 2 -q 32 \
  -b str.bin -o rec.yuv
```

To verify byte-exact parity against external HM 20.0 binaries:

```bash
python3 test/verify_standalone_all_intra.py \
  --encoder ./build/bin/EncApp \
  --hm-encoder /path/to/TAppEncoder \
  --hm-decoder /path/to/TAppDecoder
```
