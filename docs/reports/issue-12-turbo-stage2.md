# Báo cáo Issue #12 — Nấc 2 (`--mode=turbo`: `Fast-Int-RDOQ` số nguyên thuần & `TurboRateTable`)

- **GitHub Issue:** [#12 — turbo Pha 2: Fixed-point RdCost + Quant số nguyên (DZQ + SDH)](https://github.com/ngvanhoi/edabk-hevc/issues/12)
- **Nhánh phát triển:** `feat/issue-12-turbo-fixedpoint-quant` (nối tiếp mốc Stage 1 `548f9aa`, sẵn sàng để duyệt gộp vào `main` và đóng Issue #12)

---

## 1. Thiết kế `Fast-Int-RDOQ` & Vá lỗi Nấc 1

### Hai điểm vá từ rà soát Nấc 1
1. **`source/Lib/CommonLib/Quant.cpp` (dòng 264):** Sửa `(quantisedMagnitude << iQBits)` thành `(Int64(quantisedMagnitude) << iQBits)` trong `Quant::quantScalar` để tránh tràn dịch trái 32-bit có dấu ở `QP = 0..6` khi biên độ lớn.
2. **`docs/reports/issue-12-turbo-stage1.md`:** Chỉnh lại mô tả vật lý bị đảo giữa `85/512` (deadzone rộng) và `213/512` (deadzone hẹp) trong bảng A/B.

### Thiết kế `TurboRateTable` & `quantFastIntRdoq` ([TurboQuant.h](../../source/Lib/CommonLib/TurboQuant.h), [TurboQuant.cpp](../../source/Lib/CommonLib/TurboQuant.cpp))
| Thành phần | Thiết kế số nguyên thuần (0 `float`/`double`, 0 `CABACWriter::estBit`) |
|---|---|
| `TurboRateTable` | Khởi tạo 1 lần mỗi khi đổi `slice.sliceQp` bằng `Ctx::init(I_SLICE, qp)` (pure integer `BinProbModel::getEntropyBits`), cung cấp sẵn bảng Q15 (`32768 = 1 bit`) cho `blockCbpBits`, `sigCoeffGroupBits`, `sigFlagBits[44]`, `lastXBits`/`lastYBits` (`4×4..32×32`), `greaterOneBits`, `levelAbsBits` — **dùng chung trực tiếp cho `TurboRateEst` ở Issue `#13`**. |
| Hằng số R-D bất biến theo `cQP.rem` | Sau khi chuẩn hóa sai số về `(err >> qBits8)^2`, hệ số chi phí bit `kRdoqLambdaPerBit[rem] = {5977, 5950, 5836, 5887, 5883, 5857}` và hệ số SDH `kSdhRdFactor[rem] = {2807, 2820, 2875, 2850, 2852, 2865}` hoàn toàn **chỉ phụ thuộc `cQP.rem ∈ [0..5]`** (bất biến theo `cQP.per`, Luma/Chroma, cỡ TU và TransformSkip). |
| Bước A — Thoát sớm TU toàn 0 | Quét ngược tìm `iLastScanPos` đầu tiên có `|c| * qScale >= 2^(iQBits - 1)`. Nếu không có (`43.3%–62.0%` TU thử ở QP 32), gán 0 và thoát ngay **trước khi khởi tạo mảng tạm và không tăng `RDOQ_calls`**. |
| Bước B–D — Lõi `Fast-Int-RDOQ` + RD-SDH | Chạy quét ngược CG 4×4 dùng số học `int64_t` (`kMaxRdoqCost = INT64_MAX/4`), tối ưu `level`, zero-CG, vị trí `last`/`CBF=0`, và `RD-SDH` số nguyên thuần tại [TrQuant.cpp](../../source/Lib/CommonLib/TrQuant.cpp) (`forwardBlockTurbo`) + [TurboEncCu.cpp](../../source/Lib/EncoderLib/TurboEncCu.cpp). |

---

## 2. Kết quả Benchmark Chính thức (`exact` → `#11 Stage 2` → `#12 Stage 1 DZQ` → `#12 Stage 2 Fast-Int-RDOQ`, 1T)

Tham chiếu [issue-08-benchmark-baseline.md](./issue-08-benchmark-baseline.md): trên `quick_9f`, `x265-slow (1T)` = **`+8.30%` BD-Y** (`+8.84%` YUV), `x265-medium (1T)` = **`+13.26%` BD-Y** (`+13.03%` YUV).

### Bộ 4 clip tự nhiên (`quick_9f`, QP 32 & BD-rate 4 QP `{22, 27, 32, 37}`)

| Clip | Giai đoạn | QP32 FPS | Tăng tốc | QP32 RAM | BD-Y vs exact | BD-YUV vs exact | avg TU/CTU | max TU/CTU | RDOQ/CTU | Thoát sớm TU 0 | CABAC_est/CTU | estBit/CTU |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| `FourPeople_720p60` | `exact` | 0.46 | 1.00× | 50.8 M | +0.00% | +0.00% | 7411.1 | 8711 | 7411.1 | — | 15924.5 | 7411.1 |
| `FourPeople_720p60` | `#11 Stage 2` | 1.37 | 2.98× | 49.3 M | +3.22% | +3.09% | 1027.1 | 2020 | 1027.1 | — | 6430.3 | 1027.1 |
| `FourPeople_720p60` | `#12 Stage 1 (DZQ)` | 1.71 | 3.72× | 49.3 M | +7.14% | +6.42% | 1062.2 | 2032 | 0.0 | — | 6703.6 | 0.0 |
| `FourPeople_720p60` | **`#12 Stage 2`** | **1.54** | **3.35×** | **49.1 M** | **+3.88%** | **+3.05%** | **1035.6** | **2016** | **499.2** | **51.8%** | **6492.3** | **0.0** |
| `KristenAndSara_720p60` | `exact` | 0.49 | 1.00× | 50.1 M | +0.00% | +0.00% | 7294.9 | 8765 | 7294.9 | — | 15823.8 | 7294.9 |
| `KristenAndSara_720p60` | `#11 Stage 2` | 1.67 | 3.41× | 48.8 M | +3.52% | +3.52% | 792.0 | 2024 | 792.0 | — | 4797.6 | 792.0 |
| `KristenAndSara_720p60` | `#12 Stage 1 (DZQ)` | 1.97 | 4.02× | 48.6 M | +7.52% | +7.15% | 821.3 | 2024 | 0.0 | — | 5022.0 | 0.0 |
| `KristenAndSara_720p60` | **`#12 Stage 2`** | **1.83** | **3.73×** | **48.7 M** | **+3.98%** | **+3.46%** | **800.3** | **2008** | **374.1** | **53.3%** | **4857.4** | **0.0** |
| `PedestrianArea_1080p25` | `exact` | 0.24 | 1.00× | 104.5 M | +0.00% | +0.00% | 7639.2 | 8548 | 7639.2 | — | 16627.2 | 7639.2 |
| `PedestrianArea_1080p25` | `#11 Stage 2` | 0.72 | 3.00× | 99.0 M | +3.21% | +2.98% | 972.1 | 2000 | 972.1 | — | 5911.8 | 972.1 |
| `PedestrianArea_1080p25` | `#12 Stage 1 (DZQ)` | 0.87 | 3.62× | 99.8 M | +8.68% | +7.87% | 1018.5 | 2016 | 0.0 | — | 6229.0 | 0.0 |
| `PedestrianArea_1080p25` | **`#12 Stage 2`** | **0.84** | **3.50×** | **99.3 M** | **+4.04%** | **+2.99%** | **969.8** | **2016** | **368.9** | **62.0%** | **5890.4** | **0.0** |
| `Tractor_1080p25` | `exact` | 0.21 | 1.00× | 108.9 M | +0.00% | +0.00% | 7727.5 | 8553 | 7727.5 | — | 16765.5 | 7727.5 |
| `Tractor_1080p25` | `#11 Stage 2` | 0.48 | 2.29× | 99.8 M | +1.89% | +1.67% | 1603.5 | 2032 | 1603.5 | — | 10615.4 | 1603.5 |
| `Tractor_1080p25` | `#12 Stage 1 (DZQ)` | 0.61 | 2.90× | 100.4 M | +8.34% | +7.30% | 1610.4 | 2036 | 0.0 | — | 10690.4 | 0.0 |
| `Tractor_1080p25` | **`#12 Stage 2`** | **0.54** | **2.57×** | **99.9 M** | **+1.79%** | **+2.01%** | **1602.5** | **2024** | **905.8** | **43.5%** | **10605.6** | **0.0** |
| **Trung bình 4 clip** | **`#12 Stage 2`** | — | **2.57–3.73×** | **-1.4 đến -9.0 MiB** | **+3.42%** | **+2.88%** | **800–1603** | **2008–2024** | **369–906** | **43.5–62.0%** | **4857–10606** | **0.0** |

### Chuỗi Screen Content JCT-VC Class F (`screen_content_9f`, 1T)

| Clip | Giai đoạn | QP32 FPS | Tăng tốc | QP32 RAM | BD-Y vs exact | BD-YUV vs exact | avg TU/CTU | max TU/CTU | RDOQ/CTU | Thoát sớm TU 0 | CABAC_est/CTU | estBit/CTU |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| `BasketballDrillText_832x480_50` | `exact` | 0.97 | 1.00× | 26.0 M | +0.00% | +0.00% | 7606.3 | 9037 | 7606.3 | — | 16115.3 | 7606.3 |
| `BasketballDrillText_832x480_50` | `#11 Stage 2` | 2.38 | 2.45× | 25.5 M | +3.59% | +3.72% | 1321.0 | 2044 | 1321.0 | — | 8456.4 | 1321.0 |
| `BasketballDrillText_832x480_50` | `#12 Stage 1 (DZQ)` | 3.15 | 3.25× | 25.6 M | +7.13% | +6.88% | 1391.2 | 2076 | 0.0 | — | 8983.3 | 0.0 |
| `BasketballDrillText_832x480_50` | **`#12 Stage 2`** | **2.68** | **2.76×** | **25.7 M** | **+3.95%** | **+4.22%** | **1328.0** | **2044** | **753.3** | **43.3%** | **8508.2** | **0.0** |

---

## 3. Nhận xét cốt lõi về hiệu quả Stage 2
1. **Gỡ gần như toàn bộ lợi thế RDOQ của HM mà 0 `float` và 0 `CABAC_estBit`:** Trên 4 clip tự nhiên, `Fast-Int-RDOQ` kéo BD-Y từ `+7.92%` về **`+3.42%`** (`+2.88%` BD-YUV) — chỉ chênh **`+0.46%`** BD-Y (`+0.07%` BD-YUV) so với RDOQ `double` dùng ngữ cảnh CABAC động (`+2.96%` ở `#11 Stage 2`), đồng thời đứng cách rất an toàn dưới trần `+5%` và vượt xa `x265-slow` (`+8.30%`).
2. **Nhanh hơn cả `#11 Stage 2` dùng `QuantRDOQ`:** Đạt **`2.57×–3.73×`** so với `exact` (và **`2.76×`** trên Class F) nhờ loại bỏ số dấu phẩy động, bỏ hoàn toàn `CABACWriter::estBit()`, và bỏ qua **43.3%–62.0%** số TU toàn 0 trước khi vào RDOQ.
3. **Nền sẵn cho Issue `#13`:** Toàn bộ `TurboRateTable` đã tách độc lập khỏi `BinEncoder`/`CABACWriter`, sẵn sàng để Issue `#13` thay nốt `CABAC_est/CTU` (`~4.9k–10.6k`) xuống **`0.0`**.

---

## 4. Kết quả kiểm chứng sau chỉnh sửa mã cuối cùng

| Bộ kiểm | Cấu hình build | Kết quả | Chi tiết |
|---|---|---|---|
| Kiểm tra không dùng dấu phẩy động | `grep` trên `TurboEncCu.{h,cpp}` & `TurboQuant.{h,cpp}` | **Đạt (`0` kết quả)** | Không còn `Double`/`double`/`float`/`MAX_DOUBLE`/`std::pow`/`std::sqrt` |
| `ctest` (`ModelTests` + `CliIoRegression`) | Release (`-DCMAKE_BUILD_TYPE=Release`) | **2 / 2 Passed** | `ModelTests: ALL PASSED` (`0.31s`, gồm `testTurboQuantFastIntRdoqAndQp0Ubsan` với ca `QP=0` & `QP=51`); `CliIoRegression`: **138 / 138 Passed** (`1.93s`) |
| `ctest` (`ModelTests` + `CliIoRegression`) | Debug + ASan/UBSan | **2 / 2 Passed** | `ModelTests: ALL PASSED` (`7.05s`); `CliIoRegression`: **138 / 138 Passed** (`17.78s`), `0` lỗi sanitizer/dịch bit/tràn số |
| [verify_standalone_all_intra.py](../../test/verify_standalone_all_intra.py) | Release (`--mode=exact` vs HM 20.0) | **6 / 6 PASS** | `str.bin`, `rec.yuv`, `TAppDecoderStatic` khớp từng byte |
| [verify_hm_matrix.py](../../test/verify_hm_matrix.py) | Release (`--mode=exact` vs HM 20.0) | **218 / 218 PASS** (`0` FAIL) | `QP_SWEEP: 52/52`, `CU_TU_MATRIX: 56/56`, `TOOL_FLAGS_96: 96/96`, `EDGE_STRESS: 14/14` + `1 EXPECTED_HM_REJECT` (`P3-EDGE-06`) |
| [benchmark_edabk.py](../../test/benchmark_edabk.py) (`quick_9f` + `screen_content_9f`) | Release + Stats build | **20 / 20 HM Decode EXACT** | Toàn bộ 20 ca `turbo` (5 clip × 4 QP) giải mã bằng `TAppDecoderStatic` khớp 100% `rec.yuv`; `cabac_estbit_calls == 0` trên cả 20 ca |
