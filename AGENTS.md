# AGENTS.md: Hướng dẫn cho dự án EDABK HEVC

## 1. Mục tiêu, đặc tả và hai chế độ vận hành

- `EDABK HEVC` là bộ mã hóa HEVC/H.265 (ISO/IEC 23008-2) độc lập viết bằng C++17 scalar, tái cấu trúc từ HM 20.0 (`ecca89f`) theo bố cục thư viện VTM, làm Golden Model cho triển khai FPGA (RTL hoặc Hybrid).
- Đặc tả yêu cầu (`FR`, `NFR`, `HW`, `VER`) và 4 thế hệ sản phẩm (`Gen 1` đến `Gen 4`) đặt tại [docs/PROJECT_SPEC.md](docs/PROJECT_SPEC.md).
- Quy tắc nhánh Git, phân vùng sửa mã, bàn giao nhóm 2 người và quy định PR đặt tại [CONTRIBUTING.md](CONTRIBUTING.md).
- `--mode=exact` (mặc định): khớp từng byte với HM 20.0 (`ecca89f`) trên `str.bin` và `rec.yuv` (trừ ngoại lệ `NFR-01.2` / `MODE-07` khi `TestSAODisableAtPictureLevel=1`, khớp từng byte với đầu ra HM 20.0 Decoder; mốc BD-rate `0.00%`). Không thay đổi nào của `fast` được làm lệch 1 byte của `exact`.
- `--mode=fast`: Golden Model cho FPGA, không cấp phát động trong vòng xử lý CTU, không đệ quy, không `float`/`double`, không gọi CABAC trong vòng RDO/SAO (`HW-01`, `HW-02`); giải mã bằng HM 20.0 `TAppDecoderStatic` khớp 100% từng byte `rec.yuv`.

## 2. Cấu trúc mã nguồn và quy tắc kỹ thuật

Thực hiện mọi chỉnh sửa trong `edabk-hevc/`. Giữ nguyên thư mục `../HM/` ở tag `HM-20.0` (`ecca89f`). Chỉ tham khảo `../VVCSoftware_VTM/` ở mức bố cục dữ liệu 2D và tổ chức thư viện, giữ nguyên CU/PU/TU của HEVC.

Mã lõi viết bằng C++17 scalar thuần, không dùng SIMD hay intrinsic để giữ ánh xạ 1-1 sang HLS/RTL. Include cùng thư mục bằng `"File.h"`, khác thư viện bằng `"CommonLib/File.h"`. Mỗi cấu trúc dữ liệu chỉ do một module quản lý và tham chiếu qua ID, offset hoặc buffer view; thuật toán dùng chung đặt ở `CommonLib/`, tìm kiếm RDO và điều phối đặt ở `EncoderLib/`.

| Nhóm module | Đường dẫn chính | Vai trò |
|---|---|---|
| Nền tảng và ROM | `CommonLib/{CommonDef,TypeDef,Rom,BenchCounters,Area,Buffer}` | Kiểu dùng chung, bảng tra ROM bất biến (`constexpr` / `extern const`, không cấp phát động, không lock), bộ đếm `EDABK_ENABLE_BENCH_COUNTERS`, view 2D. |
| Mô hình ảnh và CU/PU/TU | `CommonLib/{Unit,UnitTools,PictureCodingStructure,Picture,ParameterSets,Slice}` | Lưu cây CU/PU/TU, hệ số, ảnh gốc/tái tạo, MPM, tham số VPS/SPS/PPS/Slice. |
| Kernel Intra và Transform | `CommonLib/{IntraPrediction,Transform,Quant,QuantRDOQ,FixedPointQuant,TrQuant}` | Dự đoán Intra, DCT/DST/TS, lượng tử hóa HM (`exact`) và `FixedPointQuant`/`StaticRateTable` số nguyên (`fast`). |
| Chi phí R-D và Context | `CommonLib/{RdCost,ContextModelling,Contexts,BitStream}` | SSE/SAD/SATD, `RdCost` (`exact`), `FixedPointRdCost` Q16/Q12 (`fast`), mô hình xác suất CABAC, `OutputBitstream`. |
| Bộ lọc vòng lặp | `CommonLib/{DeblockingFilter,DeblockingPicture,SampleAdaptiveOffset}` | Lọc cạnh Deblocking 2 lượt và kernel lọc SAO scalar thuần. |
| Mã hóa Entropy và NAL | `EncoderLib/{BinEncoder,CABACWriter,StaticRateEstimator,VLCWriter,NALWriter}` | `BinEncoder`/`CABACWriter` ghi bitstream và RDO (`exact`), `StaticRateEstimator` Q15 không CABAC (`fast`), đóng gói Annex-B. |
| Tìm kiếm CU/PU/TU | `EncoderLib/{EncCu,IntraSearch,IntraPreAnalysis,IntraRdoSearch,FlatEncCu}` | RDO đệ quy (`exact`) và luồng 2 tầng phẳng không cấp phát động, không `float`, không CABAC (`IntraPreAnalysis` nội CTU kèm Min & Cheung 2015, `IntraRdoSearch`, điều phối cây CU bởi `FlatEncCu` cho `--mode=fast`). |
| Điều phối và SAO Encoder | `EncoderLib/{CtuStreamPipeline,EncSampleAdaptiveOffset,EncSlice,EncGOP,EncLib}` | RDO SAO (`exact` và `collectCtuStatsStreaming`/`decideSingleCtuFixedPoint` Q16), pipeline 1-pass CTU streaming (`fast`), điều phối CTU/Slice/GOP và API `EncLib` (`validateEncCfg`). |
| Ứng dụng và Unit Tests | `source/App/{EncApp,ModelTests}` | CLI `EncApp` (`--mode=exact|fast`, `.cfg`, `YuvIO`) và bộ unit test C++17 `ModelTests`. |

Luồng All-Intra có 2 nhánh: (1) `EncApp` nạp `.cfg`/CLI và YUV, `EncLib::init` kiểm tra bằng `validateEncCfg`; (2) `--mode=exact` chạy 3 pass qua `EncSlice`/`EncCu` -> `EncGOP::runInLoopFilters` -> `EncSlice::encodeSlice`; (3) `--mode=fast` chạy 1-pass CTU streaming qua `CtuStreamPipeline` (`FlatEncCu::compressCtuStreaming` -> Deblocking `(-4,-4)` -> quyết định SAO cố định điểm + `EncSlice::encodeSingleCtu` -> tái tạo SAO `(-5,-5)` thẳng ra `outRecPic`); (4) đóng gói Annex-B và ghi tệp.

## 3. Quy ước đặt tên

- Repo: `edabk-hevc`. Tên tài liệu: `EDABK HEVC`. Các target build: `CommonLib`, `EncoderLib`, `EncApp`, `ModelTests`.
- Macro và tùy chọn CMake riêng dùng tiền tố `EDABK_` hoặc `EDABK_HEVC_` (ví dụ `EDABK_ENABLE_BENCH_COUNTERS`).
- Đặt tên module theo đúng bản chất kỹ thuật (`FlatEncCu`, `FixedPointQuant`, `StaticRateEstimator`, `EncMode::Fast`). Giữ tên `HM` khi chỉ nguồn gốc hoặc bản đối chiếu `HM-20.0`.

## 4. Build và kiểm chứng

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build -j4
ctest --test-dir build --output-on-failure
```

Binary xuất tại `build/bin/`. Khi đo tải phần cứng (`-DEDABK_ENABLE_BENCH_COUNTERS=ON`), luôn dùng thư mục build riêng để giữ bản Release không có overhead.

| Bộ kiểm chứng | Vai trò |
|---|---|
| `ctest` (`ModelTests`, `CliIoRegression` và `BenchmarkUtilsTest`) | Unit test C++17, hồi quy CLI/I/O (`exact` và `fast`, kiểm `TAppDecoderStatic`) và unit test benchmark, chạy cả Release và Debug ASan/UBSan (gồm `QP = 0, 51`). |
| `test/verify_standalone_all_intra.py` | Kiểm nhanh 6 ca bit-exact (`str.bin`, `rec.yuv`, HM decode) cho `--mode=exact` vs `HM-20.0`. |
| `test/verify_hm_matrix.py` | Ma trận đầy đủ (`QP 0..51`, CU/TU, cờ công cụ, biên/stress) cho `--mode=exact` vs `HM-20.0`. |
| `test/benchmark_edabk.py` | Benchmark chuẩn CPU/RAM/BD-rate (`exact`, `fast`, `libx265`), tải phần cứng và xác minh giải mã `TAppDecoderStatic` khớp 100% `rec.yuv`. |

Tuân thủ đủ tiêu chí `VER-01` trong [docs/PROJECT_SPEC.md](docs/PROJECT_SPEC.md). Mọi báo cáo lưu tại `docs/reports/` không chứa đường dẫn tuyệt đối trên máy cá nhân, ghi rõ tập clip, QP, cấu hình build và phần chưa kiểm chứng.
