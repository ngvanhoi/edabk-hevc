# Báo cáo nghiệm thu Gen 1 (`M1`) All-Intra Golden Model trên `full_90f`

> [!NOTE]
> **Đính chính đối chứng `libx265` (giữ nguyên bảng số liệu lịch sử của tag `gen1-golden-model`):**
> Các dòng `x265-*` trong bảng dưới đây được chạy qua `ffmpeg -c:v libx265` với cấu hình SEI mặc định (`info=1`), nên mỗi frame gánh thêm metadata `user_data_unregistered` (~`2,3 KB/frame`, tương đương `+7%` đến `+8%` BD-rate) và Peak RSS cộng thêm overhead của tiến trình `ffmpeg` (`+45` đến `+50 MiB`). Vì vậy, nhận xét so sánh `edabk-fast` với `x265-slow` trong tài liệu lịch sử này không còn hiệu lực. Theo phép đo hiệu chỉnh bằng `x265` CLI (`--no-info --recon`, mọi encoder của từng clip chạy trên cùng runner trong 4 job tách biệt tại [gen2-baseline-x265cli-full90f.md](./gen2-baseline-x265cli-full90f.md)), `x265-slow (1T)` đạt `+0.41%` BD-Y / `+1.41%` BD-YUV (`42.6–79.3 MiB`) còn `x265-medium (1T)` đạt `+5.63%` BD-Y / `+5.58%` BD-YUV (`42.6–79.2 MiB`), do đó mục tiêu cạnh tranh với `x265-slow` trong `NFR-02` hiện chưa đạt. Số liệu `edabk-exact` và `edabk-fast` của Gen 1 vẫn giữ nguyên giá trị gốc.

## 1. Thông tin phiên đo và môi trường

| Hạng mục | Giá trị |
|---|---|
| Mốc chốt / Tag | `gen1-golden-model` |
| Commit đo đạc | `ad05007` (`main`, sau Issue #13 và refactor `a5f276f`) |
| GitHub Actions Run | [`48786494144`](https://github.com/ngvanhoi/edabk-hevc/actions/runs/48786494144) (workflow `benchmark-full90f.yml`, 4 job song song và `aggregate`) |
| Môi trường runner | `ubuntu-latest` (`AMD EPYC 9V74`, 4 vCPU, `g++ 15.2.0`, `ffmpeg 8.0.1`) |
| Cấu hình build | `Release` chuẩn (`EDABK_ENABLE_BENCH_COUNTERS=OFF`), All-Intra Main 8-bit 4:2:0, 1 luồng (`1T`) |
| Bộ dữ liệu | `full_90f`: 4 clip x 90 frame x 4 QP (`22, 27, 32, 37`), kiểm SHA-256 từng byte từ pre-release `datasets-full90f` |
| Giải mã đối chứng | HM 20.0 `TAppDecoderStatic` (`ecca89f`), khớp từng byte `rec.yuv` cho cả `edabk-exact` (1.440 frame) và `edabk-fast` (1.440 frame) |
| Anchor JSON tái sử dụng | [`docs/reports/data/gen1-full90f-results.json`](./data/gen1-full90f-results.json) |

## 2. Kết quả chi tiết `full_90f` (`QP = 32` và BD-rate `{22, 27, 32, 37}`)

| Clip | Config | QP32 FPS | QP32 Peak MiB | QP32 kbps | QP32 Y-PSNR (dB) | BD-rate Y | BD-rate YUV |
|---|---|---:|---:|---:|---:|---:|---:|
| `FourPeople_720p60` | `edabk-exact (1T)` | 0.31 | 52.4 | 11378.8 | 38.405 | +0.00% | +0.00% |
| `FourPeople_720p60` | `edabk-fast (1T)` | 1.07 | 49.4 | 11703.7 | 38.276 | +5.00% | +3.46% |
| `FourPeople_720p60` | `x265-ultrafast (1T)` | 12.89 | 121.6 | 14618.8 | 37.770 | +39.87% | +34.69% |
| `FourPeople_720p60` | `x265-medium (1T)` | 3.45 | 121.2 | 13113.2 | 38.480 | +13.02% | +12.79% |
| `FourPeople_720p60` | `x265-slow (1T)` | 2.32 | 122.7 | 12058.5 | 38.132 | +9.32% | +9.96% |
| `FourPeople_720p60` | `x265-medium (MT)` | 8.70 | 143.0 | 13138.5 | 38.480 | - | - |
| `KristenAndSara_720p60` | `edabk-exact (1T)` | 0.49 | 51.9 | 8107.4 | 39.430 | +0.00% | +0.00% |
| `KristenAndSara_720p60` | `edabk-fast (1T)` | 1.91 | 49.1 | 8381.3 | 39.345 | +5.00% | +4.09% |
| `KristenAndSara_720p60` | `x265-ultrafast (1T)` | 18.52 | 119.9 | 11404.8 | 38.754 | +54.80% | +50.27% |
| `KristenAndSara_720p60` | `x265-medium (1T)` | 4.98 | 121.7 | 9765.2 | 39.528 | +16.99% | +17.13% |
| `KristenAndSara_720p60` | `x265-slow (1T)` | 3.58 | 122.9 | 8932.6 | 39.187 | +12.89% | +13.84% |
| `KristenAndSara_720p60` | `x265-medium (MT)` | 12.64 | 144.0 | 9795.5 | 39.526 | - | - |
| `PedestrianArea_1080p25` | `edabk-exact (1T)` | 0.15 | 112.0 | 5241.0 | 39.248 | +0.00% | +0.00% |
| `PedestrianArea_1080p25` | `edabk-fast (1T)` | 0.54 | 100.8 | 5374.2 | 39.160 | +5.16% | +3.41% |
| `PedestrianArea_1080p25` | `x265-ultrafast (1T)` | 6.20 | 199.1 | 6501.2 | 39.120 | +28.03% | +24.53% |
| `PedestrianArea_1080p25` | `x265-medium (1T)` | 1.66 | 199.6 | 6242.7 | 39.389 | +13.65% | +13.51% |
| `PedestrianArea_1080p25` | `x265-slow (1T)` | 1.20 | 202.2 | 5445.9 | 39.062 | +7.95% | +8.92% |
| `PedestrianArea_1080p25` | `x265-medium (MT)` | 3.90 | 229.1 | 6263.8 | 39.388 | - | - |
| `Tractor_1080p25` | `edabk-exact (1T)` | 0.18 | 115.9 | 12488.7 | 37.856 | +0.00% | +0.00% |
| `Tractor_1080p25` | `edabk-fast (1T)` | 0.50 | 104.1 | 12600.7 | 37.811 | +1.92% | +2.34% |
| `Tractor_1080p25` | `x265-ultrafast (1T)` | 6.08 | 202.6 | 14498.5 | 37.750 | +18.30% | +16.59% |
| `Tractor_1080p25` | `x265-medium (1T)` | 1.57 | 202.4 | 14098.3 | 38.016 | +9.24% | +8.73% |
| `Tractor_1080p25` | `x265-slow (1T)` | 1.06 | 202.2 | 12375.8 | 37.654 | +2.74% | +3.38% |
| `Tractor_1080p25` | `x265-medium (MT)` | 3.72 | 232.6 | 14121.0 | 38.016 | - | - |

## 3. Trung bình BD-rate và đối chiếu nghiệm thu Gen 1

| Config (1T) | Avg BD-rate Y (`full_90f`) | Avg BD-rate YUV (`full_90f`) | Peak RAM 720p / 1080p (QP32) | Clips |
|---|---:|---:|---:|---:|
| `edabk-fast (1T)` | `+4.27%` | `+3.33%` | `49.1-49.4 / 100.8-104.1 MiB` | 4 |
| `x265-slow (1T)` | `+8.22%` | `+9.03%` | `122.7-122.9 / 202.2 MiB` | 4 |
| `x265-medium (1T)` | `+13.22%` | `+13.04%` | `121.2-121.7 / 199.6-202.4 MiB` | 4 |
| `x265-ultrafast (1T)` | `+35.25%` | `+31.52%` | `119.9-121.6 / 199.1-202.6 MiB` | 4 |

- Đối chiếu mức độ tương đồng giữa `quick_9f` và `full_90f`: `quick_9f` đạt `+4.28%` Y và `+3.32%` YUV, còn `full_90f` đạt `+4.27%` Y và `+3.33%` YUV (sai lệch `0.01%`).
- Kết quả bổ sung Screen Content (đo riêng trên tập 9 frame `screen_content_9f` trên máy cá nhân, không nằm trong lượt chạy `full_90f` trên GitHub Actions): `BasketballDrillText_832x480_50` đạt `+4.67%` BD-Y, `+4.82%` BD-YUV và tăng tốc `2.99x` (chi tiết tại [issue-13-turbo-rateest-sao.md](./issue-13-turbo-rateest-sao.md)).
- Kết quả theo các tiêu chí `VER-01`, `HW-01`, `HW-02` và `NFR-02`:
  - `VER-01.1` và `VER-01.2`: Release `ctest` (`ModelTests` và 138/138 `CliIoRegression`) PASS; Debug ASan/UBSan không có lỗi và qua kiểm tra giới hạn độ rộng bit trên `QP` từ `0` đến `51`.
  - `VER-01.3`: `--mode=exact` khớp HM 20.0 (6/6 standalone và 218/218 matrix).
  - `VER-01.4`: 1.440/1.440 frame `--mode=fast` trên `full_90f` giải mã qua HM 20.0 `TAppDecoderStatic` khớp 100% từng byte `rec.yuv`.
  - `HW-01`: không cấp phát động trong vòng xử lý CTU, không đệ quy, không dùng `float`/`double`, `CABAC_est/CTU = 0.0`, `CABAC_estBit/CTU = 0.0`.
  - `NFR-02`: `+4.27%` BD-Y thấp hơn ngưỡng `+6.5%` đến `+7.0%`, tốt hơn `x265-slow` trên cả 4/4 clip, RAM đỉnh bằng khoảng `40-51%` của `x265-slow`.

## 4. Bàn giao Sync 1 (`gen1-golden-model`)

Tag `gen1-golden-model` chốt mốc Gen 1 và đóng Milestone `M1`.

- Luồng C++ (Gen 2 / `M2`): dùng [`docs/reports/data/gen1-full90f-results.json`](./data/gen1-full90f-results.json) làm anchor cố định (qua cờ `--anchor-json` ở `#5`) để không phải chạy lại `edabk-exact` và `libx265` khi kiểm chứng `#6` (Tiles/WPP/Multi-Slice) và `#14` (1-pass CTU Streaming).
- Luồng FPGA (Gen 2 / `M3`): đối chiếu theo tag `gen1-golden-model` để triển khai song song `#16` (CABAC RTL) và `#17` (2D Transform và Quant/Dequant RTL) trước Sync 2.
