# Báo cáo mốc chuẩn Gen 2 (`full_90f`) đối chứng công bằng với `x265` CLI

## 1. Thông tin phiên đo và môi trường

| Hạng mục | Giá trị |
|---|---|
| Mốc tham chiếu | Baseline chuẩn sau PR `#33` (`#28`) và PR `#35` (`x265` CLI, `--recon`, `--no-info`) |
| Commit đo đạc | `f8df94a` (`main`; PR `#33` của `#28` đã đối chứng `26/26` ca byte-exact cả `str.bin` lẫn `rec.yuv` với `gen2-all-intra-ip` `e6ea55c` trên `quick_9f` + `screen_content_9f` + padding tại [issue-28-rmd-tu-counters-orig-view.md](./issue-28-rmd-tu-counters-orig-view.md); trên `full_90f`, `48/48` lượt `edabk-fast` khớp `0` sai lệch về số byte, bitrate, `Y-PSNR` và `YUV-PSNR` so với [`gen2-full90f-results.json`](./data/gen2-full90f-results.json)) |
| GitHub Actions Run | [`49076775147`](https://github.com/ngvanhoi/edabk-hevc/actions/runs/49076775147) (workflow `benchmark-full90f.yml`, 4 job riêng theo từng clip và `aggregate`) |
| Môi trường runner | `ubuntu-latest` (`AMD EPYC 9V74`, 4 vCPU, `g++ 15.2.0`, `x265 4.1+1-1d117be` AVX2, `ffmpeg 8.0.1`) |
| Cấu hình mã hóa | All-Intra Main 8-bit 4:2:0 (`cfg_sha256`: `9298b709...76a74f862b`), `EDABK_ENABLE_BENCH_COUNTERS=OFF` cho thời gian/RAM và `ON` (`--stats-qps 32`) cho chỉ số tải phần cứng |
| Cấu hình `x265` CLI | `--tune psnr --aq-mode 0 --ipratio 1.0 --keyint 1 --min-keyint 1 --repeat-headers --no-info --recon` (`x265_info=False`, `x265_runner="x265-cli"`, `x265_recon=True`) |
| Bộ dữ liệu và phạm vi chạy | `full_90f`: 4 clip × 90 frame × 4 QP (`22, 27, 32, 37`), `reused=None`; trong phạm vi từng clip, mọi encoder (`edabk-exact`, `edabk-fast` 3 cấu hình Tile, 4 preset `x265` CLI + `MT`) chạy mới trên cùng runner, còn 4 clip chạy ở 4 job song song tách biệt |
| Giải mã đối chứng | HM 20.0 `TAppDecoderStatic` (`ecca89f`), kiểm tra đủ kích thước `rec.yuv` và khớp 100% từng byte `rec.yuv` trên toàn bộ `11.880` frame |
| Dữ liệu JSON gốc | [`docs/reports/data/gen2-baseline-full90f-results.json`](./data/gen2-baseline-full90f-results.json) |

## 2. Kết quả chi tiết theo từng chuỗi (`QP = 32` và BD-rate `{22, 27, 32, 37}`)

Anchor BD-rate: `edabk-exact (1T)` (`0.00%`).

| Clip | Config | QP32 FPS | QP32 Peak MiB | QP32 kbps | QP32 Y-PSNR (dB) | BD-rate Y | BD-rate YUV | avg TU/CTU | max TU/CTU | CABAC_est/CTU | CABAC_estBit/CTU |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| `FourPeople_720p60` | `edabk-exact (1T)` | 0.40 | 38.8 | 11378.8 | 38.405 | +0.00% | +0.00% | 7411.1 | 8770 | 15924.7 | 7411.1 |
| `FourPeople_720p60` | `edabk-fast (1T)` | 1.38 | 15.1 | 11703.7 | 38.276 | +5.00% | +3.46% | 1025.9 | 2040 | 0.0 | 0.0 |
| `FourPeople_720p60` | `edabk-fast-t2x1-lf0 (1T)` | 1.38 | 14.8 | 11748.1 | 38.274 | +5.40% | +3.88% | 1028.3 | 2040 | 0.0 | 0.0 |
| `FourPeople_720p60` | `edabk-fast-t2x2-lf0 (1T)` | 1.38 | 14.9 | 11833.0 | 38.264 | +6.24% | +4.71% | 1029.3 | 2040 | 0.0 | 0.0 |
| `FourPeople_720p60` | `x265-ultrafast (1T)` | 16.36 | 41.4 | 13522.5 | 37.770 | +31.17% | +26.22% | — | — | — | — |
| `FourPeople_720p60` | `x265-medium (1T)` | 4.44 | 42.8 | 12020.3 | 38.480 | +4.65% | +4.55% | — | — | — | — |
| `FourPeople_720p60` | `x265-slow (1T)` | 3.00 | 42.8 | 10965.6 | 38.132 | +0.76% | +1.58% | — | — | — | — |
| `FourPeople_720p60` | `x265-veryslow (1T)` | 2.37 | 42.7 | 10917.4 | 38.149 | +0.06% | +0.74% | — | — | — | — |
| `FourPeople_720p60` | `x265-medium (MT)` | 11.18 | 65.5 | 12048.5 | 38.480 | — | — | — | — | — | — |
| `KristenAndSara_720p60` | `edabk-exact (1T)` | 0.56 | 38.3 | 8107.4 | 39.430 | +0.00% | +0.00% | 7295.4 | 8765 | 15824.3 | 7295.4 |
| `KristenAndSara_720p60` | `edabk-fast (1T)` | 2.41 | 14.9 | 8381.3 | 39.345 | +5.00% | +4.09% | 790.8 | 2032 | 0.0 | 0.0 |
| `KristenAndSara_720p60` | `edabk-fast-t2x1-lf0 (1T)` | 2.39 | 14.9 | 8459.0 | 39.346 | +5.91% | +5.09% | 793.3 | 2036 | 0.0 | 0.0 |
| `KristenAndSara_720p60` | `edabk-fast-t2x2-lf0 (1T)` | 2.40 | 14.8 | 8542.7 | 39.341 | +6.90% | +6.11% | 797.5 | 2036 | 0.0 | 0.0 |
| `KristenAndSara_720p60` | `x265-ultrafast (1T)` | 21.43 | 41.3 | 10308.4 | 38.754 | +42.56% | +38.31% | — | — | — | — |
| `KristenAndSara_720p60` | `x265-medium (1T)` | 6.22 | 42.6 | 8672.2 | 39.528 | +5.32% | +5.58% | — | — | — | — |
| `KristenAndSara_720p60` | `x265-slow (1T)` | 4.41 | 42.7 | 7839.6 | 39.187 | +0.93% | +2.11% | — | — | — | — |
| `KristenAndSara_720p60` | `x265-veryslow (1T)` | 3.41 | 42.8 | 7780.0 | 39.198 | +0.05% | +1.05% | — | — | — | — |
| `KristenAndSara_720p60` | `x265-medium (MT)` | 16.64 | 65.6 | 8705.4 | 39.526 | — | — | — | — | — | — |
| `PedestrianArea_1080p25` | `edabk-exact (1T)` | 0.17 | 82.9 | 5241.0 | 39.248 | +0.00% | +0.00% | 7647.2 | 8552 | 16631.3 | 7647.2 |
| `PedestrianArea_1080p25` | `edabk-fast (1T)` | 0.64 | 24.6 | 5374.2 | 39.160 | +5.16% | +3.41% | 962.5 | 2016 | 0.0 | 0.0 |
| `PedestrianArea_1080p25` | `edabk-fast-t2x1-lf0 (1T)` | 0.64 | 24.5 | 5388.8 | 39.159 | +5.44% | +3.68% | 964.2 | 2016 | 0.0 | 0.0 |
| `PedestrianArea_1080p25` | `edabk-fast-t2x2-lf0 (1T)` | 0.64 | 24.6 | 5426.9 | 39.156 | +6.14% | +4.36% | 967.8 | 2016 | 0.0 | 0.0 |
| `PedestrianArea_1080p25` | `x265-ultrafast (1T)` | 5.99 | 77.6 | 6044.0 | 39.120 | +20.47% | +17.25% | — | — | — | — |
| `PedestrianArea_1080p25` | `x265-medium (1T)` | 1.61 | 78.0 | 5786.9 | 39.389 | +6.39% | +6.44% | — | — | — | — |
| `PedestrianArea_1080p25` | `x265-slow (1T)` | 1.18 | 77.8 | 4990.1 | 39.062 | +0.38% | +1.64% | — | — | — | — |
| `PedestrianArea_1080p25` | `x265-veryslow (1T)` | 0.95 | 77.8 | 4976.9 | 39.074 | -0.25% | +0.93% | — | — | — | — |
| `PedestrianArea_1080p25` | `x265-medium (MT)` | 3.51 | 113.7 | 5809.2 | 39.388 | — | — | — | — | — | — |
| `Tractor_1080p25` | `edabk-exact (1T)` | 0.20 | 86.7 | 12488.7 | 37.856 | +0.00% | +0.00% | 7726.0 | 8658 | 16757.2 | 7726.0 |
| `Tractor_1080p25` | `edabk-fast (1T)` | 0.55 | 24.7 | 12600.7 | 37.811 | +1.92% | +2.34% | 1592.6 | 2036 | 0.0 | 0.0 |
| `Tractor_1080p25` | `edabk-fast-t2x1-lf0 (1T)` | 0.54 | 24.7 | 12643.5 | 37.810 | +2.25% | +2.67% | 1593.9 | 2028 | 0.0 | 0.0 |
| `Tractor_1080p25` | `edabk-fast-t2x2-lf0 (1T)` | 0.55 | 24.7 | 12688.8 | 37.808 | +2.62% | +3.03% | 1595.2 | 2032 | 0.0 | 0.0 |
| `Tractor_1080p25` | `x265-ultrafast (1T)` | 6.79 | 78.1 | 14041.3 | 37.750 | +15.13% | +13.53% | — | — | — | — |
| `Tractor_1080p25` | `x265-medium (1T)` | 1.78 | 78.6 | 13642.5 | 38.016 | +6.17% | +5.75% | — | — | — | — |
| `Tractor_1080p25` | `x265-slow (1T)` | 1.19 | 78.2 | 11920.0 | 37.654 | -0.45% | +0.29% | — | — | — | — |
| `Tractor_1080p25` | `x265-veryslow (1T)` | 0.96 | 78.6 | 11898.8 | 37.663 | -0.80% | -0.03% | — | — | — | — |
| `Tractor_1080p25` | `x265-medium (MT)` | 4.86 | 114.3 | 13666.4 | 38.016 | — | — | — | — | — | — |

## 3. Trung bình BD-rate, Peak RAM và FPS trên `full_90f`

| Config (`1T`) | Avg BD-rate Y | Avg BD-rate YUV | Peak RAM 720p (QP 22–37) | Peak RAM 1080p (QP 22–37) | QP32 FPS (720p / 1080p) | Clips |
|---|---:|---:|---|---|---|---:|
| `edabk-exact (1T)` (HM 20.0) | `+0.00%` | `+0.00%` | `37.4–40.7 MiB` | `79.0–88.6 MiB` | `0.40–0.56` / `0.17–0.20` | 4 |
| `edabk-fast (1T)` (`1x1`) | `+4.27%` | `+3.33%` | `14.9–15.2 MiB` | `24.5–25.0 MiB` | `1.38–2.41` / `0.55–0.64` | 4 |
| `edabk-fast-t2x1-lf0 (1T)` (`2x1`) | `+4.75%` | `+3.83%` | `14.8–15.1 MiB` | `24.5–25.1 MiB` | `1.38–2.39` / `0.54–0.64` | 4 |
| `edabk-fast-t2x2-lf0 (1T)` (`2x2`) | `+5.47%` | `+4.55%` | `14.8–15.1 MiB` | `24.5–25.0 MiB` | `1.38–2.40` / `0.55–0.64` | 4 |
| `x265-ultrafast (1T)` (CLI) | `+27.33%` | `+23.83%` | `41.3–41.9 MiB` | `77.6–79.2 MiB` | `16.36–21.43` / `5.99–6.79` | 4 |
| `x265-medium (1T)` (CLI) | `+5.63%` | `+5.58%` | `42.6–43.1 MiB` | `77.7–79.2 MiB` | `4.44–6.22` / `1.61–1.78` | 4 |
| `x265-slow (1T)` (CLI) | `+0.41%` | `+1.41%` | `42.6–43.0 MiB` | `77.7–79.3 MiB` | `3.00–4.41` / `1.18–1.19` | 4 |
| `x265-veryslow (1T)` (CLI) | `-0.24%` | `+0.67%` | `42.6–43.1 MiB` | `77.7–79.1 MiB` | `2.37–3.41` / `0.95–0.96` | 4 |

Tham chiếu đa luồng ở `QP = 32`: `x265-medium (MT)` đạt `11.18–16.64 FPS` (`65.5–65.6 MiB`) ở 720p và `3.51–4.86 FPS` (`113.7–114.3 MiB`) ở 1080p.

### Bảng BD-rate tính trực tiếp với anchor `x265-medium (1T)` và `x265-slow (1T)`

| Config (`edabk-fast`, `1T`) | Anchor tham chiếu (`0.00%`) | `FourPeople` (Y / YUV) | `KristenAndSara` (Y / YUV) | `PedestrianArea` (Y / YUV) | `Tractor` (Y / YUV) | Trung bình 4 clip (Y / YUV) |
|---|---|---:|---:|---:|---:|---:|
| `edabk-fast (1T)` (`1x1`) | `x265-medium (1T)` | `+0.36% / -1.03%` | `-0.28% / -1.40%` | `-1.11% / -2.82%` | `-3.98% / -3.22%` | **`-1.25% / -2.12%`** |
| `edabk-fast-t2x1-lf0 (1T)` (`2x1`) | `x265-medium (1T)` | `+0.74% / -0.63%` | `+0.57% / -0.46%` | `-0.85% / -2.57%` | `-3.67% / -2.90%` | **`-0.80% / -1.64%`** |
| `edabk-fast-t2x2-lf0 (1T)` (`2x2`) | `x265-medium (1T)` | `+1.54% / +0.17%` | `+1.50% / +0.51%` | `-0.20% / -1.93%` | `-3.34% / -2.58%` | **`-0.13% / -0.96%`** |
| `edabk-fast (1T)` (`1x1`) | `x265-slow (1T)` | `+4.20% / +1.83%` | `+4.03% / +1.93%` | `+4.76% / +1.72%` | `+2.38% / +2.04%` | **`+3.84% / +1.88%`** |
| `edabk-fast-t2x1-lf0 (1T)` (`2x1`) | `x265-slow (1T)` | `+4.60% / +2.24%` | `+4.94% / +2.91%` | `+5.04% / +1.99%` | `+2.72% / +2.38%` | **`+4.32% / +2.38%`** |
| `edabk-fast-t2x2-lf0 (1T)` (`2x2`) | `x265-slow (1T)` | `+5.45% / +3.07%` | `+5.92% / +3.91%` | `+5.74% / +2.67%` | `+3.09% / +2.74%` | **`+5.05% / +3.10%`** |

## 4. Tải tính toán phần cứng (`#28`, `QP = 32`)

| Clip | Config | `RMD/CTU` | `SATD_pels/CTU` (avg / max) | `TU/CTU` (avg / max) | `TU_pels/CTU` (avg / max) | `TU/CTU` theo kích thước (`4×4 / 8×8 / 16×16 / 32×32`) |
|---|---|---:|---|---|---|---|
| `FourPeople_720p60` | `edabk-exact (1T)` | 319.58 | 666027 / 716800 | 7411.1 / 8770 | 235031 / 267904 | 6330.1 / 896.3 / 146.8 / 37.9 |
| `FourPeople_720p60` | `edabk-fast (1T)` | 157.98 | 523244 / 716800 | 1025.9 / 2040 | 66910 / 92544 | 664.9 / 246.7 / 99.6 / 14.6 |
| `FourPeople_720p60` | `edabk-fast-t2x1-lf0 (1T)` | 158.39 | 523773 / 716800 | 1028.3 / 2040 | 66977 / 92544 | 666.8 / 247.2 / 99.7 / 14.6 |
| `FourPeople_720p60` | `edabk-fast-t2x2-lf0 (1T)` | 158.59 | 523866 / 716800 | 1029.3 / 2040 | 66991 / 92544 | 667.9 / 247.2 / 99.7 / 14.6 |
| `KristenAndSara_720p60` | `edabk-exact (1T)` | 319.58 | 666027 / 716800 | 7295.4 / 8765 | 234212 / 270048 | 6234.6 / 868.5 / 153.8 / 38.6 |
| `KristenAndSara_720p60` | `edabk-fast (1T)` | 117.64 | 464323 / 716800 | 790.8 / 2032 | 59374 / 92416 | 483.2 / 198.9 / 94.3 / 14.4 |
| `KristenAndSara_720p60` | `edabk-fast-t2x1-lf0 (1T)` | 118.08 | 464816 / 716800 | 793.3 / 2036 | 59438 / 92480 | 485.2 / 199.3 / 94.3 / 14.4 |
| `KristenAndSara_720p60` | `edabk-fast-t2x2-lf0 (1T)` | 118.78 | 465942 / 716800 | 797.5 / 2036 | 59582 / 92480 | 488.3 / 200.4 / 94.4 / 14.4 |
| `PedestrianArea_1080p25` | `edabk-exact (1T)` | 338.24 | 699934 / 716800 | 7647.2 / 8552 | 245868 / 266912 | 6521.8 / 920.5 / 165.5 / 39.3 |
| `PedestrianArea_1080p25` | `edabk-fast (1T)` | 143.74 | 529271 / 716800 | 962.5 / 2016 | 67488 / 92160 | 586.3 / 258.6 / 102.7 / 14.9 |
| `PedestrianArea_1080p25` | `edabk-fast-t2x1-lf0 (1T)` | 144.04 | 529594 / 716800 | 964.2 / 2016 | 67529 / 92160 | 587.7 / 258.9 / 102.7 / 14.9 |
| `PedestrianArea_1080p25` | `edabk-fast-t2x2-lf0 (1T)` | 144.72 | 530175 / 716800 | 967.8 / 2016 | 67605 / 92160 | 591.0 / 259.2 / 102.7 / 14.9 |
| `Tractor_1080p25` | `edabk-exact (1T)` | 338.24 | 699934 / 716800 | 7726.0 / 8658 | 247925 / 269984 | 6599.1 / 913.9 / 174.8 / 38.2 |
| `Tractor_1080p25` | `edabk-fast (1T)` | 260.93 | 640611 / 716800 | 1592.6 / 2036 | 82050 / 92480 | 1148.2 / 322.1 / 107.1 / 15.3 |
| `Tractor_1080p25` | `edabk-fast-t2x1-lf0 (1T)` | 261.18 | 640797 / 716800 | 1593.9 / 2028 | 82075 / 92352 | 1149.4 / 322.1 / 107.1 / 15.3 |
| `Tractor_1080p25` | `edabk-fast-t2x2-lf0 (1T)` | 261.43 | 640980 / 716800 | 1595.2 / 2032 | 82100 / 92416 | 1150.6 / 322.2 / 107.1 / 15.3 |

## 5. Kết luận chính và lưu ý về tính công bằng phép đo

- **Hiệu quả nén thực tế so với `x265` CLI (`--no-info`) và đối chiếu `NFR-02`:**
  - **So với `x265-medium (1T)`:** Tính trên **trung bình 4 clip**, cả 3 cấu hình `edabk-fast` đều thấp hơn `x265-medium` (`-1.25%` BD-Y / `-2.12%` BD-YUV với `1x1`, `-0.80% / -1.64%` với `2x1-lf0`, `-0.13% / -0.96%` với `2x2-lf0`). Riêng theo từng chuỗi, `edabk-fast` vẫn cao hơn `x265-medium` về BD-Y trên `FourPeople` (`+0.36%` đến `+1.54%`) và trên `KristenAndSara` ở cấu hình 2–4 tiles (`+0.57%` đến `+1.50%`), chủ yếu thắng ở `PedestrianArea` và `Tractor`.
  - **So với `x265-slow (1T)` và mục tiêu `NFR-02`:** `edabk-fast` đã đạt trần BD-Y so với HM 20.0 trong `NFR-02` (`<= +8.0%..+8.5%`), nhưng **mục tiêu cạnh tranh với `x265-slow` trong `NFR-02` hiện chưa đạt** (BD-rate trực tiếp so với `x265-slow` là `+3.84%` đến `+5.05%` BD-Y và `+1.88%` đến `+3.10%` BD-YUV). Đây là mục tiêu nghiên cứu dài hạn sau pha chuẩn hóa Gen 2.1.
- **Peak RAM thực tế (không cộng overhead `ffmpeg`):** Ở `1080p`, `edabk-fast` dùng `24.5–25.1 MiB`, thấp hơn khoảng `3.1–3.2x` so với `x265` CLI (`77.6–79.3 MiB`, `1T`) và thấp hơn khoảng `3.3–3.5x` so với `edabk-exact` (`79.0–88.6 MiB`). Ở `720p`, `edabk-fast` dùng `14.8–15.2 MiB`, thấp hơn khoảng `2.8x` so với `x265` CLI (`41.3–43.1 MiB`, `1T`). Trong phạm vi từng clip, mọi encoder đều chạy trên cùng runner (4 clip chạy trên 4 job CI tách biệt).
- **Tải phần cứng và trọng tâm Gen 2.1 (`#29`):** Trên cả 4 chuỗi, `max SATD_pels/CTU` của `edabk-fast` vẫn chạm trần `716.800` bằng `edabk-exact`, cho thấy bước RMD (`#29`) là nút thắt cần rút gọn trước khi chuyển toàn bộ sang RTL ở `M3`. Tỷ lệ tăng tốc phần mềm `edabk-fast / edabk-exact` ở `QP = 32` đạt `2.75x–4.30x` (trên mã nguồn C++ scalar thuần, trong khi `x265` dùng assembly AVX2 nên không dùng FPS CPU để kết luận trực tiếp thông lượng phần cứng FPGA).
- **Chênh lệch BD-Y và BD-YUV (giả thuyết cần kiểm chứng thêm):** Trên `full_90f`, `x265-slow` đạt `+0.41%` BD-Y nhưng `+1.41%` BD-YUV so với `edabk-exact`. Một giả thuyết kỹ thuật là `edabk` / `HM` dùng trọng số méo Chroma theo bảng Chroma QP 4:2:0 trong `EncLib`, nhưng nguyên nhân chi tiết về phân bổ bit Luma/Chroma nội bộ của `x265` chưa được tách đo thực nghiệm ở lượt chạy này. Các báo cáo kế tiếp luôn trình bày song song cả `BD-Y` và `BD-YUV`.
- **Vai trò mốc neo:** [`docs/reports/data/gen2-baseline-full90f-results.json`](./data/gen2-baseline-full90f-results.json) là tệp `--anchor-json` mặc định cho mọi phép đo `full_90f` ở Gen 2.1.
