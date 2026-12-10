# Báo cáo Issue #11 — Nấc 1 (`--mode=turbo`: Vòng CTU/CU Phẳng 0-Heap + RMD Top-K + Cắt Nhánh Sớm)

- **GitHub Issue:** [#11 — turbo Pha 1: --mode=turbo, vòng CTU/CU phẳng 0-heap + RMD top-K + cắt nhánh RQT](https://github.com/ngvanhoi/edabk-hevc/issues/11)
- **Nhánh phát triển:** `feat/issue-11-turbo-stage1` (chờ duyệt để sang **Nấc 2: Min & Cheung 2015 + Screen Content**)

---

## 1. Thay đổi thiết kế & mã nguồn (Nấc 1)

| Tệp | Nội dung chính |
|---|---|
| [EncLib.h](../../source/Lib/EncoderLib/EncLib.h) | Thêm `enum class EncMode : uint8_t { Exact = 0, Turbo = 1 }` và trường `EncCfg::mode` (mặc định `Exact`). |
| [EncLib.cpp](../../source/Lib/EncoderLib/EncLib.cpp) | Kiểm tra `EncMode` trong `validateEncCfg`; giữ nguyên `--mode=exact`; với `EncMode::Turbo` ép `sps.quadtreeTUMaxDepthIntra = 1` và điều phối CTU qua `TurboEncCu`. |
| [EncSlice.h](../../source/Lib/EncoderLib/EncSlice.h), [EncSlice.cpp](../../source/Lib/EncoderLib/EncSlice.cpp), [EncCu.h](../../source/Lib/EncoderLib/EncCu.h) | Tách interface `CtuCompressor` để `EncSlice::compressSlice` gọi đa hình `EncCu` (`Exact`) hoặc `TurboEncCu` (`Turbo`), không sửa 1 dòng nào trong `EncCu.cpp`. |
| [TurboEncCu.h](../../source/Lib/EncoderLib/TurboEncCu.h), [TurboEncCu.cpp](../../source/Lib/EncoderLib/TurboEncCu.cpp) | Dựng vòng CTU/CU phẳng dùng stack mảng tĩnh `kMaxCuDepth = 4`, toàn bộ buffer YUV/Coeff/RQT pool cố định theo CTU `64×64` (`0` heap hot-path, `0` đệ quy); RMD `top-K` (`K=3` cho `≤8×8`, `K=2` cho `16×16..64×64`, 1 lượt RQT); cắt ngang `splitCostSoFar >= parentCost`; dừng sớm `all-zero CU` (`CBF_Y == 0 && CBF_Cb == 0 && CBF_Cr == 0`); kiểm tra bất biến dải bit HLS (`[0, 255]`, `[-255, 255]`, `[-32768, 32767]`) bằng `assert`. |
| [EncAppCfg.cpp](../../source/App/EncApp/EncAppCfg.cpp), [main.cpp](../../source/App/EncApp/main.cpp) | Bổ sung cờ `--mode=exact|turbo` và in `max_TU_calls/CTU` trong `BenchStats`. |
| [BenchCounters.h](../../source/Lib/CommonLib/BenchCounters.h) | Theo dõi thêm đỉnh `maxTuCallsPerCtu` mỗi CTU (zero-overhead khi `EDABK_ENABLE_BENCH_COUNTERS=OFF`). |
| [ModelTests.cpp](../../source/App/ModelTests/ModelTests.cpp), [test_cli_io.py](../../test/test_cli_io.py), [benchmark_edabk.py](../../test/benchmark_edabk.py) | Bổ sung `testTurboModeDeterminismAndBitWidthInvariants()`, 6 ca `MODE-01..06` (có giải mã `TAppDecoderStatic` bit-exact), hỗ trợ `--modes exact,turbo` và `max TU/CTU` trong benchmark. |

---

## 2. Kết quả kiểm chứng đúng đắn & hồi quy

| Bộ kiểm | Cấu hình build | Kết quả | Chi tiết |
|---|---|---|---|
| `ctest` (`ModelTests` + `CliIoRegression`) | Release (`-DCMAKE_BUILD_TYPE=Release`) | **2 / 2 Passed** | `ModelTests: ALL PASSED` (`0.28s`); `CliIoRegression`: **138 / 138 Passed** (`MODE: 6/6`, gồm `TAppDecoderStatic` khớp từng byte `rec.yuv`, `2.08s`) |
| `ctest` (`ModelTests` + `CliIoRegression`) | Debug + ASan/UBSan (`halt_on_error=1:detect_leaks=1`) | **2 / 2 Passed** | `ModelTests`: **ALL PASSED** (`6.86s`, qua toàn bộ `assert` dải bit HLS); `CliIoRegression`: **138 / 138 Passed** (`20.28s`), `0` sanitizer/leak |
| [verify_standalone_all_intra.py](../../test/verify_standalone_all_intra.py) | Release (`--mode=exact` vs HM 20.0) | **6 / 6 PASS** | `str.bin`, `rec.yuv`, `TAppDecoderStatic` khớp từng byte |
| [verify_hm_matrix.py](../../test/verify_hm_matrix.py) | Release (`--mode=exact` vs HM 20.0) | **218 / 218 PASS** (`0` FAIL) | `QP_SWEEP: 52/52`, `CU_TU_MATRIX: 56/56`, `TOOL_FLAGS_96: 96/96`, `EDGE_STRESS: 14/14` + `1 EXPECTED_HM_REJECT` (`P3-EDGE-06`) |
| [benchmark_edabk.py](../../test/benchmark_edabk.py) (`quick_9f`) | Release + Stats build | **32 / 32 HM Decode EXACT** | Mọi ca `--mode=exact` và `--mode=turbo` (4 clip × 4 QP) đều giải mã bằng `TAppDecoderStatic` khớp 100% `rec.yuv` |

---

## 3. Số đo Benchmark Stage 1 (`quick_9f`, 1T, QP ∈ {22, 27, 32, 37})

So sánh tại **QP 32** và **BD-rate** tích hợp cả 4 QP (`22, 27, 32, 37`) so với `--mode=exact` (`0.00%`):

| Clip | Chế độ (1T) | QP32 FPS | Tăng tốc | QP32 RAM (MiB) | BD-rate Y | BD-rate YUV | avg TU/CTU | max TU/CTU | RDOQ/CTU | CABAC_est/CTU | CABAC_estBit/CTU |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| `FourPeople_720p60` | `exact` | 0.43 | 1.00× | 50.8 | +0.00% | +0.00% | 7411.1 | 8711 | 7411.1 | 15924.5 | 7411.1 |
| `FourPeople_720p60` | `turbo` (Nấc 1) | **1.18** | **2.74×** | **49.0** | +2.59% | +2.32% | 1640.8 | 3306 | 1640.8 | 6949.2 | 1640.8 |
| `KristenAndSara_720p60` | `exact` | 0.46 | 1.00× | 49.9 | +0.00% | +0.00% | 7294.9 | 8765 | 7294.9 | 15823.8 | 7294.9 |
| `KristenAndSara_720p60` | `turbo` (Nấc 1) | **1.51** | **3.28×** | **48.8** | +2.91% | +2.65% | 1273.6 | 3316 | 1273.6 | 5305.2 | 1273.6 |
| `PedestrianArea_1080p25` | `exact` | 0.23 | 1.00× | 104.7 | +0.00% | +0.00% | 7639.2 | 8548 | 7639.2 | 16627.2 | 7639.2 |
| `PedestrianArea_1080p25` | `turbo` (Nấc 1) | **0.69** | **3.00×** | **99.3** | +2.84% | +2.36% | 1511.0 | 3296 | 1511.0 | 6246.6 | 1511.0 |
| `Tractor_1080p25` | `exact` | 0.19 | 1.00× | 108.5 | +0.00% | +0.00% | 7727.5 | 8553 | 7727.5 | 16765.5 | 7727.5 |
| `Tractor_1080p25` | `turbo` (Nấc 1) | **0.40** | **2.11×** | **99.6** | +1.61% | +1.33% | 2629.1 | 3346 | 2629.1 | 11454.4 | 2629.1 |
| **Trung bình 4 clip** | `turbo` (Nấc 1) | — | **2.11–3.28×** | **-1.1 đến -8.9 MiB** | **+2.49%** | **+2.16%** | **1274–2629** | **3296–3346** | **1274–2629** | **5305–11454** | **1274–2629** |

---

## 4. Đo A/B tách riêng nhánh dừng sớm `all-zero CU` (`Y && Cb && Cr`)

Thử nghiệm cô lập tắt `m_enableAllZeroEarlyStop` (giữ nguyên `RQT=1 + RMD Top-K + splitCost >= parentCost`) tại QP 32 và 4 QP trên cùng 4 clip:

| Clip | `turbo` KHÔNG `all-zero stop` | `turbo` CÓ `all-zero stop` | Chênh lệch (lợi / hại của `all-zero stop`) |
|---|---|---|---|
| `FourPeople_720p60` | BD-Y `+2.52%`, FPS `0.85`, avgTU `2837.8`, maxTU `3336` | BD-Y `+2.59%`, FPS `1.18`, avgTU `1640.8`, maxTU `3306` | **+0.07%** BD-Y \| **+39% FPS** \| **-42% avgTU** |
| `KristenAndSara_720p60` | BD-Y `+2.70%`, FPS `0.98`, avgTU `2656.6`, maxTU `3356` | BD-Y `+2.91%`, FPS `1.51`, avgTU `1273.6`, maxTU `3316` | **+0.21%** BD-Y \| **+54% FPS** \| **-52% avgTU** |
| `PedestrianArea_1080p25` | BD-Y `+2.74%`, FPS `0.46`, avgTU `2874.8`, maxTU `3326` | BD-Y `+2.84%`, FPS `0.69`, avgTU `1511.0`, maxTU `3296` | **+0.10%** BD-Y \| **+50% FPS** \| **-47% avgTU** |
| `Tractor_1080p25` | BD-Y `+1.57%`, FPS `0.38`, avgTU `3127.1`, maxTU `3346` | BD-Y `+1.61%`, FPS `0.40`, avgTU `2629.1`, maxTU `3346` | **+0.04%** BD-Y \| **+5% FPS** \| **-16% avgTU** |
| **Trung bình** | **BD-Y `+2.38%` / BD-YUV `+2.11%`** | **BD-Y `+2.49%` / BD-YUV `+2.16%`** | **chỉ `+0.11%` BD-Y (`+0.05%` YUV), giảm gần nửa `avg TU/CTU`** |

---

## 5. Nhận xét kỹ thuật cho Nấc 2

1. **Giữ `all-zero CU` (`Y && Cb && Cr`):** Chi phí BD-rate rất nhỏ (`+0.11%` Y, `+0.05%` YUV) nhưng cắt `avg TU/CTU` xuống còn gần một nửa và tăng tốc CPU thêm 39%–54%.
2. **`max TU/CTU` vẫn quanh `~3,300` (worst-case):** Đúng như dự báo, dừng sớm ở tầng RDO chỉ hạ tải trung bình chứ không giảm tải đỉnh phần cứng; nút thắt lớn nhất của `max TU/CTU` hiện tại nằm ở `8×8 SIZE_NxN` (`64×4×3×2 = 1536` TU khi bật TS) và 5 mode Chroma ở depth 3 (`64×5×2 = 640+` TU), cùng với việc chưa cắt trước theo độ sâu CU.
3. **Mục tiêu Nấc 2 (chờ duyệt):** Dùng tiền phân tích ảnh gốc nội bộ CTU (**Min & Cheung, IEEE TCSVT 2015**, cộng/trừ thuần 0 nhân 0 float) + đánh giá thêm clip **Screen Content** nhằm kéo mạnh cả `avg` lẫn `max TU/CTU` xuống vùng mục tiêu FPGA mà vẫn chừa đủ ngân sách BD-rate cho `#12` và `#13`.
