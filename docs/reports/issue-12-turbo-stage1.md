# Báo cáo Issue #12 — Nấc 1 (`--mode=turbo`: Fixed-point 64-bit `RdCost` + Integer `DZQ + SDH`)

- **GitHub Issue:** [#12 — turbo Pha 2: Fixed-point RdCost + Quant số nguyên (DZQ + SDH)](https://github.com/ngvanhoi/edabk-hevc/issues/12)
- **Nhánh phát triển:** `feat/issue-12-turbo-fixedpoint-quant` (tách từ mốc `#11 Stage 2` `102ce88`, sẵn sàng để duyệt chốt Nấc 1 hoặc mở tiếp Nấc 2 `Fast-Int-RDOQ`)

---

## 1. Thiết kế Fixed-point `RdCost` & Quant số nguyên

### Đặc tả điểm cố định 64-bit (`FixedPointRdCost`)
Toàn bộ đường `--mode=turbo` được chuyển sang số học nguyên 64-bit thông qua các bảng `constexpr` tra theo `qp ∈ [0..51]` tại [RdCost.h](../../source/Lib/CommonLib/RdCost.h):

| Hằng số / Hàm | Định dạng Q | Công thức gốc HM | Cận trên worst-case (CTU 64×64 8-bit) |
|---|---|---|---|
| `kLambdaQ16[52]` (`uint64_t`) | `Q16` (`<< 16`) | `round(0.57 * 2^((qp - 12)/3) * 2^16)` | Max `qp=51`: `306,016,420` |
| `kSqrtLambdaQ12[52]` (`uint32_t`) | `Q12` (`<< 12`) | `round(sqrt(0.57 * 2^((qp - 12)/3)) * 2^12)` | Max `qp=51`: `279,893` |
| `kChromaWeightQ12[52]` (`uint32_t`) | `Q12` (`<< 12`) | `round(2^((qp - qpc) / 3) * 2^12)` | Max `qp=51`: `16,384` (`4.0×`) |
| `calcRdCostQ16(bits, dist, qp)` | `Q16` (`uint64_t`) | `(uint64_t(dist) << 16) + uint64_t(bits) * lambdaQ16(qp)` | `dist=8e8, bits=2e5, qp=51` ⇒ `5.24e13 << 2^64 - 1` (0 tràn số) |
| `calcRmdCostQ12(had, modeBits, qp)` | `Q12` (`uint64_t`) | `(uint64_t(had) << 12) + uint64_t(modeBits) * sqrtLambdaQ12(qp)` | Tránh hoàn toàn `std::sqrt` ở RMD |
| `calcWeightedSse(...)` | `Q12` làm tròn | `(uint64_t(sse) * chromaWeightQ12(qp) + 2048) >> 12` | Sai lệch `< 0.05%` so với `Double` ở `ModelTests` |

### Thay đổi kiến trúc & Quant số nguyên
| Tệp | Nội dung chính |
|---|---|
| [RdCost.h](../../source/Lib/CommonLib/RdCost.h) | Bổ sung `namespace FixedPointRdCost` (giữ nguyên 100% lớp `RdCost` dấu phẩy động cho `--mode=exact`). |
| [TurboEncCu.h](../../source/Lib/EncoderLib/TurboEncCu.h), [TurboEncCu.cpp](../../source/Lib/EncoderLib/TurboEncCu.cpp) | Gỡ bỏ `m_rdCost`, toàn bộ `Double` / `MAX_DOUBLE`, lời gọi `m_trQuant.selectLambda(compID)` và lời gọi `CABACWriter::estBit(...)` trước `forwardBlock`; dùng 100% `uint64_t` `FixedPointRdCost` và khẳng định `!m_trQuant.useRDOQ() && !m_trQuant.useRDOQTS()`. Kiểm tra grep xác nhận `0` token `float`/`double`/`Double`/`std::pow`/`std::sqrt`. |
| [EncLib.cpp](../../source/Lib/EncoderLib/EncLib.cpp) | Với `EncMode::Turbo`: truyền `useRDOQ = false`, `useRDOQTS = false` vào `trQuant.init(...)`, khởi tạo `TurboEncCu(m_impl->trQuant, true)`, và bỏ cập nhật `rdCost` / `trQuant.setLambdas` (giữ `slice.lambdas` cho SAO cho tới Issue `#13`). |
| [ModelTests.cpp](../../source/App/ModelTests/ModelTests.cpp) | Thêm `testTurboFixedPointRdCostTables()` kiểm tra toàn bộ 52 mức `QP ∈ [0..51]` đối chiếu công thức `double`, biên không tràn 64-bit và `calcWeightedSse`. |
| `Quant.h`, `Quant.cpp` | **Giữ nguyên 100% không sửa** — `TurboEncCu` dùng thẳng đường `Quant::quantScalar` + `signBitHidingHDQ` (`iAdd = 171 << (iQBits - 9)`, `0` `double`, `0` phụ thuộc CABAC). |

---

## 2. Kết quả thử nghiệm A/B Deadzone Offset (so với `exact`)

Trước khi chốt giữ nguyên `Quant.cpp`, đã đo A/B 4 giá trị Intra deadzone offset `{85, 128, 171, 213}` (trên thang `/512`) qua 4 QP `{22, 27, 32, 37}`:

| Deadzone Offset | `quick_9f` BD-Y | `quick_9f` BD-YUV | `BasketballDrillText` BD-Y | `BasketballDrillText` BD-YUV | Nhận xét |
|---:|---:|---:|---:|---:|---|
| `85/512` (`1/6`) | +13.05% | +13.01% | +11.50% | +12.25% | Vùng deadzone rộng — cắt hệ số quá tay, mất chi tiết |
| `128/512` (`1/4`) | +9.41% | +9.08% | +8.49% | +8.67% | Cải thiện so với `85` nhưng vẫn kém rõ `171` |
| **`171/512` (`1/3`, mặc định HM)** | **+7.92%** | **+7.19%** | **+7.13%** | **+6.88%** | **Điểm cực tiểu lồi tốt nhất trên mọi clip** |
| `213/512` (`5/12`) | +9.17% | +7.92% | +8.39% | +7.63% | Vùng deadzone hẹp — giữ quá nhiều nhiễu tần số cao, phình bitrate |

---

## 3. Kết quả Benchmark Chính thức (`exact` → `#11 Stage 2` → `#12 Stage 1`, 1T, QP 32 & BD-rate 4 QP)

Tham chiếu từ [issue-08-benchmark-baseline.md](./issue-08-benchmark-baseline.md) và [issue-11-turbo-stage2.md](./issue-11-turbo-stage2.md) trên cùng tập clip:
- **`quick_9f` (trung bình 4 clip tự nhiên):** `x265-slow (1T)` = **`+8.30%` BD-Y** (`+8.84%` YUV), `x265-medium (1T)` = **`+13.26%` BD-Y** (`+13.03%` YUV).

### Bộ 4 clip tự nhiên (`quick_9f`)

| Clip | Cấu hình | QP32 FPS | Tăng tốc | QP32 RAM (MiB) | BD-Y vs exact | BD-YUV vs exact | avg TU/CTU | max TU/CTU | RDOQ/CTU | CABAC_est/CTU | estBit/CTU |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| `FourPeople_720p60` | `exact` | 0.46 | 1.00× | 50.7 | +0.00% | +0.00% | 7411.1 | 8711 | 7411.1 | 15924.5 | 7411.1 |
| `FourPeople_720p60` | `#11 Stage 2` | 1.37 | 2.98× | 49.3 | +3.22% | +3.09% | 1027.1 | 2020 | 1027.1 | 6430.3 | 1027.1 |
| `FourPeople_720p60` | **`#12 Stage 1`** | **1.71** | **3.72×** | **49.3** | **+7.14%** | **+6.42%** | **1062.2** | **2032** | **0.0** | **6703.6** | **0.0** |
| `KristenAndSara_720p60` | `exact` | 0.49 | 1.00× | 50.2 | +0.00% | +0.00% | 7294.9 | 8765 | 7294.9 | 15823.8 | 7294.9 |
| `KristenAndSara_720p60` | `#11 Stage 2` | 1.67 | 3.41× | 48.8 | +3.52% | +3.52% | 792.0 | 2024 | 792.0 | 4797.6 | 792.0 |
| `KristenAndSara_720p60` | **`#12 Stage 1`** | **1.97** | **4.02×** | **48.6** | **+7.52%** | **+7.15%** | **821.3** | **2024** | **0.0** | **5022.0** | **0.0** |
| `PedestrianArea_1080p25` | `exact` | 0.24 | 1.00× | 104.5 | +0.00% | +0.00% | 7639.2 | 8548 | 7639.2 | 16627.2 | 7639.2 |
| `PedestrianArea_1080p25` | `#11 Stage 2` | 0.72 | 3.00× | 99.0 | +3.21% | +2.98% | 972.1 | 2000 | 972.1 | 5911.8 | 972.1 |
| `PedestrianArea_1080p25` | **`#12 Stage 1`** | **0.87** | **3.62×** | **99.8** | **+8.68%** | **+7.87%** | **1018.5** | **2016** | **0.0** | **6229.0** | **0.0** |
| `Tractor_1080p25` | `exact` | 0.20 | 1.00× | 109.0 | +0.00% | +0.00% | 7727.5 | 8553 | 7727.5 | 16765.5 | 7727.5 |
| `Tractor_1080p25` | `#11 Stage 2` | 0.48 | 2.40× | 99.8 | +1.89% | +1.67% | 1603.5 | 2032 | 1603.5 | 10615.4 | 1603.5 |
| `Tractor_1080p25` | **`#12 Stage 1`** | **0.61** | **3.05×** | **100.4** | **+8.34%** | **+7.30%** | **1610.4** | **2036** | **0.0** | **10690.4** | **0.0** |
| **Trung bình 4 clip** | **`#12 Stage 1`** | — | **3.05–4.02×** | **-1.4 đến -8.6 MiB** | **+7.92%** | **+7.19%** | **821–1610** | **2016–2036** | **0.0** | **5022–10690** | **0.0** |

### Chuỗi Screen Content JCT-VC Class F (`screen_content_9f`)

| Clip | Cấu hình | QP32 FPS | Tăng tốc | QP32 RAM (MiB) | BD-Y vs exact | BD-YUV vs exact | avg TU/CTU | max TU/CTU | RDOQ/CTU | CABAC_est/CTU | estBit/CTU |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| `BasketballDrillText_832x480_50` | `exact` | 0.94 | 1.00× | 25.9 | +0.00% | +0.00% | 7606.3 | 9037 | 7606.3 | 16115.3 | 7606.3 |
| `BasketballDrillText_832x480_50` | `#11 Stage 2` | 2.38 | 2.53× | 25.5 | +3.59% | +3.72% | 1321.0 | 2044 | 1321.0 | 8456.4 | 1321.0 |
| `BasketballDrillText_832x480_50` | **`#12 Stage 1`** | **3.15** | **3.35×** | **25.6** | **+7.13%** | **+6.88%** | **1391.2** | **2076** | **0.0** | **8983.3** | **0.0** |

---

## 4. Kết quả kiểm chứng sau chỉnh sửa mã cuối cùng

| Bộ kiểm | Cấu hình build | Kết quả | Chi tiết |
|---|---|---|---|
| Kiểm tra không dùng dấu phẩy động | `grep` trên `TurboEncCu.{h,cpp}` | **Đạt (`0` kết quả)** | Không còn `Double`/`double`/`float`/`MAX_DOUBLE`/`std::pow`/`std::sqrt` |
| `ctest` (`ModelTests` + `CliIoRegression`) | Release (`-DCMAKE_BUILD_TYPE=Release`) | **2 / 2 Passed** | `ModelTests: ALL PASSED` (`0.25s`, gồm `testTurboFixedPointRdCostTables`); `CliIoRegression`: **138 / 138 Passed** (`1.93s`) |
| `ctest` (`ModelTests` + `CliIoRegression`) | Debug + ASan/UBSan | **2 / 2 Passed** | `ModelTests: ALL PASSED` (`6.02s`); `CliIoRegression`: **138 / 138 Passed** (`17.57s`), `0` lỗi sanitizer/tràn số |
| [verify_standalone_all_intra.py](../../test/verify_standalone_all_intra.py) | Release (`--mode=exact` vs HM 20.0) | **6 / 6 PASS** | `str.bin`, `rec.yuv`, `TAppDecoderStatic` khớp từng byte |
| [verify_hm_matrix.py](../../test/verify_hm_matrix.py) | Release (`--mode=exact` vs HM 20.0) | **218 / 218 PASS** (`0` FAIL) | `QP_SWEEP: 52/52`, `CU_TU_MATRIX: 56/56`, `TOOL_FLAGS_96: 96/96`, `EDGE_STRESS: 14/14` + `1 EXPECTED_HM_REJECT` (`P3-EDGE-06`) |
| [benchmark_edabk.py](../../test/benchmark_edabk.py) (`quick_9f` + `screen_content_9f`) | Release + Stats build | **20 / 20 HM Decode EXACT** | Mọi ca `turbo` (5 clip × 4 QP) giải mã bằng `TAppDecoderStatic` khớp 100% từng byte `rec.yuv`; `rdoq_calls == 0` và `cabac_estbit_calls == 0` trên toàn bộ 20 ca |

---

## 5. Tóm tắt đánh đổi để chọn hướng tiếp theo cho #12

- **Lựa chọn A — Chốt `#12` tại Nấc 1 (`DZQ + SDH`) và sang `#13`:**
  - Tải phần cứng Quant đạt mức **tối giản tuyệt đối**: `0` `float`/`double`, `0` `RDOQ`, `0` `CABAC_estBit`, mạch 1-pass II=1 (`1 nhân + 1 cộng + 1 dịch` + `signBitHidingHDQ`).
  - Hiệu năng CPU đạt **`3.05×–4.02×`** so với `exact`, chất lượng nén **`+7.92%` BD-Y** (`quick_9f`) / **`+7.13%`** (Class F) — **vẫn vượt `x265-slow` (`+8.30%`) và `x265-medium` (`+13.26%`)**, nhưng **vượt trần `+5%` ban đầu của M1** (`#11 Stage 2` là `+2.96%`, riêng việc bỏ RDOQ tốn `+4.96%`).
- **Lựa chọn B — Mở Nấc 2 (`Fast-Int-RDOQ` không float, không CABAC `estBit`):**
  - Thiết kế RDOQ số nguyên thuần dùng bảng ước lượng bit cố định (dùng chung sang `#13`, vẫn giữ `CABAC_estBit = 0` và `0 float/double`) để kéo BD-Y tổng về sát mốc **`~+4.0%..+5.0%`** với chi phí thêm LUT/DSP mức vừa phải trên HLS.
