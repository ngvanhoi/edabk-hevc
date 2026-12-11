# AGENTS.md — Hướng dẫn cho dự án EDABK HEVC

## 1. Mục tiêu, Đặc tả và Phạm vi

- **EDABK HEVC** là bộ mã hóa **HEVC / H.265 (ISO/IEC 23008-2)** độc lập bằng C++17 scalar, tái cấu trúc từ HM 20.0 (`ecca89f`) theo bố cục thư viện VTM (giữ rõ quan hệ CU, PU và TU), làm **Golden Model** cho triển khai phần cứng **FPGA (RTL / Hybrid)**.
- Nguồn đặc tả chuẩn về yêu cầu chức năng (`FR`), phi chức năng (`NFR`), ràng buộc phần cứng (`HW`) và cổng nghiệm thu (`VER`) đặt tại [docs/PROJECT_SPEC.md](docs/PROJECT_SPEC.md).
- Hợp đồng hai chế độ vận hành (`EncMode`):
  - **`--mode=exact`** *(mặc định)*: bit-exact 100% với HM 20.0 (`ecca89f`) trên cả `str.bin` và `rec.yuv`; mốc BD-rate `0.00%`. Mọi tối ưu cho `fast` không được làm sai lệch 1 byte của `exact`.
  - **`--mode=fast`**: Golden Model cho FPGA — `0` heap hot-path, `0` đệ quy, `0` `float`/`double`, `0` gọi CABAC trong vòng RDO/SAO, giải mã bằng HM 20.0 `TAppDecoderStatic` khớp 100% từng byte `rec.yuv`.
- Phạm vi lõi hiện hành: **All-Intra Main** (`cfg/encoder_intra_main.cfg`), định dạng **YUV 4:2:0 8-bit**, hướng tới mở rộng theo 4 thế hệ (`Gen 1 → Gen 4`) trong [docs/PROJECT_SPEC.md](docs/PROJECT_SPEC.md).

## 2. Mã nguồn và Bản tham chiếu

- Thực hiện mọi chỉnh sửa trong `edabk-hevc/`.
- Giữ `../HM/` sạch tại tag `HM-20.0` (`ecca89f`). Dùng binary chuẩn đã xác minh hoặc build từ một checkout riêng tại đúng commit này.
- Dùng `../VVCSoftware_VTM/` để tham khảo cách tổ chức dữ liệu tọa độ 2D, buffer view và đơn vị mã hóa, có chọn lọc theo đúng chuẩn HEVC (giữ rõ cả CU, PU và TU).

### Tổ chức mã nguồn

Dùng bố cục thư viện của VTM làm mẫu cho mã trong `source/Lib/`. Giữ cấu trúc CU/PU/TU và cú pháp đúng với HEVC.

| File hoặc module | Trách nhiệm |
| --- | --- |
| `CommonLib/CommonDef.h`, `TypeDef.h` | Kiểu và hằng số dùng chung. Mã mới include `CommonDef.h` để dùng các định nghĩa này. |
| `CommonLib/Rom` | Các bảng tra cứu `constexpr` (`g_aucConvertToBit`, `g_scanOrder`, `g_quantScales`, `g_invQuantScales`, ...): `0` heap, `0` lock, an toàn đa luồng và sẵn sàng tổng hợp ROM. |
| `CommonLib/BenchCounters.h` | Macro đếm tải phần cứng tùy chọn biên dịch (`EDABK_ENABLE_BENCH_COUNTERS=OFF` mặc định = `0` overhead; `ON` đếm `TU`, `max TU`, `RDOQ`, `CABAC_est`, `CABAC_estBit` mỗi CTU). |
| `CommonLib/Area.h`, `Buffer.h` | `Area.h` định nghĩa tọa độ, kích thước và vùng block. `Buffer.h` định nghĩa view cho mẫu và hệ số cùng bộ nhớ lưu mẫu. |
| `CommonLib/Unit.h` | Mô tả CU, PU và cây TU, gồm quan hệ giữa các đơn vị và thông tin khối biến đổi. |
| `CommonLib/PictureCodingStructure` | Quản lý CU/PU/TU và kho hệ số theo ảnh, cung cấp tra cứu theo tọa độ và bộ duyệt cây CU. `preFilterRec` lưu ảnh chụp mẫu trước lọc để đối chiếu. |
| `CommonLib/UnitTools` | Các phép tra cứu trên CU/PU/TU và lân cận, gồm MPM và context cờ chia CU. |
| `CommonLib/IntraPrediction` | Chuẩn bị, lọc mẫu tham chiếu và dự đoán Intra (Planar, DC, Angular). |
| `CommonLib/Transform` | Kernel biến đổi DCT-II/DST-VII 2D và TransformSkip bằng C++ scalar thuần. |
| `CommonLib/Quant` | `QpParam`, scaling list, lượng tử hóa/giải lượng tử hóa scalar (`quantScalar`) và Sign Bit Hiding. |
| `CommonLib/QuantRDOQ` | Chọn hệ số phía encoder theo chi phí rate–distortion chuẩn HM cho `--mode=exact`. Vị trí trong `CommonLib/` theo bố cục VTM. |
| `CommonLib/FixedPointQuant` | `StaticRateTable` (bảng chi phí bit Q15 tĩnh khởi tạo theo QP) và `quantFixedPointRdoq` (RDOQ + RD-SDH số nguyên thuần `0` `float`, `0` `CABAC_estBit`, thoát sớm TU toàn 0) cho `--mode=fast`. |
| `CommonLib/TrQuant` | Điều phối biến đổi và lượng tử hóa khối TU (`forwardBlock`/`inverseBlock` cho `--mode=exact` và `forwardBlockFast` qua `quantFixedPointRdoq` cho `--mode=fast`), dùng `TuQuantParams` không làm biến đổi CBF trên CU. |
| `CommonLib/RdCost` | Tính SSE/SAD/Hadamard SATD bằng C++ scalar thuần; chứa cả lớp `RdCost` (`--mode=exact`) và `namespace FixedPointRdCost` (bảng `constexpr` Q16/Q12 theo `qp ∈ [0..51]`, số học nguyên 64-bit cho `--mode=fast`). |
| `CommonLib/ContextModelling` | Suy diễn hướng quét Intra và context cho cờ significant / nhóm hệ số. |
| `CommonLib/Contexts` | Mô hình xác suất CABAC (`BinProbModel`), bảng chuyển trạng thái/LPS/entropy bit, tập context HEVC (`ContextSetCfg`, 202 context) và trạng thái `Ctx` dùng chung. |
| `CommonLib/DeblockingFilter`, `DeblockingPicture` | `DeblockingFilter` chứa kernel lọc mẫu cạnh; `DeblockingPicture` duyệt cạnh hai lượt dọc rồi ngang trên toàn ảnh All Intra. |
| `CommonLib/SampleAdaptiveOffset` | Khôi phục tham số merge/dequantize và bộ lọc mẫu SAO scalar thuần (`EO_0`, `EO_90`, `EO_135`, `EO_45`, `BO`) trên `SaoPaddedPlane`/`PelBuf`. |
| `CommonLib/BitStream` | Bộ đệm ghi bit `OutputBitstream` độc lập (`write`, `writeByteAlignment`, `appendBytes`, `addSubstream`). |
| `CommonLib/ParameterSets`, `Slice` | `ParameterSets.h` định nghĩa tham số VPS/SPS/PPS (`ProfileTierLevelParams`, `VPSParams`, `SequenceParams`, `PictureParams`); `Slice.h` định nghĩa trạng thái slice (`Slice`) dùng chung cho encoder. |
| `CommonLib/Picture` | Sở hữu dữ liệu cấp ảnh (`orgPlanes`, `recPlanes`, `PictureCodingStructure`, `saoBlkParams`, `slices`, bản đồ tile/CTU) và tra cứu biên CTU/SAO. |
| `EncoderLib/BinEncoder` | Giao diện `BinEncIf`, bộ mã hóa số học `BinEncoder`, bộ ước lượng bit phân số `BitEstimator` (giữ đúng phần dư 15-bit `m_fracBits`) và ngăn xếp trạng thái RDO `CabacRdState`. |
| `EncoderLib/CABACWriter` | Bọc trực tiếp `BinEncIf` xử lý xuất cú pháp CTU/SAO, ước lượng bit RDO (`estimateIntraSubtreeBits`, `estimateIntraChromaBlockBits`, `estimateIntraCuBits`, `estimateLumaModeBits`) và `estBit` cho RDOQ ở `--mode=exact`. |
| `EncoderLib/StaticRateEstimator` | Bộ ước lượng bit phân số Q15 thuần số nguyên (`0` heap, `0` đệ quy, `0` phụ thuộc `CABACWriter`/`BinEncoder`) dùng `StaticRateTable` cho CU/PU/TU và SAO của `--mode=fast`. |
| `EncoderLib/EncSampleAdaptiveOffset` | Thu thập thống kê pre-DBF/post-DBF, chọn tham số SAO và lọc mẫu tái tạo: đường chuẩn dùng `BitEstimator` + `CABACWriter` (`--mode=exact`), đường `processPictureFast` dùng số học cố định 64-bit Q16 + `StaticRateEstimator` (`--mode=fast`). |
| `EncoderLib/VLCWriter`, `NALWriter` | Ghi cú pháp VPS/SPS/PPS/PTL/slice header lên `OutputBitstream`, đóng gói NAL header, anti-emulation RBSP (`0x03`), `cabac_zero_word` và Annex B. |
| `EncoderLib/EncSlice` | Định nghĩa interface `CtuCompressor` (`usesCabacRdState()`), điều phối nén CTU qua `EncCu` hoặc `FlatEncCu`, đếm bit CTU (`countCtuBits`, chỉ cho `--mode=exact`) và xuất luồng bit thực (`encodeSlice`) qua `CABACWriter` + `BinEncoder`. |
| `EncoderLib/EncGOP` | Điều phối quy trình cấp ảnh (`runPreDbfSaoStats`, `runSaoFilter`, `runInLoopFilters` / `runInLoopFiltersFast`: Deblocking → SAO, và `encodeSliceBitstream`). |
| `EncoderLib/EncLib` | Điểm vào `EncLib` (`init`/`encodePicture`/`destroy`), kiểm tra cấu hình dùng chung `validateEncCfg` (chạy cả Release), điều phối `EncMode::Exact` / `EncMode::Fast` tới Annex B + recon YUV. |
| `EncoderLib/EncCu` | Điều phối đệ quy quadtree CU cho `--mode=exact`, sở hữu `CuSubtree`, trộn sub-CU, xử lý rollback và công bố CU/hệ số/mẫu thắng vào `PictureCodingStructure`. |
| `EncoderLib/FlatEncCu` | Bộ điều phối CTU/CU phẳng không đệ quy, `0` heap, `0` `float`, `0` CABAC cho `--mode=fast` (tiền phân tích cạnh nội bộ CTU Min & Cheung 2015, RMD Top-K, RQT depth=1, dừng sớm `all-zero CU`, cắt ngang `splitCostSoFar >= parentCost`, kiểm tra bất biến dải bit phần cứng). |
| `EncoderLib/IntraSearch` | Sở hữu ứng viên RDO theo cấp TU lá → cây TU → `CuCandidate`, thử mode Intra/TransformSkip, tra láng giềng qua `UnitTools`, và ước lượng bit qua `CABACWriter` cho `--mode=exact`. |
| `source/App/EncApp` | Ứng dụng CLI `EncApp` đọc `.cfg`/CLI (gồm `--mode=exact|fast`), đọc/ghi YUV 8-bit 4:2:0 (`YuvIO`) và in `BenchStats` khi bật `EDABK_ENABLE_BENCH_COUNTERS=ON`. |
| `source/App/ModelTests` | Unit test C++17 độc lập (`ModelTests`) kiểm tra `PictureCodingStructure`, `UnitTools`, `Contexts`/`BitEstimator`/`BinEncoder`, `VLCWriter`/`NALWriter`, `EncLib`, `validateEncCfg`, `FixedPointRdCost`, `FixedPointQuant`, `StaticRateEstimator`, `FlatEncCu` và SAO fixed-point (bao gồm biên `QP = 0, 51`). |

- Mã lõi chỉ dùng C++17 scalar thuần, tường minh, không thêm SIMD hay intrinsic để ánh xạ 1-1 sang phần cứng (HLS/RTL) và dễ đối chiếu với HM. Khi tham khảo VTM, chỉ lấy các thành phần cần thiết cho chuẩn HEVC.
- Đường nóng CTU của `--mode=fast` phải giữ trọn 5 ràng buộc cứng trong `HW-01` (`0` heap, `0` đệ quy, `0` `float`/`double`, `0` CABAC trong vòng RDO/SAO, `0` phụ thuộc liên CTU ở tiền phân tích ảnh gốc) và bất biến dải bit `HW-02`.
- Đặt các thuật toán dùng chung cho encoder và decoder vào `CommonLib/`; đặt tìm kiếm RDO, ước lượng tốc độ bit, điều phối CU/Slice/GOP và `EncLib` vào `EncoderLib/`.
- Mỗi dữ liệu có một nơi sở hữu trong mô hình. Dùng ID, offset hoặc buffer view để tham chiếu. Đặt hàm mới vào module đã chịu trách nhiệm về dữ liệu đó; tạo module riêng khi có trách nhiệm rõ ràng.
- `edabk-hevc/` đã gỡ bỏ hoàn toàn các thư mục kế thừa (`TLib*`, `TApp*`, `Utilities`, `libmd5`); đối chiếu bit-exact thực hiện bằng binary `HM-20.0` bên ngoài qua bộ kiểm trong `test/`.
- Include file cùng thư mục bằng tên file, ví dụ `"CommonDef.h"`. Với header từ thư viện khác, ghi rõ tên thư viện, ví dụ `"CommonLib/Unit.h"`.

#### Luồng All Intra

1. App nhận cấu hình (`--mode=exact|fast`) và đọc YUV; `EncLib::init` kiểm tra hợp lệ qua `validateEncCfg`.
2. Slice điều phối từng CTU qua `CtuCompressor`:
   - **`--mode=exact` (`EncCu` + `IntraSearch`):** tìm kiếm CU/PU/TU đệ quy dùng `RdCost` (`double`), `QuantRDOQ` và `CABACWriter`/`CabacRdState`; công bố kết quả thắng vào mô hình ảnh trước lượt `countCtuBits` cập nhật context cho CTU kế tiếp.
   - **`--mode=fast` (`FlatEncCu`):** tìm kiếm CU/PU/TU phẳng 0-heap dùng `FixedPointRdCost`, `quantFixedPointRdoq` và `StaticRateEstimator` (`0` `float`, `0` `CabacRdState`, bỏ qua `countCtuBits`); công bố kết quả thắng trực tiếp vào mô hình ảnh.
3. Sau khi chốt các CTU, GOP chạy Deblocking hai lượt dọc/ngang, rồi chạy SAO (`runInLoopFilters` cho `exact` hoặc `runInLoopFiltersFast` fixed-point không CABAC cho `fast`).
4. Slice xuất cú pháp CTU bằng `CABACWriter` + `BinEncoder` (chạy duy nhất 1 lượt ở `--mode=fast`). GOP đóng gói access unit Annex B và trả kết quả cho App ghi tệp.

## 3. Quy ước đặt tên

- **Repo và thư mục:** `edabk-hevc`
- **Tên dự án trong tài liệu:** `EDABK HEVC`
- **Các target build:** `CommonLib`, `EncoderLib`, `EncApp`, `ModelTests` (bố cục theo VTM; macro/tùy chọn riêng dùng tiền tố `EDABK_HEVC_` hoặc `EDABK_`, ví dụ `EDABK_ENABLE_BENCH_COUNTERS`, `EDABK_BENCH_*`).
- **Đặt tên module & chế độ:** Dùng tên mô tả đúng bản chất kỹ thuật (`FlatEncCu`, `FixedPointQuant`, `StaticRateEstimator`, `EncMode::Exact` / `EncMode::Fast`), tránh tên mang tính tiếp thị.
- Giữ tên `HM` ở những chỗ mô tả nguồn gốc hoặc bản đối chiếu `HM-20.0`.

## 4. Build và Kiểm chứng

Cấu hình, build `EncApp` + `ModelTests` và chạy hồi quy (`ModelTests` + `CliIoRegression`) bằng CMake + Ninja từ gốc `edabk-hevc/`:

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build -j4
ctest --test-dir build --output-on-failure
```

Binary đầu ra nằm trong `build/bin/`. Để đo tải phần cứng (`TU/CTU`, `max TU/CTU`, `RDOQ/CTU`, `CABAC_est/CTU`, `estBit/CTU`), luôn dùng một thư mục build tách riêng với `-DEDABK_ENABLE_BENCH_COUNTERS=ON` để bản Release chính giữ `0` overhead.

### Các bộ kiểm chứng trong `test/`

| Script / CTest | Mục đích |
| --- | --- |
| `ctest` (`ModelTests` + `CliIoRegression` qua `test/test_cli_io.py`) | Hồi quy unit test C++17 và CLI/I/O (gồm các ca `--mode=exact` và `--mode=fast` giải mã bằng `TAppDecoderStatic`), chạy trên cả **Release** và **Debug ASan/UBSan**. |
| `test/verify_standalone_all_intra.py` | Đối chiếu bit-exact 6 ca nhanh (`str.bin`, `rec.yuv`, giải mã HM) giữa `--mode=exact` và `HM-20.0`. |
| `test/verify_hm_matrix.py` | Ma trận đối chiếu mở rộng (`QP 0..51`, hình học CU/TU, tổ hợp cờ công cụ, ca biên/stress) cho `--mode=exact` vs `HM-20.0`. |
| `test/benchmark_edabk.py` | Benchmark chuẩn đo FPS, RAM đỉnh, BD-rate (`--mode=fast` vs `--mode=exact` và `libx265`), tải phần cứng và xác minh giải mã `TAppDecoderStatic` khớp 100% từng byte `rec.yuv` trên `quick_9f`, `screen_content_9f` và `full_90f`. |

Quy tắc kiểm chứng cho mọi thay đổi ảnh hưởng đến encoder (khớp `VER-01` trong [docs/PROJECT_SPEC.md](docs/PROJECT_SPEC.md)):

- **`--mode=exact`:** Đối chiếu bit-exact với bản build sạch `../HM/` (`ecca89f`) trên cùng cấu hình và đầu vào (`str.bin`, `rec.yuv` trùng từng byte và giải mã `TAppDecoder` khớp `rec.yuv`).
- **`--mode=fast`:** Mọi bitstream phải giải mã bằng `TAppDecoderStatic` khớp **100% từng byte** `rec.yuv`, sạch Debug ASan/UBSan (bao gồm `QP = 0` và `QP = 51`), không đưa `float`/`double`/heap/CABAC vào đường nóng CTU.
- Khi báo cáo kết quả, ghi rõ chuỗi thử nghiệm (độ phân giải, số frame), các mức QP, các bản build/cờ đã chạy, lưu báo cáo tại `docs/reports/` không chứa đường dẫn máy cục bộ, và nêu rõ phần hoặc cấu hình còn chưa kiểm chứng.
