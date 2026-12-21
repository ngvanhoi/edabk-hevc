# Báo cáo Issue `#29` (`[G21-02]`): So sánh tìm kiếm phân cấp và chọn hướng bằng gradient trong RMD (`--mode=fast`)

## 1. Bối cảnh và thiết lập thí nghiệm

- **Nhánh:** `feat/issue-29-rmd-search` (tách từ `main` @ `f6052d2`, sau PR `#37`).
- **Phạm vi:** C++17 `--mode=fast` All-Intra Main 8-bit 4:2:0, giữ nguyên `--mode=exact`, CABAC, scan order, Transform/Quant, Integer RDOQ, TransformSkip, Top-K Full RDO (`K = 3` ở `8×8`, `K = 2` ở kích thước khác), và bộ lọc trong vòng.
- **Tách quota ứng viên sẵn sàng cho `#31`:** Mọi biến thể tạo danh sách gồm hai phần độc lập:
  1. Tập nền độc lập MPM: `Planar (0)`, `DC (1)` + cố định `N_ang` mode góc (`7` cho `*12`, `5` cho `*10`, `3` cho `*8`).
  2. Slot MPM: nối `mpm[0..2]` chưa trùng mà **không bơm bù** mode góc khi MPM trùng.
- **Phương pháp đo:**
  - Bộ dữ liệu: `quick_9f` (4 clip tự nhiên 720p/1080p) và `screen_content_9f` (`BasketballDrillText_832x480_50`), `QP = {22, 27, 32, 37}`, `1T`, giải mã đối chứng 100% từng byte bằng HM 20.0 `TAppDecoderStatic`.
  - Anchor: `edabk-exact (1T)` (`0.00%`) và `x265-medium (1T)` (`x265 4.1+1-1d117be`, `--tune psnr --aq-mode 0 --ipratio 1.0 --keyint 1 --repeat-headers --no-info --recon`), tái sử dụng từ cùng lượt đo trên máy local.
  - Tách riêng bản build đo FPS/RAM (`EDABK_ENABLE_BENCH_COUNTERS=OFF`) và bản đo tải phần cứng (`ON`).
  - `test/benchmark_edabk.py` đã bổ sung tính `BD-Y`/`BD-YUV` trực tiếp với anchor `x265-medium (1T)` và parse hai trường mới `RMD_cands/PU`, `max_RMD_cands/PU` (tương thích ngược).

## 2. Kết quả sàng lọc A/B `1x1` (7 biến thể)

### 2.1. Tập `quick_9f` (`1x1`, trung bình 4 clip, tải trung bình ở `QP = 32`, cực đại trên cả 4 QP)

| Biến thể | `BD-Y` vs `exact` | `BD-YUV` vs `exact` | `Δ BD-Y` vs `Full35` | `BD-Y` trực tiếp vs `x265-medium` | `BD-YUV` trực tiếp vs `x265-medium` | `QP32 FPS` | `QP32 Peak MiB` | `avg SATD/CTU` | `max SATD/CTU` (cận lý thuyết) | `avg TU/CTU` | `max TU/CTU` | `RMD_cands/PU` (`max`) |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| `Full35` (Gen 2) | `+4.28%` | `+3.32%` | `0.00 pp` | `-1.23%` | `-2.08%` | `0.58–2.03` | `15.0–24.7` | `538,071` | `716,800` (`716,800`) | `1,088.6` | `2,104` | `35.00` (`35`) |
| `Hierarchical12` | `+7.79%` | `+6.78%` | `+3.51 pp` | `+2.08%` | `+1.20%` | `0.74–2.63` | `14.9–25.0` | `146,199` | `208,256` (`245,760`) | `1,119.6` | `2,096` | `9.66` (`12`) |
| `Hierarchical10` | `+9.65%` | `+8.53%` | `+5.37 pp` | `+3.84%` | `+2.85%` | `0.74–2.59` | `15.2–24.8` | `114,639` | `168,384` (`204,800`) | `1,138.1` | `2,112` | `7.54` (`10`) |
| `Hierarchical8` | `+12.65%` | `+11.51%` | `+8.37 pp` | `+6.67%` | `+5.67%` | `0.74–2.63` | `15.1–24.8` | `81,909` | `127,632` (`163,840`) | `1,174.6` | `2,096` | `5.34` (`8`) |
| `Gradient12` | **`+4.12%`** | **`+3.14%`** | **`-0.16 pp`** | **`-1.38%`** | **`-2.25%`** | `0.68–2.39` | `15.2–24.8` | `149,424` | `207,984` (`245,760`) | `1,108.1` | `2,104` | `9.80` (`12`) |
| **`Gradient10` (chốt)** | **`+4.21%`** | **`+3.23%`** | **`-0.07 pp`** | **`-1.30%`** | **`-2.16%`** | `0.69–2.44` | `15.1–24.8` | **`120,069`** | **`168,256` (`204,800`)** | `1,114.8` | `2,104` | **`7.92` (`10`)** |
| `Gradient8` | `+4.58%` | `+3.58%` | `+0.30 pp` | `-0.95%` | `-1.83%` | `0.71–2.49` | `15.2–24.8` | `91,512` | `129,856` (`163,840`) | `1,127.0` | `2,100` | `6.08` (`8`) |

### 2.2. Tập `screen_content_9f` (`1x1`, `BasketballDrillText_832x480_50`)

| Biến thể | `BD-Y` vs `exact` | `BD-YUV` vs `exact` | `Δ BD-Y` vs `Full35` | `BD-Y` trực tiếp vs `x265-medium` | `BD-YUV` trực tiếp vs `x265-medium` | `QP32 FPS` | `QP32 Peak MiB` | `avg SATD/CTU` | `max SATD/CTU` (cận lý thuyết) | `avg TU/CTU` | `max TU/CTU` | `RMD_cands/PU` (`max`) |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| `Full35` (Gen 2) | `+4.67%` | `+4.82%` | `0.00 pp` | `-0.67%` | `-0.52%` | `2.85` | `10.7` | `588,476` | `716,800` (`716,800`) | `1,338.1` | `2,164` | `35.00` (`35`) |
| `Hierarchical12` | `+10.94%` | `+11.04%` | `+6.27 pp` | `+5.25%` | `+5.36%` | `3.52` | `10.7` | `161,365` | `209,056` (`245,760`) | `1,376.3` | `2,180` | `9.72` (`12`) |
| `Hierarchical10` | `+14.97%` | `+14.98%` | `+10.30 pp` | `+9.05%` | `+9.08%` | `3.45` | `10.7` | `125,783` | `167,600` (`204,800`) | `1,385.1` | `2,148` | `7.58` (`10`) |
| `Hierarchical8` | `+21.70%` | `+21.69%` | `+17.03 pp` | `+15.43%` | `+15.43%` | `3.46` | `10.7` | `88,702` | `119,536` (`163,840`) | `1,439.1` | `2,148` | `5.27` (`8`) |
| `Gradient12` | `+4.72%` | `+4.88%` | `+0.05 pp` | `-0.63%` | `-0.46%` | `3.27` | `10.7` | `162,636` | `209,088` (`245,760`) | `1,358.7` | `2,152` | `9.75` (`12`) |
| **`Gradient10` (chốt)** | **`+5.01%`** | **`+5.16%`** | **`+0.34 pp`** | **`-0.35%`** | **`-0.20%`** | `3.30` | `10.5` | **`130,456`** | **`169,328` (`204,800`)** | `1,364.8` | `2,152` | **`7.86` (`10`)** |
| `Gradient8` | `+6.50%` | `+6.60%` | `+1.83 pp` | `+1.05%` | `+1.16%` | `3.41` | `10.7` | `99,427` | `130,368` (`163,840`) | `1,379.2` | `2,152` | `6.02` (`8`) |

## 3. Đo lường đa Tile (`2x1-lf0`, `2x2-lf0`) cho `Full35`, `Gradient12`, `Gradient10`

| Tập / Cấu hình | Biến thể | `BD-Y` vs `exact` | `BD-YUV` vs `exact` | `Δ BD-Y` vs `Full35` | `BD-Y` trực tiếp vs `x265-medium` | `BD-YUV` trực tiếp vs `x265-medium` | `avg SATD/CTU` | `max SATD/CTU` | `avg TU/CTU` | `max TU/CTU` | `RMD_cands/PU` |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| `quick_9f` `2x1-lf0` | `Full35` | `+4.75%` | `+3.81%` | `0.00 pp` | `-0.79%` | `-1.61%` | `538,411` | `716,800` | `1,090.4` | `2,108` | `35.00` |
| `quick_9f` `2x1-lf0` | `Gradient12` | `+4.60%` | `+3.65%` | `-0.15 pp` | `-0.93%` | `-1.77%` | `149,500` | `208,032` | `1,109.2` | `2,104` | `9.80` |
| `quick_9f` `2x1-lf0` | **`Gradient10`** | **`+4.68%`** | **`+3.71%`** | **`-0.07 pp`** | **`-0.85%`** | **`-1.71%`** | **`120,087`** | **`168,256`** | `1,116.0` | `2,120` | **`7.92`** |
| `quick_9f` `2x2-lf0` | `Full35` | `+5.50%` | `+4.55%` | `0.00 pp` | `-0.09%` | `-0.92%` | `538,987` | `716,800` | `1,093.3` | `2,108` | `35.00` |
| `quick_9f` `2x2-lf0` | `Gradient12` | `+5.29%` | `+4.35%` | `-0.21 pp` | `-0.28%` | `-1.11%` | `149,679` | `207,392` | `1,112.8` | `2,104` | `9.80` |
| `quick_9f` `2x2-lf0` | **`Gradient10`** | **`+5.36%`** | **`+4.39%`** | **`-0.14 pp`** | **`-0.21%`** | **`-1.06%`** | **`120,247`** | **`169,008`** | `1,119.0` | `2,120` | **`7.92`** |
| `screen_9f` `2x2-lf0` | `Full35` | `+6.06%` | `+6.26%` | `0.00 pp` | `+0.63%` | `+0.84%` | `589,694` | `716,800` | `1,347.3` | `2,164` | `35.00` |
| `screen_9f` `2x2-lf0` | `Gradient12` | `+6.14%` | `+6.31%` | `+0.08 pp` | `+0.71%` | `+0.88%` | `163,528` | `209,088` | `1,368.8` | `2,152` | `9.76` |
| `screen_9f` `2x2-lf0` | **`Gradient10`** | **`+6.49%`** | **`+6.62%`** | **`+0.43 pp`** | `+1.04%` | `+1.17%` | **`131,205`** | **`169,328`** | `1,378.6` | `2,152` | **`7.86`** |

### Chi tiết từng clip (`Gradient10` vs `Full35` trên `BD-Y / BD-YUV` vs `exact`, trong ngoặc là `BD-Y` trực tiếp vs `x265-medium`)

| Cấu hình | `FourPeople_720p60` | `KristenAndSara_720p60` | `PedestrianArea_1080p25` | `Tractor_1080p25` |
|---|---|---|---|---|
| `1x1` (`Full35`) | `+5.02% / +3.49%` (`+0.38%`) | `+5.00% / +4.03%` (`-0.24%`) | `+5.18% / +3.42%` (`-0.99%`) | `+1.92% / +2.33%` (`-4.06%`) |
| `1x1` (`Gradient10`) | `+4.85% / +3.29%` (`+0.23%`) | `+5.18% / +4.16%` (`-0.06%`) | `+5.12% / +3.35%` (`-1.05%`) | `+1.67% / +2.11%` (`-4.30%`) |
| `2x1-lf0` (`Full35`) | `+5.36% / +3.86%` (`+0.71%`) | `+5.91% / +5.04%` (`+0.62%`) | `+5.45% / +3.69%` (`-0.74%`) | `+2.27% / +2.66%` (`-3.73%`) |
| `2x1-lf0` (`Gradient10`) | `+5.29% / +3.73%` (`+0.64%`) | `+6.02% / +5.08%` (`+0.73%`) | `+5.37% / +3.59%` (`-0.83%`) | `+2.05% / +2.44%` (`-3.94%`) |
| `2x2-lf0` (`Full35`) | `+6.25% / +4.73%` (`+1.56%`) | `+6.94% / +6.06%` (`+1.59%`) | `+6.18% / +4.38%` (`-0.07%`) | `+2.62% / +3.01%` (`-3.42%`) |
| `2x2-lf0` (`Gradient10`) | `+6.09% / +4.51%` (`+1.40%`) | `+6.96% / +6.07%` (`+1.62%`) | `+6.01% / +4.23%` (`-0.23%`) | `+2.39% / +2.76%` (`-3.63%`) |

## 4. Tỷ lệ giữ mode thắng (`Recall`) trên cùng trạng thái đầu vào PU (`QP = 27 + 32`, trọng số theo số PU)

| Tập | Tổng số PU | Biến thể | `avgCands` | `candRecall` | `topKRecall` | `rmd1Recall` | `topKRecall` theo cỡ PU (`4×4 / 8×8 / 16×16 / 32×32 / 64×64`) |
|---|---:|---|---:|---:|---:|---:|---|
| `quick_9f` | `5,348,827` | `H12` | `9.97` | `81.86%` | `81.83%` | `81.26%` | `84.46% / 78.03% / 73.03% / 69.40% / 72.64%` |
| `quick_9f` | `5,348,827` | `H10` | `8.01` | `78.47%` | `78.47%` | `77.49%` | — |
| `quick_9f` | `5,348,827` | `H8` | `6.20` | `72.70%` | `72.69%` | `71.34%` | — |
| `quick_9f` | `5,348,827` | `G12` | `9.86` | `90.04%` | `89.93%` | `89.24%` | `91.08% / 88.61% / 85.65% / 82.80% / 83.89%` |
| `quick_9f` | `5,348,827` | **`G10`** | **`8.00`** | **`87.10%`** | **`87.04%`** | **`86.19%`** | **`88.54% / 85.09% / 81.67% / 78.92% / 80.85%`** |
| `quick_9f` | `5,348,827` | `G8` | `6.19` | `82.38%` | `82.36%` | `81.30%` | `84.44% / 79.41% / 75.27% / 72.63% / 75.69%` |
| `screen_content_9f` | `436,981` | `H12` | `10.12` | `78.88%` | `78.84%` | `78.35%` | `81.64% / 74.01% / 68.96% / 69.33% / 79.55%` |
| `screen_content_9f` | `436,981` | `H10` | `8.20` | `75.08%` | `75.07%` | `74.28%` | — |
| `screen_content_9f` | `436,981` | `H8` | `6.33` | `70.08%` | `70.08%` | `69.02%` | — |
| `screen_content_9f` | `436,981` | `G12` | `9.80` | `88.90%` | `88.83%` | `88.36%` | `89.23% / 88.00% / 88.11% / 86.20% / 91.21%` |
| `screen_content_9f` | `436,981` | **`G10`** | **`7.94`** | **`85.92%`** | **`85.88%`** | **`85.26%`** | **`86.61% / 84.34% / 84.27% / 82.71% / 88.70%`** |
| `screen_content_9f` | `436,981` | `G8` | `6.16` | `80.26%` | `80.25%` | `79.50%` | `81.76% / 77.24% / 75.91% / 76.07% / 83.45%` |

## 5. Phân tích và lý do chốt `Gradient10` (`G10`)

- **Cơ chế hoạt động (100% số nguyên, tái sử dụng `m_ctuLocalEdge[0..1]`):**
  - Đọc `e0 = m_ctuLocalEdge[0] = -Gx` và `e1 = m_ctuLocalEdge[1] = -Gy` đã tính nội bộ CTU (`HW-01.5`), ánh xạ góc bằng bảng trung điểm nguyên `×64` từ `angTable` (`kAngleMid64 = {2, 7, 14, 22, 30, 38, 47, 58}`, `0` chia, `0` float).
  - Gộp hướng chéo `/` (`mode 2` và `mode 34`) vào cùng bin `0` trên vòng `32` bin, làm mượt 3-tap `[1, 2, 1]` dọc vòng góc để giảm nhiễu trên khối `4×4`.
  - Chọn cố định `5` mode góc (`p1`, `p1 ± 1`, `p2`, điền đủ bằng đỉnh tiếp theo hoặc fallback xác định khi ảnh phẳng `totalMag == 0`), kết hợp `Planar (0)`, `DC (1)` và nối `mpm[0..2]` chưa trùng (không bơm bù).
- **Vì sao `Gradient10` vượt trội `Hierarchical`:**
  - `Hierarchical` với ngân sách `7` mode góc bị kẹp bước thưa tối đa `8` mode (`{4, 10, 18, 26, 32}`, khoảng cách `6–8` mode) bỏ trống nhiều góc thực, dẫn tới `topKRecall` ở `16×16`/`32×32` tụt xuống `~69%–73%` và `BD-Y` tệ hơn `Full35` tới `+3.51..+8.37 pp` (`quick_9f`) / `+6.27..+17.03 pp` (`screen_content_9f`).
  - `Gradient10` giữ `topKRecall = 87.04%` (`quick_9f`) và `85.88%` (`screen_content_9f`), đồng thời **giảm nhẹ `BD-Y` so với `Full35`** trên video tự nhiên (`-0.07 pp` ở `1x1` và `2x1-lf0`, `-0.14 pp` ở `2x2-lf0`). Giả thuyết cần kiểm chứng thêm: lọc theo gradient ảnh gốc hạn chế các mode nhiễu tình cờ thắng `SATD` nhưng kém hiệu quả `RD` hơn so với Full RDO.
- **Đạt cận lý thuyết SATD nâng cao của Gen 2.1 (`NFR-02`):**
  - Cận trên lý thuyết mặc định: `204,800` mẫu `SATD/CTU` (**giảm `71.4%`** so với `716,800`, đạt cả tiêu chí hoàn thành `≤ 250,000` lẫn mục tiêu nâng cao `≤ 204,800`).
  - Cực đại quan sát: `169,328` mẫu `SATD/CTU`; trung bình giảm `77.7%` (`538,071 → 120,069` trên `quick_9f` `1x1`).
  - Trên tập sàng lọc `quick_9f`, `Gradient10` đạt các ngưỡng hoàn thành `BD-Y` (`+4.21%` `1x1`, `+4.68%` `2x1-lf0`, `-0.85%` trực tiếp vs `x265-medium`, còn dư địa `0.82 pp` so với mục tiêu `+5.50%` trên `2x1-lf0` cho `#31`), nhưng chưa đạt mục tiêu nâng cao `BD-Y` (`≤ +3.5%` / `≤ +4.0%` / `≤ -1.5%`). Nghiệm thu chính thức Gen 2.1 vẫn cần xác nhận trên `full_90f` ở `#32`.
  - Lưu ý phạm vi: các số đo phần cứng ở đây là số mẫu/lượt thử phần mềm, không suy đoán trực tiếp LUT/DSP/PE hay Fmax RTL trước khi tổng hợp trên ZCU104. Cận `max TU/CTU ≤ 2,272` chỉ áp dụng cho cấu hình hình học mặc định đã xác minh tại `#28`.

## 6. Tổng hợp kiểm chứng (`VER-01` và `HW-01`)

| Hạng mục kiểm tra | Kết quả | Ghi chú |
|---|---|---|
| Release `-Wall -Wextra -Werror` (`OFF` và `ON`) | PASS | `39/39` target không cảnh báo |
| `ModelTests` (`BenchCounters` + `Gradient10` + zero-heap) | PASS | Case 4 (`Full35` `716,800`), Case 4b (`Gradient10` `≤ 204,800` / `≤ 10 cands`), `testFastRmdGradientEdgeCases` (phẳng, H/V/chéo, biên, `INT16_MIN`/`32767`, tie-breaking, smoothing `31 ↔ 0`, ngưỡng `kAngleMid64`, quota MPM trực tiếp `7–10` không trùng/không backfill/đủ Top-K qua `buildGradientRmdCandidateList`, determinism `2×` cho `66×66`/Tile/Slice/WPP), V05 zero-heap (`build-stats/` trước khi dọn và `build/`/`build-asan/`) |
| Release `ctest` (`EDABK_ENABLE_BENCH_COUNTERS=OFF`) | 3/3 PASS | `ModelTests` (`23.88s`), `CliIoRegression` (`8.07s`), `BenchmarkUtilsTest` (`0.33s`); tổng `32.28s` |
| `test/test_cli_io.py --require-hm-decoder` | 181/181 PASS | 181/181 CLI/I/O PASS, bật `--require-hm-decoder`, đối chiếu HM cho các ca áp dụng |
| `verify_standalone_all_intra.py` (`--mode=exact`) | 6/6 PASS | Khớp từng byte với HM 20.0 |
| `verify_hm_matrix.py` (`--mode=exact`) | 234/234 PASS | Cộng 1 ca `P3-EDGE-06` HM từ chối theo tài liệu |
| ASan/UBSan/LSan `ctest` (`EDABK_ENABLE_BENCH_COUNTERS=ON`) | 3/3 PASS | `-O1 -g` (`177.50s`: `ModelTests` `134.52s`, `CliIoRegression` `42.60s`, `BenchmarkUtilsTest` `0.38s`) trên bản cuối có assertion quota MPM; bản Debug `-O0` trước đó (`527.22s`) cũng PASS; `halt_on_error=1:detect_leaks=1`, không lỗi bộ nhớ/UB/leak |
| Kiểm tra tĩnh & đồng bộ workflow (`py_compile`, YAML/Python syntax, không `float`/`double`, không đường dẫn cá nhân) | PASS | `.github/workflows/benchmark-full90f.yml` tái sử dụng trực tiếp `merge_clip_profile_result` / `aggregate_full90f_clips` từ `test/benchmark_edabk.py`; chỉ có từ `float` trong comment `FlatEncCu.h:54` |
