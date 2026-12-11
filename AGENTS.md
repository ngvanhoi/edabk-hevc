# AGENTS.md — Hướng dẫn cho dự án EDABK HEVC

## 1. Mục tiêu, Đặc tả & Hai chế độ vận hành

- **EDABK HEVC** là bộ mã hóa **HEVC / H.265 (ISO/IEC 23008-2)** độc lập bằng C++17 scalar, tái cấu trúc từ HM 20.0 (`ecca89f`) theo bố cục thư viện VTM, làm **Golden Model** cho triển khai **FPGA (RTL / Hybrid)**.
- Đặc tả chuẩn (`FR`, `NFR`, `HW`, `VER`) và lộ trình 4 thế hệ (`Gen 1 → Gen 4`) đặt tại [docs/PROJECT_SPEC.md](docs/PROJECT_SPEC.md).
- Quy tắc nhánh Git, vùng được sửa/bảo vệ, bàn giao nhóm 2 người và cổng PR đặt tại [CONTRIBUTING.md](CONTRIBUTING.md).
- **`--mode=exact`** *(mặc định)*: bit-exact 100% với HM 20.0 (`ecca89f`) trên `str.bin` và `rec.yuv` (BD-rate `0.00%`). Không thay đổi nào của `fast` được làm lệch 1 byte của `exact`.
- **`--mode=fast`**: Golden Model cho FPGA — `0` heap hot-path, `0` đệ quy, `0` `float`/`double`, `0` gọi CABAC trong vòng RDO/SAO (`HW-01`/`HW-02`), giải mã bằng HM 20.0 `TAppDecoderStatic` khớp 100% từng byte `rec.yuv`.

## 2. Cấu trúc Mã nguồn & Quy tắc Kỹ thuật

- Thực hiện mọi chỉnh sửa trong `edabk-hevc/`. Giữ `../HM/` sạch tại tag `HM-20.0` (`ecca89f`); chỉ tham khảo `../VVCSoftware_VTM/` ở mức bố cục dữ liệu 2D/thư viện (giữ đúng CU/PU/TU của HEVC).
- **C++17 scalar thuần:** Không thêm SIMD/intrinsic vào lõi để ánh xạ 1-1 sang HLS/RTL. Include cùng thư mục bằng `"File.h"`, khác thư viện bằng `"CommonLib/File.h"`.
- **Sở hữu dữ liệu duy nhất:** Tham chiếu qua ID, offset hoặc buffer view; thuật toán dùng chung đặt ở `CommonLib/`, tìm kiếm RDO và điều phối đặt ở `EncoderLib/`.

| Nhóm module | Đường dẫn chính | Vai trò |
| --- | --- | --- |
| Nền tảng & ROM | `CommonLib/{CommonDef,TypeDef,Rom,BenchCounters,Area,Buffer}` | Kiểu dùng chung, bảng tra `constexpr` (`0` heap/`0` lock), bộ đếm `EDABK_ENABLE_BENCH_COUNTERS`, view 2D. |
| Mô hình ảnh & CU/PU/TU | `CommonLib/{Unit,UnitTools,PictureCodingStructure,Picture,ParameterSets,Slice}` | Lưu cây CU/PU/TU, hệ số, ảnh gốc/tái tạo, MPM, tham số VPS/SPS/PPS/Slice. |
| Kernel Intra & Transform | `CommonLib/{IntraPrediction,Transform,Quant,QuantRDOQ,FixedPointQuant,TrQuant}` | Dự đoán Intra, DCT/DST/TS, lượng tử hóa HM (`exact`) và `FixedPointQuant`/`StaticRateTable` số nguyên (`fast`). |
| Chi phí R-D & Context | `CommonLib/{RdCost,ContextModelling,Contexts,BitStream}` | SSE/SAD/SATD, `RdCost` (`exact`), `FixedPointRdCost` Q16/Q12 (`fast`), mô hình xác suất CABAC, `OutputBitstream`. |
| Bộ lọc vòng lặp | `CommonLib/{DeblockingFilter,DeblockingPicture,SampleAdaptiveOffset}` | Lọc cạnh Deblocking 2 lượt và kernel lọc SAO scalar thuần. |
| Mã hóa Entropy & NAL | `EncoderLib/{BinEncoder,CABACWriter,StaticRateEstimator,VLCWriter,NALWriter}` | `BinEncoder`/`CABACWriter` ghi bitstream & RDO (`exact`), `StaticRateEstimator` Q15 không CABAC (`fast`), đóng gói Annex-B. |
| Tìm kiếm CU/PU/TU | `EncoderLib/{EncCu,IntraSearch,FlatEncCu}` | RDO đệ quy (`exact`) và vòng lặp phẳng 0-heap/0-float/0-CABAC + Min & Cheung 2015 (`fast`, qua `CtuCompressor`). |
| Điều phối & SAO Encoder | `EncoderLib/{EncSampleAdaptiveOffset,EncSlice,EncGOP,EncLib}` | RDO SAO (`exact` & `processPictureFast` Q16), điều phối CTU/Slice/GOP và API `EncLib` (`validateEncCfg`). |
| Ứng dụng & Unit Tests | `source/App/{EncApp,ModelTests}` | CLI `EncApp` (`--mode=exact|fast`, `.cfg`, `YuvIO`) và bộ unit test C++17 `ModelTests`. |

**Luồng All-Intra:** (1) `EncApp` nạp `.cfg`/CLI và YUV → `EncLib::init` kiểm tra bằng `validateEncCfg`; (2) `EncSlice` nén CTU qua `CtuCompressor` (`EncCu` cho `exact`, `FlatEncCu` cho `fast` không dùng `CabacRdState`/`countCtuBits`); (3) `EncGOP` chạy Deblocking → SAO (`runInLoopFilters` hoặc `runInLoopFiltersFast`); (4) `EncSlice` xuất bitstream thật (duy nhất 1 lượt CABAC ở `fast`) và đóng gói Annex-B.

## 3. Quy ước Đặt tên

- Repo: `edabk-hevc` · Tài liệu: `EDABK HEVC` · Targets: `CommonLib`, `EncoderLib`, `EncApp`, `ModelTests`.
- Macro/tùy chọn riêng dùng tiền tố `EDABK_` / `EDABK_HEVC_` (ví dụ `EDABK_ENABLE_BENCH_COUNTERS`).
- Đặt tên phản ánh đúng bản chất kỹ thuật (`FlatEncCu`, `FixedPointQuant`, `StaticRateEstimator`, `EncMode::Fast`); giữ tên `HM` khi chỉ nguồn gốc hoặc đối chiếu `HM-20.0`.

## 4. Build & Kiểm chứng

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build -j4
ctest --test-dir build --output-on-failure
```

Binary xuất tại `build/bin/`. Khi đo tải phần cứng (`-DEDABK_ENABLE_BENCH_COUNTERS=ON`), luôn dùng thư mục build riêng để giữ bản Release `0` overhead.

| Bộ kiểm chứng | Vai trò |
| --- | --- |
| `ctest` (`ModelTests` + `test/test_cli_io.py`) | Unit test C++17 + hồi quy CLI/I/O (`exact` & `fast`, kiểm `TAppDecoderStatic`), chạy cả **Release** và **Debug ASan/UBSan** (gồm `QP = 0, 51`). |
| `test/verify_standalone_all_intra.py` | Kiểm nhanh 6 ca bit-exact (`str.bin`, `rec.yuv`, HM decode) cho `--mode=exact` vs `HM-20.0`. |
| `test/verify_hm_matrix.py` | Ma trận đầy đủ (`QP 0..51`, CU/TU, cờ công cụ, biên/stress) cho `--mode=exact` vs `HM-20.0`. |
| `test/benchmark_edabk.py` | Benchmark chuẩn CPU/RAM/BD-rate (`exact`, `fast`, `libx265`), tải phần cứng và xác minh giải mã `TAppDecoderStatic` khớp 100% `rec.yuv`. |

Tuân thủ đủ cổng `VER-01` trong [docs/PROJECT_SPEC.md](docs/PROJECT_SPEC.md); mọi báo cáo lưu tại `docs/reports/` không chứa đường dẫn máy cục bộ, ghi rõ tập clip, QP, cấu hình build và phần chưa kiểm chứng.
