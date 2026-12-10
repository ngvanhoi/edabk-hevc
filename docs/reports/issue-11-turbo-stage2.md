# Báo cáo Issue #11 — Nấc 2 (`--mode=turbo`: Min & Cheung 2015 + Tỉa `8×8 SIZE_NxN` & Chroma + Class F Screen Content)

- **GitHub Issue:** [#11 — turbo Pha 1: --mode=turbo, vòng CTU/CU phẳng 0-heap + RMD top-K + cắt nhánh RQT](https://github.com/ngvanhoi/edabk-hevc/issues/11)
- **Nhánh phát triển:** `feat/issue-11-turbo-stage1` (nối tiếp mốc Stage 1 `26938a0`, sẵn sàng để duyệt chốt Issue #11 và mở Issue #12)

---

## 1. Thiết kế Nấc 2 & Bài học thực nghiệm A/B

### Thay đổi chốt trong mã nguồn
| Tệp | Nội dung chính |
|---|---|
| [TurboEncCu.h](../../source/Lib/EncoderLib/TurboEncCu.h), [TurboEncCu.cpp](../../source/Lib/EncoderLib/TurboEncCu.cpp), [EncLib.cpp](../../source/Lib/EncoderLib/EncLib.cpp) | Dọn tham số thừa `fastUdiUseMpm` / `m_fastUdiUseMpm` và chuẩn hóa tên hàm nội bộ. Bổ sung bộ tiền phân tích cạnh ảnh gốc **Min & Cheung (IEEE TCSVT 2015)** hoàn toàn nội bộ CTU (`precomputeCtuEdgeMaps`, `computeBlockEdgeMetrics`, `shouldSkipCuSplitByEdge`) dùng 100% cộng/trừ/`std::abs`/dịch bit (`0` phép nhân, `0` `float`, `0` phụ thuộc liên CTU). |
| **Tỉa điểm nóng depth 3** | Trong `estIntraPredChroma`: chỉ rút xuống **2 mode (`DM + Planar/DC`)** ở CU **`8×8`** (giữ đủ 5 mode ở `16×16..64×64` để bảo vệ biên màu/chữ). Trong `getRmdCandidateCount`: giữ `K=3` cho PU `8×8`, rút **`K=2` cho `4×4` (`SIZE_NxN`)** và `16×16..64×64`. |
| **Ngưỡng & quy tắc Min & Cheung chốt (`C1`)** | Dùng đúng ngưỡng bài báo: `TH_l0 = 5120` (`>> 2*depth`) và `TH_g0 = {448, 704, 832, 1216}` (`>> depth`, nội suy tuyến tính số nguyên cho QP khác); chỉ áp dụng quyết định **`NonSplit`** để dừng chia CU (`depth < maxDiff`) hoặc bỏ qua `8×8 SIZE_NxN` (`depth == maxDiff`), vẫn đánh giá `SIZE_2Nx2N` ở mọi CU không biên để giữ trọn hiệu lực của dừng sớm `all-zero CU` và cắt ngang `splitCostSoFar >= parentCost`. |
| [benchmark_edabk.py](../../test/benchmark_edabk.py) | Mở rộng `--set screen_content_9f` để benchmark riêng chuỗi JCT-VC Class F `BasketballDrillText_832x480_50` (9 frame rải đều mỗi 50 frame). |

### Bài học từ quá trình đo A/B trước khi chốt
1. **Rút Chroma ở `≤16×16` vs chỉ `8×8` (bước 2A):** Rút xuống 2 mode ở cả `16×16` làm `BasketballDrillText` vọt từ `+2.40% → +3.18%` BD-Y (`+3.48%` YUV) vì chữ màu trên `16×16` cần mode hướng Chroma; giới hạn về đúng `8×8` + hạ `4×4 K=2` giữ hiệu quả giảm `max TU/CTU` sâu hơn (`2,436 → 2,020`).
2. **Vì sao không dùng `min(L) > 5120` làm điều kiện `Split` theo dạng `OR`:** Trên bộ 720p/1080p thật, 4 bộ lọc 2-tap `[1,0,-1]` trên toàn lưới `64×64` dễ vượt `5120` (`~1.25`/pixel) trên 83%–100% CTU; quy tắc `OR` khiến bộ mã hóa ép chia gần như mọi CU xuống `8×8 NxN` (`+53.05%` BD-Y trên 4 clip tự nhiên, `PedestrianArea +88.31%`).
3. **Vì sao không nới `TH_l0 = 16384` kèm bỏ `2Nx2N` ở `Split`:** Tuy hạ được `max TU/CTU` về `~1,840`, nhưng `TH_l0 = 16384` đóng băng `NonSplit` quá nhiều khối `32×32`/`16×16` (50–76%) và làm mất tác dụng của nhánh `all-zero` khi bỏ `2Nx2N`, đẩy BD-Y lên `+5.30%`. Chốt **`TH_l0 = 5120` + chỉ tỉa `NonSplit`** đạt điểm cân bằng Pareto tốt nhất trong ngân sách M1.

---

## 2. Kết quả Benchmark A/B (`exact → Stage 1 → Stage 2A → Stage 2B`)

### Bộ 4 clip tự nhiên (`quick_9f`, 1T, QP 32 & BD-rate 4 QP `{22, 27, 32, 37}`)

| Clip | Giai đoạn | QP32 FPS | Tăng tốc | QP32 RAM (MiB) | BD-Y vs exact | BD-YUV vs exact | avg TU/CTU | max TU/CTU | RDOQ/CTU | CABAC_est/CTU |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| `FourPeople_720p60` | `exact` | 0.43 | 1.00× | 50.8 | +0.00% | +0.00% | 7411.1 | 8711 | 7411.1 | 15924.5 |
| `FourPeople_720p60` | `Stage 1` | 1.18 | 2.74× | 49.0 | +2.59% | +2.32% | 1640.8 | 3306 | 1640.8 | 6949.2 |
| `FourPeople_720p60` | `Stage 2A` | 1.37 | 3.19× | 48.8 | +2.86% | +2.89% | 1174.2 | 2436 | 1174.2 | 6746.9 |
| `FourPeople_720p60` | **`Stage 2B`** | **1.37** | **3.19×** | **49.3** | **+3.22%** | **+3.09%** | **1027.1** | **2020** | **1027.1** | **6430.3** |
| `KristenAndSara_720p60` | `exact` | 0.46 | 1.00× | 49.9 | +0.00% | +0.00% | 7294.9 | 8765 | 7294.9 | 15823.8 |
| `KristenAndSara_720p60` | `Stage 1` | 1.51 | 3.28× | 48.8 | +2.91% | +2.65% | 1273.6 | 3316 | 1273.6 | 5305.2 |
| `KristenAndSara_720p60` | `Stage 2A` | 1.58 | 3.43× | 48.4 | +3.06% | +3.31% | 913.2 | 2440 | 913.2 | 5177.1 |
| `KristenAndSara_720p60` | **`Stage 2B`** | **1.67** | **3.63×** | **48.8** | **+3.52%** | **+3.52%** | **792.0** | **2024** | **792.0** | **4797.6** |
| `PedestrianArea_1080p25` | `exact` | 0.23 | 1.00× | 104.7 | +0.00% | +0.00% | 7639.2 | 8548 | 7639.2 | 16627.2 |
| `PedestrianArea_1080p25` | `Stage 1` | 0.69 | 3.00× | 99.3 | +2.84% | +2.36% | 1511.0 | 3296 | 1511.0 | 6246.6 |
| `PedestrianArea_1080p25` | `Stage 2A` | 0.73 | 3.17× | 99.3 | +3.08% | +3.16% | 1073.0 | 2404 | 1073.0 | 6102.0 |
| `PedestrianArea_1080p25` | **`Stage 2B`** | **0.72** | **3.13×** | **99.0** | **+3.21%** | **+2.98%** | **972.1** | **2000** | **972.1** | **5911.8** |
| `Tractor_1080p25` | `exact` | 0.19 | 1.00× | 108.5 | +0.00% | +0.00% | 7727.5 | 8553 | 7727.5 | 16765.5 |
| `Tractor_1080p25` | `Stage 1` | 0.40 | 2.11× | 99.6 | +1.61% | +1.33% | 2629.1 | 3346 | 2629.1 | 11454.4 |
| `Tractor_1080p25` | `Stage 2A` | 0.49 | 2.58× | 99.9 | +1.89% | +1.78% | 1926.4 | 2448 | 1926.4 | 11192.9 |
| `Tractor_1080p25` | **`Stage 2B`** | **0.48** | **2.53×** | **99.8** | **+1.89%** | **+1.67%** | **1603.5** | **2032** | **1603.5** | **10615.4** |
| **Trung bình 4 clip tự nhiên** | **`Stage 2B`** | — | **2.53–3.63×** | **-1.1 đến -8.7 MiB** | **+2.96%** | **+2.81%** | **792–1604** | **2000–2032** | **792–1604** | **4798–10615** |

### Chuỗi Screen Content JCT-VC Class F (`screen_content_9f` riêng, 1T)

| Clip | Giai đoạn | QP32 FPS | Tăng tốc | QP32 RAM (MiB) | BD-Y vs exact | BD-YUV vs exact | avg TU/CTU | max TU/CTU | RDOQ/CTU | CABAC_est/CTU |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| `BasketballDrillText_832x480_50` | `exact` | 0.87 | 1.00× | 26.1 | +0.00% | +0.00% | 7606.3 | 9037 | 7606.3 | 16115.3 |
| `BasketballDrillText_832x480_50` | `Stage 1` | 2.07 | 2.38× | 25.6 | +2.40% | +2.17% | 2154.2 | 3358 | 2154.2 | 9176.7 |
| `BasketballDrillText_832x480_50` | `Stage 2A` | 2.43 | 2.79× | 25.7 | +3.18% | +3.48% | 1532.6 | 2464 | 1532.6 | 8885.6 |
| `BasketballDrillText_832x480_50` | **`Stage 2B`** | **2.38** | **2.74×** | **25.5** | **+3.59%** | **+3.72%** | **1321.0** | **2044** | **1321.0** | **8456.4** |

---

## 3. Kết quả kiểm chứng sau chỉnh sửa mã cuối cùng

| Bộ kiểm | Cấu hình build | Kết quả | Chi tiết |
|---|---|---|---|
| `ctest` (`ModelTests` + `CliIoRegression`) | Release (`-DCMAKE_BUILD_TYPE=Release`) | **2 / 2 Passed** | `ModelTests: ALL PASSED` (`0.28s`); `CliIoRegression`: **138 / 138 Passed** (`MODE: 6/6` khớp `TAppDecoderStatic`, `2.04s`) |
| `ctest` (`ModelTests` + `CliIoRegression`) | Debug + ASan/UBSan (`halt_on_error=1:detect_leaks=1`) | **2 / 2 Passed** | `ModelTests: ALL PASSED` (`6.35s`, mọi `assert` dải bit HLS đạt); `CliIoRegression`: **138 / 138 Passed** (`18.58s`), `0` sanitizer/leak |
| [verify_standalone_all_intra.py](../../test/verify_standalone_all_intra.py) | Release (`--mode=exact` vs HM 20.0) | **6 / 6 PASS** | `str.bin`, `rec.yuv`, `TAppDecoderStatic` khớp từng byte |
| [verify_hm_matrix.py](../../test/verify_hm_matrix.py) | Release (`--mode=exact` vs HM 20.0) | **218 / 218 PASS** (`0` FAIL) | `QP_SWEEP: 52/52`, `CU_TU_MATRIX: 56/56`, `TOOL_FLAGS_96: 96/96`, `EDGE_STRESS: 14/14` + `1 EXPECTED_HM_REJECT` (`P3-EDGE-06`) |
| [benchmark_edabk.py](../../test/benchmark_edabk.py) (`quick_9f` + `screen_content_9f`) | Release + Stats build | **20 / 20 HM Decode EXACT** | Mọi ca `Stage 2B` (5 clip × 4 QP) giải mã bằng `TAppDecoderStatic` khớp 100% từng byte `rec.yuv` |
