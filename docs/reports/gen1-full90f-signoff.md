# Gen 1 (`M1`) All-Intra Golden Model — `full_90f` Sign-Off Report

## 1. Thông tin Phiên đo & Môi trường

| Hạng mục | Giá trị |
|---|---|
| **Mốc đóng băng / Tag** | `gen1-golden-model` |
| **Commit đo đạc** | `ad05007` (`main`, chuẩn hóa từ Issue #13 + pure-refactor `a5f276f`) |
| **GitHub Actions Run** | [`48786494144`](https://github.com/ngvanhoi/edabk-hevc/actions/runs/48786494144) (workflow `benchmark-full90f.yml`, 4 job song song + `aggregate`) |
| **Môi trường Runner** | `ubuntu-latest` (`AMD EPYC 9V74`, 4 vCPU, `g++ 15.2.0`, `ffmpeg 8.0.1`) |
| **Cấu hình Build** | `Release` sạch (`EDABK_ENABLE_BENCH_COUNTERS=OFF`), All-Intra Main 8-bit 4:2:0, 1 luồng (`1T`) |
| **Bộ dữ liệu** | `full_90f`: `4` clip × `90` frame × `4` QP (`22, 27, 32, 37`), SHA-256 kiểm khớp từng byte từ pre-release `datasets-full90f` |
| **Giải mã đối chứng** | HM 20.0 `TAppDecoderStatic` (`ecca89f`) — kiểm khớp byte-exact `rec.yuv` cho cả `edabk-exact` (`1.440` frame) và `edabk-fast` (`1.440` frame) |
| **Anchor JSON tái sử dụng** | [`docs/reports/data/gen1-full90f-results.json`](./data/gen1-full90f-results.json) |

---

## 2. Kết quả Chi tiết `full_90f` (`QP = 32` & BD-rate `{22, 27, 32, 37}`)

| Clip | Config | QP32 FPS | QP32 Peak MiB | QP32 kbps | QP32 Y-PSNR (dB) | BD-rate Y | BD-rate YUV |
|---|---|---:|---:|---:|---:|---:|---:|
| `FourPeople_720p60` | `edabk-exact (1T)` | 0.31 | 52.4 | 11378.8 | 38.405 | +0.00% | +0.00% |
| `FourPeople_720p60` | `edabk-fast (1T)` | 1.07 | 49.4 | 11703.7 | 38.276 | +5.00% | +3.46% |
| `FourPeople_720p60` | `x265-ultrafast (1T)` | 12.89 | 121.6 | 14618.8 | 37.770 | +39.87% | +34.69% |
| `FourPeople_720p60` | `x265-medium (1T)` | 3.45 | 121.2 | 13113.2 | 38.480 | +13.02% | +12.79% |
| `FourPeople_720p60` | `x265-slow (1T)` | 2.32 | 122.7 | 12058.5 | 38.132 | +9.32% | +9.96% |
| `FourPeople_720p60` | `x265-medium (MT)` | 8.70 | 143.0 | 13138.5 | 38.480 | — | — |
| `KristenAndSara_720p60` | `edabk-exact (1T)` | 0.49 | 51.9 | 8107.4 | 39.430 | +0.00% | +0.00% |
| `KristenAndSara_720p60` | `edabk-fast (1T)` | 1.91 | 49.1 | 8381.3 | 39.345 | +5.00% | +4.09% |
| `KristenAndSara_720p60` | `x265-ultrafast (1T)` | 18.52 | 119.9 | 11404.8 | 38.754 | +54.80% | +50.27% |
| `KristenAndSara_720p60` | `x265-medium (1T)` | 4.98 | 121.7 | 9765.2 | 39.528 | +16.99% | +17.13% |
| `KristenAndSara_720p60` | `x265-slow (1T)` | 3.58 | 122.9 | 8932.6 | 39.187 | +12.89% | +13.84% |
| `KristenAndSara_720p60` | `x265-medium (MT)` | 12.64 | 144.0 | 9795.5 | 39.526 | — | — |
| `PedestrianArea_1080p25` | `edabk-exact (1T)` | 0.15 | 112.0 | 5241.0 | 39.248 | +0.00% | +0.00% |
| `PedestrianArea_1080p25` | `edabk-fast (1T)` | 0.54 | 100.8 | 5374.2 | 39.160 | +5.16% | +3.41% |
| `PedestrianArea_1080p25` | `x265-ultrafast (1T)` | 6.20 | 199.1 | 6501.2 | 39.120 | +28.03% | +24.53% |
| `PedestrianArea_1080p25` | `x265-medium (1T)` | 1.66 | 199.6 | 6242.7 | 39.389 | +13.65% | +13.51% |
| `PedestrianArea_1080p25` | `x265-slow (1T)` | 1.20 | 202.2 | 5445.9 | 39.062 | +7.95% | +8.92% |
| `PedestrianArea_1080p25` | `x265-medium (MT)` | 3.90 | 229.1 | 6263.8 | 39.388 | — | — |
| `Tractor_1080p25` | `edabk-exact (1T)` | 0.18 | 115.9 | 12488.7 | 37.856 | +0.00% | +0.00% |
| `Tractor_1080p25` | `edabk-fast (1T)` | 0.50 | 104.1 | 12600.7 | 37.811 | +1.92% | +2.34% |
| `Tractor_1080p25` | `x265-ultrafast (1T)` | 6.08 | 202.6 | 14498.5 | 37.750 | +18.30% | +16.59% |
| `Tractor_1080p25` | `x265-medium (1T)` | 1.57 | 202.4 | 14098.3 | 38.016 | +9.24% | +8.73% |
| `Tractor_1080p25` | `x265-slow (1T)` | 1.06 | 202.2 | 12375.8 | 37.654 | +2.74% | +3.38% |
| `Tractor_1080p25` | `x265-medium (MT)` | 3.72 | 232.6 | 14121.0 | 38.016 | — | — |

---

## 3. Trung bình BD-rate & Đối chiếu Nghiệm thu Gen 1

| Config (1T) | Avg BD-rate Y (`full_90f`) | Avg BD-rate YUV (`full_90f`) | Peak RAM 720p / 1080p (QP32) | Clips |
|---|---:|---:|---:|---:|
| **`edabk-fast (1T)`** | **`+4.27%`** | **`+3.33%`** | **`49.1–49.4 / 100.8–104.1 MiB`** | 4 |
| `x265-slow (1T)` | `+8.22%` | `+9.03%` | `122.7–122.9 / 202.2 MiB` | 4 |
| `x265-medium (1T)` | `+13.22%` | `+13.04%` | `121.2–121.7 / 199.6–202.4 MiB` | 4 |
| `x265-ultrafast (1T)` | `+35.25%` | `+31.52%` | `119.9–121.6 / 199.1–202.6 MiB` | 4 |

- **Độ đại diện `quick_9f` ↔ `full_90f`:** `quick_9f` đạt `+4.28%` Y / `+3.32%` YUV vs `full_90f` **`+4.27%` Y / `+3.33%` YUV** (sai lệch chỉ `0.01%`).
- **Screen Content (`screen_content_9f` — `BasketballDrillText_832x480_50`):** `+4.67%` BD-Y / `+4.82%` BD-YUV (`2.99×` tốc độ, đã ghi nhận ở [issue-13-turbo-rateest-sao.md](./issue-13-turbo-rateest-sao.md)).
- **Tổng hợp cổng kiểm chứng `VER-01` & `HW-01`/`HW-02`:**
  - `VER-01.1` / `VER-01.2`: Release `ctest` (`ModelTests` + `138/138 CliIoRegression`) PASS; Debug ASan/UBSan sạch lỗi và dải bit `QP ∈ {0..51}`.
  - `VER-01.3`: `--mode=exact` khớp HM 20.0 (`6/6` standalone + `218/218` matrix).
  - `VER-01.4`: **1.440/1.440 frame `--mode=fast`** trên `full_90f` giải mã qua HM 20.0 `TAppDecoderStatic` khớp 100% từng byte `rec.yuv`.
  - `HW-01`: `0` heap hot-path, `0` đệ quy, `0` `float`/`double`, `CABAC_est/CTU = 0.0`, `CABAC_estBit/CTU = 0.0`.
  - `NFR-02`: Vượt xa ngưỡng `≤ +6.5%..+7.0%` BD-Y (thắng `x265-slow` trên cả 4/4 clip, RAM đỉnh chỉ bằng `~40–51%` của `x265-slow`).

---

## 4. Điểm bàn giao Sync 1 (`gen1-golden-model`)

- Đóng băng mốc **`gen1-golden-model`** và đóng Milestone **`M1`**.
- **Luồng C++ (Gen 2 / `M2`):** Tái sử dụng [`docs/reports/data/gen1-full90f-results.json`](./data/gen1-full90f-results.json) làm anchor cố định (qua `#5` `--anchor-json`) để tránh chạy lại `edabk-exact` và `libx265` khi kiểm chứng `#6` (Tiles/WPP/Multi-Slice) và `#14` (1-pass CTU Streaming).
- **Luồng FPGA (Gen 2 / `M3`):** Bám cố định tag **`gen1-golden-model`** để triển khai song song `#16` (CABAC RTL) và `#17` (2D Transform + Quant/Dequant RTL) trước Sync 2.
