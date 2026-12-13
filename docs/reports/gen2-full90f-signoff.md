# Báo cáo nghiệm thu Gen 2 (`M2`) All-Intra FPGA Golden Model trên `full_90f`

> [!NOTE]
> **Đính chính đối chứng `libx265` và dữ liệu tái sử dụng (giữ nguyên bảng số liệu lịch sử của tag `gen2-all-intra-ip`):**
> - Các dòng `x265-*` trong bảng lịch sử này được tái sử dụng từ Gen 1 qua `ffmpeg -c:v libx265` khi chưa tắt SEI mặc định (`info=1`) và chưa tách overhead `ffmpeg` (`+45` đến `+50 MiB`), nên các nhận xét lịch sử so sánh `"~12% RAM của x265-slow"` và `"vượt x265-slow (+8.22%)"` không còn hiệu lực.
> - Dòng `edabk-exact (1T)` trong bảng dưới đây tái sử dụng đường RD lịch sử từ Gen 1 ([`gen1-full90f-results.json`](./data/gen1-full90f-results.json)); phần FPS và RAM của nó thuộc phiên chạy Gen 1.
> - Kết quả đo mới tại [gen2-baseline-x265cli-full90f.md](./gen2-baseline-x265cli-full90f.md) (`x265` CLI `--no-info --recon`, mọi encoder của từng clip chạy mới trên cùng runner trong 4 job clip riêng) cho thấy tính theo **trung bình 4 clip**, `edabk-fast` (`1x1`, `2x1-lf0`, `2x2-lf0`) thấp hơn `x265-medium` (`-1.25%`, `-0.80%`, `-0.13%` BD-Y trực tiếp), nhưng mục tiêu cạnh tranh với `x265-slow` trong `NFR-02` hiện chưa đạt (`+3.84%` đến `+5.05%` BD-Y trực tiếp). Peak RAM của `edabk-fast` gọn hơn `x265` CLI khoảng `2.8x` ở 720p (`14.8–15.2` vs `41.3–43.1 MiB`) và `3.1–3.2x` ở 1080p (`24.5–25.1` vs `77.6–79.3 MiB`).

## 1. Thông tin phiên đo và môi trường

| Hạng mục | Giá trị |
|---|---|
| Mốc chốt / Tag | `gen2-all-intra-ip` |
| Commit đo đạc | `f4afb8b` (`main`, sau PR #21 `#6`, PR #23 `#14`, PR #24–#26 hardening/F12/V05/V06) |
| GitHub Actions Run | [`48973790546`](https://github.com/ngvanhoi/edabk-hevc/actions/runs/48973790546) (workflow `benchmark-full90f.yml`, 4 job clip song song và `aggregate`; đối chứng baseline `1x1` trên `bb62043` ở run [`48966578130`](https://github.com/ngvanhoi/edabk-hevc/actions/runs/48966578130)) |
| Môi trường runner | `ubuntu-latest` (`AMD EPYC 9V74`, 4 vCPU, `g++ 15.2.0`, `ffmpeg 8.0.1`) |
| Cấu hình build | Release chuẩn (`EDABK_ENABLE_BENCH_COUNTERS=OFF`) cho thời gian/RAM và Release stats (`ON`, `--stats-qps 32`) cho chỉ số tải phần cứng; All-Intra Main 8-bit 4:2:0, 1 luồng (`1T`) |
| Bộ dữ liệu | `full_90f`: 4 clip x 90 frame x 4 QP (`22, 27, 32, 37`) x 3 cấu hình (`1x1`, `2x1-lf0`, `2x2-lf0`), kiểm SHA-256 từng byte từ pre-release `datasets-full90f` |
| Anchor JSON tái sử dụng | [`docs/reports/data/gen1-full90f-results.json`](./data/gen1-full90f-results.json) cho `edabk-exact (1T)` và `libx265` |
| Giải mã đối chứng | HM 20.0 `TAppDecoderStatic` (`ecca89f`), khớp 100% từng byte `rec.yuv` trên `4.320/4.320` frame `--mode=fast` |
| Dữ liệu JSON lưu trữ | [`docs/reports/data/gen2-full90f-results.json`](./data/gen2-full90f-results.json) |

## 2. Kết quả chi tiết `full_90f` (`QP = 32` và BD-rate `{22, 27, 32, 37}`)

| Clip | Config | QP32 FPS | QP32 Peak MiB | QP32 kbps | QP32 Y-PSNR (dB) | BD-rate Y | BD-rate YUV | avg TU/CTU | max TU/CTU | CABAC_est/CTU | CABAC_estBit/CTU |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| `FourPeople_720p60` | `edabk-exact (1T)` | 0.31 | 52.4 | 11378.8 | 38.405 | +0.00% | +0.00% | — | — | — | — |
| `FourPeople_720p60` | `x265-ultrafast (1T)` | 12.89 | 121.6 | 14618.8 | 37.770 | +39.87% | +34.69% | — | — | — | — |
| `FourPeople_720p60` | `x265-medium (1T)` | 3.45 | 121.2 | 13113.2 | 38.480 | +13.02% | +12.79% | — | — | — | — |
| `FourPeople_720p60` | `x265-slow (1T)` | 2.32 | 122.7 | 12058.5 | 38.132 | +9.32% | +9.96% | — | — | — | — |
| `FourPeople_720p60` | `x265-medium (MT)` | 8.70 | 143.0 | 13138.5 | 38.480 | — | — | — | — | — | — |
| `FourPeople_720p60` | `edabk-fast (1T)` | 1.38 | 15.1 | 11703.7 | 38.276 | +5.00% | +3.46% | 1025.9 | 2040 | 0.0 | 0.0 |
| `FourPeople_720p60` | `edabk-fast-t2x1-lf0 (1T)` | 1.38 | 14.8 | 11748.1 | 38.274 | +5.40% | +3.88% | 1028.3 | 2040 | 0.0 | 0.0 |
| `FourPeople_720p60` | `edabk-fast-t2x2-lf0 (1T)` | 1.38 | 15.0 | 11833.0 | 38.264 | +6.24% | +4.71% | 1029.3 | 2040 | 0.0 | 0.0 |
| `KristenAndSara_720p60` | `edabk-exact (1T)` | 0.49 | 51.9 | 8107.4 | 39.430 | +0.00% | +0.00% | — | — | — | — |
| `KristenAndSara_720p60` | `x265-ultrafast (1T)` | 18.52 | 119.9 | 11404.8 | 38.754 | +54.80% | +50.27% | — | — | — | — |
| `KristenAndSara_720p60` | `x265-medium (1T)` | 4.98 | 121.7 | 9765.2 | 39.528 | +16.99% | +17.13% | — | — | — | — |
| `KristenAndSara_720p60` | `x265-slow (1T)` | 3.58 | 122.9 | 8932.6 | 39.187 | +12.89% | +13.84% | — | — | — | — |
| `KristenAndSara_720p60` | `x265-medium (MT)` | 12.64 | 144.0 | 9795.5 | 39.526 | — | — | — | — | — | — |
| `KristenAndSara_720p60` | `edabk-fast (1T)` | 1.46 | 15.0 | 8381.3 | 39.345 | +5.00% | +4.09% | 790.8 | 2032 | 0.0 | 0.0 |
| `KristenAndSara_720p60` | `edabk-fast-t2x1-lf0 (1T)` | 1.45 | 15.1 | 8459.0 | 39.346 | +5.91% | +5.09% | 793.3 | 2036 | 0.0 | 0.0 |
| `KristenAndSara_720p60` | `edabk-fast-t2x2-lf0 (1T)` | 1.45 | 15.0 | 8542.7 | 39.341 | +6.90% | +6.11% | 797.5 | 2036 | 0.0 | 0.0 |
| `PedestrianArea_1080p25` | `edabk-exact (1T)` | 0.15 | 112.0 | 5241.0 | 39.248 | +0.00% | +0.00% | — | — | — | — |
| `PedestrianArea_1080p25` | `x265-ultrafast (1T)` | 6.20 | 199.1 | 6501.2 | 39.120 | +28.03% | +24.53% | — | — | — | — |
| `PedestrianArea_1080p25` | `x265-medium (1T)` | 1.66 | 199.6 | 6242.7 | 39.389 | +13.65% | +13.51% | — | — | — | — |
| `PedestrianArea_1080p25` | `x265-slow (1T)` | 1.20 | 202.2 | 5445.9 | 39.062 | +7.95% | +8.92% | — | — | — | — |
| `PedestrianArea_1080p25` | `x265-medium (MT)` | 3.90 | 229.1 | 6263.8 | 39.388 | — | — | — | — | — | — |
| `PedestrianArea_1080p25` | `edabk-fast (1T)` | 0.64 | 24.6 | 5374.2 | 39.160 | +5.16% | +3.41% | 962.5 | 2016 | 0.0 | 0.0 |
| `PedestrianArea_1080p25` | `edabk-fast-t2x1-lf0 (1T)` | 0.64 | 24.5 | 5388.8 | 39.159 | +5.44% | +3.68% | 964.2 | 2016 | 0.0 | 0.0 |
| `PedestrianArea_1080p25` | `edabk-fast-t2x2-lf0 (1T)` | 0.64 | 24.5 | 5426.9 | 39.156 | +6.14% | +4.36% | 967.8 | 2016 | 0.0 | 0.0 |
| `Tractor_1080p25` | `edabk-exact (1T)` | 0.18 | 115.9 | 12488.7 | 37.856 | +0.00% | +0.00% | — | — | — | — |
| `Tractor_1080p25` | `x265-ultrafast (1T)` | 6.08 | 202.6 | 14498.5 | 37.750 | +18.30% | +16.59% | — | — | — | — |
| `Tractor_1080p25` | `x265-medium (1T)` | 1.57 | 202.4 | 14098.3 | 38.016 | +9.24% | +8.73% | — | — | — | — |
| `Tractor_1080p25` | `x265-slow (1T)` | 1.06 | 202.2 | 12375.8 | 37.654 | +2.74% | +3.38% | — | — | — | — |
| `Tractor_1080p25` | `x265-medium (MT)` | 3.72 | 232.6 | 14121.0 | 38.016 | — | — | — | — | — | — |
| `Tractor_1080p25` | `edabk-fast (1T)` | 0.57 | 24.8 | 12600.7 | 37.811 | +1.92% | +2.34% | 1592.6 | 2036 | 0.0 | 0.0 |
| `Tractor_1080p25` | `edabk-fast-t2x1-lf0 (1T)` | 0.57 | 24.8 | 12643.5 | 37.810 | +2.25% | +2.67% | 1593.9 | 2028 | 0.0 | 0.0 |
| `Tractor_1080p25` | `edabk-fast-t2x2-lf0 (1T)` | 0.57 | 24.8 | 12688.8 | 37.808 | +2.62% | +3.03% | 1595.2 | 2032 | 0.0 | 0.0 |

## 3. Trung bình BD-rate, RAM đỉnh, tải phần cứng và đối chiếu nghiệm thu Gen 2

| Config (`1T`) | Avg BD-rate Y (`full_90f`) | Avg BD-rate YUV (`full_90f`) | Peak RAM 720p / 1080p (QP 22–37) | QP32 `avg TU/CTU` | QP32 `max TU/CTU` | Clips |
|---|---:|---:|---|---:|---:|---:|
| `edabk-fast (1T)` (`1x1`) | `+4.27%` | `+3.33%` | `14.8–15.1` / `24.6–25.0 MiB` | `790.8–1592.6` | `2,016–2,040` | 4 |
| `edabk-fast-t2x1-lf0 (1T)` (`2x1`) | `+4.75%` | `+3.83%` | `14.8–15.2` / `24.5–25.1 MiB` | `793.3–1593.9` | `2,016–2,040` | 4 |
| `edabk-fast-t2x2-lf0 (1T)` (`2x2`) | `+5.47%` | `+4.55%` | `14.9–15.2` / `24.5–25.2 MiB` | `797.5–1595.2` | `2,016–2,040` | 4 |
| `x265-slow (1T)` | `+8.22%` | `+9.03%` | `122.7–122.9` / `202.2 MiB` | — | — | 4 |
| `x265-medium (1T)` | `+13.22%` | `+13.04%` | `121.2–121.7` / `199.6–202.4 MiB` | — | — | 4 |
| `x265-ultrafast (1T)` | `+35.25%` | `+31.52%` | `119.9–121.6` / `199.1–202.6 MiB` | — | — | 4 |

- So sánh với Gen 1: `edabk-fast (1T)` `1x1` giữ nguyên `+4.27%` BD-Y / `+3.33%` BD-YUV (`0.00%` sai lệch từ 1-pass CTU Streaming), trong khi RAM đỉnh giảm khoảng `3.3x` ở 720p (`49.1–49.4` xuống `14.8–15.1 MiB`) và khoảng `4.1x` ở 1080p (`100.8–104.1` xuống `24.6–25.0 MiB`), chỉ bằng khoảng `12%` RAM của `x265-slow`.
- Kết quả đa nhân Tile độc lập (`2x2`, `LFCrossTileBoundaryFlag=0`): `+5.47%` BD-Y / `+4.55%` BD-YUV, thấp hơn ngưỡng Gen 2 (`<= +8.0%..+8.5%`) và vượt `x265-slow` (`+8.22%`) trên cả 4/4 clip.
- Số đo Screen Content bổ sung (`screen_content_9f`, `BasketballDrillText_832x480_50`) được ghi nhận chi tiết tại [issue-06-tiles-wpp-slices.md](./issue-06-tiles-wpp-slices.md) (`2x2-lf0`: `+6.06%` BD-Y) và [issue-14-ctu-streaming.md](./issue-14-ctu-streaming.md) (`1x1`: `+4.67%` BD-Y, RAM đỉnh giảm từ `42.2` xuống `11.1 MiB`).
- Tổng hợp kiểm chứng `VER-01`, `HW-01`, `HW-02`, `HW-03` và `NFR-02`:
  - `VER-01.1` và `VER-01.2`: Release `ctest` (`ModelTests` và `CliIoRegression`) PASS 2/2; `test/test_cli_io.py --require-hm-decoder` PASS 181/181; Debug ASan/UBSan/LSan `ctest` PASS 2/2 (gồm stress test V05 ở `QP=0` cho Tiles không đều, WPP, Multi-Slice và `assert` bất biến dung lượng CABAC ở Debug).
  - `VER-01.3`: `--mode=exact` khớp HM 20.0 (6/6 standalone và 234/234 ca hợp lệ trên `verify_hm_matrix.py`, cộng 1 ca HM từ chối đã ghi nhận).
  - `VER-01.4`: `4.320/4.320` frame `--mode=fast` trên `full_90f` (`1x1`, `2x1-lf0`, `2x2-lf0`) giải mã qua HM 20.0 `TAppDecoderStatic` khớp 100% từng byte `rec.yuv`.
  - `HW-01`..`HW-03`: 0 cấp phát heap theo CTU (đã pre-reserve `16 KiB/CTU` cho bộ đệm CABAC substream ở ca xấu nhất `QP=0`), 0 đệ quy, 0 `float`/`double`, `CABAC_est/CTU = 0.0`, `CABAC_estBit/CTU = 0.0`, `max TU/CTU <= 2,040`.

## 4. Bàn giao Sync 2 (`gen2-all-intra-ip`) và lộ trình nối tiếp Gen 2.1

Tag `gen2-all-intra-ip` chốt mốc Gen 2 và đóng Milestone `M2`.

- Luồng FPGA (`M3` / `#15–#19`): đối chiếu trực tiếp tag `gen2-all-intra-ip` để hoàn thiện đặc tả giao diện `ARM-PL/DDR`, bộ golden test vector 6 khối, và triển khai các khối RTL (`CABAC`, `2D Transform/Quant`, `IntraPrediction`, `DBF(-4,-4)`, `SAO(-5,-5)`).
- Luồng tối ưu tiếp nối (`Gen 2.1`): dùng [`docs/reports/data/gen2-full90f-results.json`](./data/gen2-full90f-results.json) làm baseline đối chứng A/B để tối ưu tải RMD (`SATD samples/CTU`), phá vòng phản hồi tái tạo/MPM cho `IntraPreAnalysis`, và tách rõ kiến trúc 2 tầng `IntraPreAnalysis` / `IntraRdoSearch` trước khi gắn tag `gen2.1-rmd-opt`.
