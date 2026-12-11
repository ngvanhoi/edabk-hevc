# Báo cáo Issue #13 — Tách CABAC (`TurboRateEst`) & SAO Số Nguyên Cố Định (Chốt Golden Model M1)

- **GitHub Issue:** [#13 — turbo Pha 3: Tách CABAC (TurboRateEst) + Fixed-point SAO (Golden Model mức thuật toán)](https://github.com/ngvanhoi/edabk-hevc/issues/13)
- **Nhánh phát triển:** `feat/issue-13-turbo-rateest-sao` (tách từ `main` `70a2a33` sau khi gộp `#12`, sẵn sàng để duyệt gộp vào `main` và đóng Issue `#13`)

---

## 1. Thiết kế & Thay đổi Kiến trúc

Mục tiêu của Issue `#13` là cắt đứt hoàn toàn mọi tham chiếu tới `CABACWriter`, `BinEncoder`, `CabacRdState` và phép tính `double` trong cả vòng RDO CU/TU lẫn bộ lọc vòng SAO của `--mode=turbo` — đưa `CABAC_est/CTU` và `CABAC_estBit/CTU` về **`0.0`**, chỉ chạy `CABACWriter` thật đúng 1 lượt khi ghi bitstream (`encodeSlice`).

| Tệp | Thay đổi chính |
|---|---|
| [TurboQuant.h](../../source/Lib/CommonLib/TurboQuant.h), [TurboQuant.cpp](../../source/Lib/CommonLib/TurboQuant.cpp) | Bổ sung 8 bảng Q15 tĩnh vào `TurboRateTable::initForIntraQp(qp)`: `splitFlagBits[3][2]`, `partSizeBits[2]`, `intraLumaPredModeBits[2]`, `intraChromaPredModeBits[2]`, `transSubdivFlagBits[3][2]`, `transformSkipBits[2][2]`, `saoMergeBits[2]`, `saoTypeIdxBits[2]`. |
| [RdCost.h](../../source/Lib/CommonLib/RdCost.h) | Bổ sung `FixedPointRdCost::calcRdCostFracBitsQ16` và `calcRmdCostFracBitsQ12` nhận trực tiếp số bit Q15 phân số (`0 float/double`). |
| [TurboRateEst.h](../../source/Lib/EncoderLib/TurboRateEst.h), [TurboRateEst.cpp](../../source/Lib/EncoderLib/TurboRateEst.cpp), [CMakeLists.txt](../../source/Lib/EncoderLib/CMakeLists.txt) | Mô-đun ước lượng bit số nguyên Q15 thuần, không heap, không đệ quy, không include `CABACWriter.h` / `BinEncoder.h`; ước lượng cho `split_flag`, 35 Luma mode, 5 Chroma mode, RQT subdiv/CBF, `codeCoeffLevels` (kể cả RDOQ-SDH & ExGolomb), và tham số SAO (`SAO_MODE_OFF`, `EO`, `BO`, `MERGE`). |
| [EncSlice.h](../../source/Lib/EncoderLib/EncSlice.h), [EncSlice.cpp](../../source/Lib/EncoderLib/EncSlice.cpp) | Thêm `CtuCompressor::usesCabacRdState()`; khi `false` (`TurboEncCu`), `EncSlice::compressSlice` bỏ qua `CABACWriter::initCtxModels`, tải `CabacRdState` và `countCtuBits`. |
| [TurboEncCu.h](../../source/Lib/EncoderLib/TurboEncCu.h), [TurboEncCu.cpp](../../source/Lib/EncoderLib/TurboEncCu.cpp) | Gỡ bỏ `#include "BinEncoder.h"`, `#include "CABACWriter.h"`, `loadCabac`/`storeCabac`/`copyCabac` và mọi trạng thái CABAC trong vòng CU/PU/TU; dùng `TurboRateEst` và `FixedPointRdCost::calcRdCostFracBitsQ16`/`calcRmdCostFracBitsQ12`. |
| [TypeDef.h](../../source/Lib/CommonLib/TypeDef.h), [EncSampleAdaptiveOffset.h](../../source/Lib/EncoderLib/EncSampleAdaptiveOffset.h), [EncSampleAdaptiveOffset.cpp](../../source/Lib/EncoderLib/EncSampleAdaptiveOffset.cpp) | Thêm `SAOBlkParam::operator[] const` và đường `processPictureTurbo` (`deriveOffsetsTurbo`, `estIterOffsetTurbo`, `deriveModeNewTurbo`, `deriveModeMergeTurbo`, `decideBlkParamsTurbo`) dùng 100% số học `int64_t` Q16 (`* 65536` thay cho dịch trái số âm tránh UB), đệm sẵn `m_reconParams` (`0` heap trong vòng lặp frame), không dùng `BitEstimator`/`CABACWriter`. |
| [EncGOP.h](../../source/Lib/EncoderLib/EncGOP.h), [EncGOP.cpp](../../source/Lib/EncoderLib/EncGOP.cpp), [EncLib.cpp](../../source/Lib/EncoderLib/EncLib.cpp) | Thêm `runInLoopFiltersTurbo`; với `EncMode::Turbo`, bỏ qua toàn bộ `std::pow`/`RdCost`/`trQuant.setLambdas`/`cabacRd.resize`, chỉ cập nhật `turboRateTable.initForIntraQp(cfg.qp)` khi đổi QP. |
| [ModelTests.cpp](../../source/App/ModelTests/ModelTests.cpp) | Thêm `testTurboRateEstAndFixedPointSao()` kiểm chứng `TurboRateEst` khớp `BitEstimator` tại `QP ∈ {0, 22, 32, 37, 51}` trên đủ syntax CU/TU/SAO và chạy đầu-cuối `EncMode::Turbo` bật SAO (`saoLcuBoundary = true/false`) ở `QP = 0..51`. |

---

## 2. Kết quả Tiến hóa Toàn M1 (`exact` → `#11` → `#12` → `#13`)

Tham chiếu [issue-08-benchmark-baseline.md](./issue-08-benchmark-baseline.md): trên `quick_9f`, `x265-slow (1T)` = **`+8.30%` BD-Y** (`+8.84%` YUV), `x265-medium (1T)` = **`+13.26%` BD-Y** (`+13.03%` YUV).

### Bộ 4 clip tự nhiên (`quick_9f`, 1T, QP 32 & BD-rate 4 QP `{22, 27, 32, 37}`)

| Clip | Giai đoạn | QP32 FPS | Tăng tốc | QP32 RAM | BD-Y vs exact | BD-YUV vs exact | avg TU/CTU | max TU/CTU | RDOQ/CTU | CABAC_est/CTU | estBit/CTU |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| `FourPeople_720p60` | `exact` | 0.47 | 1.00× | 51.1 M | +0.00% | +0.00% | 7411.1 | 8711 | 7411.1 | 15924.5 | 7411.1 |
| `FourPeople_720p60` | `#11 Stage 2` | 1.37 | 2.91× | 49.3 M | +3.22% | +3.09% | 1027.1 | 2020 | 1027.1 | 6430.3 | 1027.1 |
| `FourPeople_720p60` | `#12 Stage 2` | 1.54 | 3.28× | 49.1 M | +3.88% | +3.05% | 1035.6 | 2016 | 499.2 | 6492.3 | 0.0 |
| `FourPeople_720p60` | **`#13 (M1 Final)`** | **1.61** | **3.43×** | **49.1 M** | **+5.02%** | **+3.49%** | **1027.9** | **2032** | **493.2** | **0.0** | **0.0** |
| `KristenAndSara_720p60` | `exact` | 0.49 | 1.00× | 50.0 M | +0.00% | +0.00% | 7294.9 | 8765 | 7294.9 | 15823.8 | 7294.9 |
| `KristenAndSara_720p60` | `#11 Stage 2` | 1.67 | 3.41× | 48.8 M | +3.52% | +3.52% | 792.0 | 2024 | 792.0 | 4797.6 | 792.0 |
| `KristenAndSara_720p60` | `#12 Stage 2` | 1.83 | 3.73× | 48.7 M | +3.98% | +3.46% | 800.3 | 2008 | 374.1 | 4857.4 | 0.0 |
| `KristenAndSara_720p60` | **`#13 (M1 Final)`** | **2.01** | **4.10×** | **48.7 M** | **+5.00%** | **+4.03%** | **789.8** | **2028** | **370.6** | **0.0** | **0.0** |
| `PedestrianArea_1080p25` | `exact` | 0.24 | 1.00× | 104.9 M | +0.00% | +0.00% | 7639.2 | 8548 | 7639.2 | 16627.2 | 7639.2 |
| `PedestrianArea_1080p25` | `#11 Stage 2` | 0.72 | 3.00× | 99.0 M | +3.21% | +2.98% | 972.1 | 2000 | 972.1 | 5911.8 | 972.1 |
| `PedestrianArea_1080p25` | `#12 Stage 2` | 0.84 | 3.50× | 99.3 M | +4.04% | +2.99% | 969.8 | 2016 | 368.9 | 5890.4 | 0.0 |
| `PedestrianArea_1080p25` | **`#13 (M1 Final)`** | **0.89** | **3.71×** | **98.7 M** | **+5.18%** | **+3.42%** | **944.9** | **2000** | **361.9** | **0.0** | **0.0** |
| `Tractor_1080p25` | `exact` | 0.21 | 1.00× | 109.0 M | +0.00% | +0.00% | 7727.5 | 8553 | 7727.5 | 16765.5 | 7727.5 |
| `Tractor_1080p25` | `#11 Stage 2` | 0.48 | 2.29× | 99.8 M | +1.89% | +1.67% | 1603.5 | 2032 | 1603.5 | 10615.4 | 1603.5 |
| `Tractor_1080p25` | `#12 Stage 2` | 0.54 | 2.57× | 99.9 M | +1.79% | +2.01% | 1602.5 | 2024 | 905.8 | 10605.6 | 0.0 |
| `Tractor_1080p25` | **`#13 (M1 Final)`** | **0.57** | **2.71×** | **100.3 M** | **+1.92%** | **+2.33%** | **1592.0** | **2028** | **905.2** | **0.0** | **0.0** |
| **Trung bình 4 clip** | **`#13 (M1 Final)`** | — | **2.71–4.10×** | **-1.3 đến -8.7 MiB** | **+4.28%** | **+3.32%** | **790–1592** | **2000–2032** | **362–905** | **0.0** | **0.0** |

### Chuỗi Screen Content JCT-VC Class F (`screen_content_9f`, 1T)

| Clip | Giai đoạn | QP32 FPS | Tăng tốc | QP32 RAM | BD-Y vs exact | BD-YUV vs exact | avg TU/CTU | max TU/CTU | RDOQ/CTU | CABAC_est/CTU | estBit/CTU |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| `BasketballDrillText_832x480_50` | `exact` | 0.95 | 1.00× | 26.1 M | +0.00% | +0.00% | 7606.3 | 9037 | 7606.3 | 16115.3 | 7606.3 |
| `BasketballDrillText_832x480_50` | `#11 Stage 2` | 2.38 | 2.51× | 25.5 M | +3.59% | +3.72% | 1321.0 | 2044 | 1321.0 | 8456.4 | 1321.0 |
| `BasketballDrillText_832x480_50` | `#12 Stage 2` | 2.68 | 2.82× | 25.7 M | +3.95% | +4.22% | 1328.0 | 2044 | 753.3 | 8508.2 | 0.0 |
| `BasketballDrillText_832x480_50` | **`#13 (M1 Final)`** | **2.84** | **2.99×** | **25.6 M** | **+4.67%** | **+4.82%** | **1338.1** | **2088** | **755.8** | **0.0** | **0.0** |

**Ghi chú về mục tiêu tốc độ CPU vs chuẩn phần cứng FPGA:**
- Cả 3 tiêu chí lõi Golden Model cho FPGA đều đạt trọn vẹn: `0` `CABAC_est/CTU`, `0` `CABAC_estBit/CTU`, `0` `float`/`double`, `0` đệ quy, `0` cấp phát heap trong vòng nóng, `TU/CTU` giảm `4.9×–9.2×`, và BD-rate nằm gọn trong trần M1 **`≤ +5%`** (**`+4.28%` BD-Y / `+3.32%` BD-YUV** trên `quick_9f`, **`+4.67%` BD-Y / `+4.82%` BD-YUV** trên Class F — vượt xa `x265-slow` `+8.30%` và `x265-medium` `+13.26%`).
- Tốc độ thực tế 1T CPU đạt **`2.71×–4.10×`** so với `exact` (thay vì `5–10×`) vì toàn bộ mô hình tham chiếu vẫn giữ C++ scalar thuần không SIMD (`IntraPrediction`, `Transform`, `CalcHad`, `SSE`) để ánh xạ 1-1 sang HLS — chi phí tăng tốc tiếp theo trên CPU không nằm ở CABAC mà ở nhánh SIMD (không cần cho HLS).

---

## 3. Kết quả kiểm chứng sau chỉnh sửa mã cuối cùng

| Bộ kiểm | Cấu hình build | Kết quả | Chi tiết |
|---|---|---|---|
| Kiểm tra không dùng dấu phẩy động & CABAC | `grep` trên `TurboEncCu.{h,cpp}`, `TurboRateEst.{h,cpp}`, `TurboQuant.{h,cpp}` | **Đạt (`0` kết quả)** | Không còn `Double`/`double`/`float`/`MAX_DOUBLE`/`std::pow`/`std::sqrt`/`CABACWriter`/`BinEncoder`/`loadCabac`/`storeCabac`/`copyCabac` |
| `ctest` (`ModelTests` + `CliIoRegression`) | Release (`-DCMAKE_BUILD_TYPE=Release`) | **2 / 2 Passed** | `ModelTests: ALL PASSED` (`0.60s`, gồm `testTurboRateEstAndFixedPointSao`); `CliIoRegression`: **138 / 138 Passed** (`1.99s`) |
| `ctest` (`ModelTests` + `CliIoRegression`) | Debug + ASan/UBSan | **2 / 2 Passed** | `ModelTests: ALL PASSED` (`13.73s`); `CliIoRegression`: **138 / 138 Passed** (`18.22s`), `0` lỗi sanitizer/dịch bit/rò rỉ |
| [verify_standalone_all_intra.py](../../test/verify_standalone_all_intra.py) | Release (`--mode=exact` vs HM 20.0) | **6 / 6 PASS** | `str.bin`, `rec.yuv`, `TAppDecoderStatic` khớp từng byte |
| [verify_hm_matrix.py](../../test/verify_hm_matrix.py) | Release (`--mode=exact` vs HM 20.0) | **218 / 218 PASS** (`0` FAIL) | `QP_SWEEP: 52/52`, `CU_TU_MATRIX: 56/56`, `TOOL_FLAGS_96: 96/96`, `EDGE_STRESS: 14/14` + `1 EXPECTED_HM_REJECT` (`P3-EDGE-06`) |
| [benchmark_edabk.py](../../test/benchmark_edabk.py) (`quick_9f` + `screen_content_9f`) | Release + Stats build | **20 / 20 HM Decode EXACT** | Toàn bộ 20 ca `turbo` giải mã bằng `TAppDecoderStatic` khớp 100% `rec.yuv`; `cabac_est_calls == 0` và `cabac_estbit_calls == 0` trên toàn bộ 20 ca |
