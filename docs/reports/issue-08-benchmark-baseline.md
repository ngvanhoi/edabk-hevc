# Báo cáo Tổng kết Issue #8 — Benchmark Mốc Baseline (`--mode=exact` vs `libx265`)

- **GitHub Issue:** [#8 — Chuẩn hóa benchmark CPU, RAM, BD-rate (vs libx265) và chỉ số tải FPGA](https://github.com/ngvanhoi/edabk-hevc/issues/8)
- **Script benchmark:** [benchmark_edabk.py](../../test/benchmark_edabk.py)
- **Header đếm tải phần cứng (tùy chọn biên dịch):** [BenchCounters.h](../../source/Lib/CommonLib/BenchCounters.h) (`EDABK_ENABLE_BENCH_COUNTERS=OFF` mặc định = zero overhead ở bản Release)

---

## 1. Cấu hình phép đo & Bộ dữ liệu

- **Compiler & Build:** `GCC 15.2.0`, `-DCMAKE_BUILD_TYPE=Release` (`EDABK_ENABLE_BENCH_COUNTERS=OFF` để đo thời gian & RAM sạch; bản build riêng `-DEDABK_ENABLE_BENCH_COUNTERS=ON` để đếm `TU_calls/CTU`, `RDOQ_calls/CTU`, `CABAC_est_calls/CTU`).
- **Tập dữ liệu thật:** 4 clip 4:2:0 8-bit trong `../datasets/manifest.json` (`quick_9f`, 9 frame rải đều/clip tại gốc 720p60 & 1080p25; không phóng to từ 416×240):
  - `FourPeople_720p60` (1280×720, 60 fps)
  - `KristenAndSara_720p60` (1280×720, 60 fps)
  - `PedestrianArea_1080p25` (1920×1080, 25 fps)
  - `Tractor_1080p25` (1920×1080, 25 fps)
- **Cấu hình đối chiếu công bằng:** All-Intra trên 4 QP `22, 27, 32, 37`.
  - `edabk-hevc (1T)`: `cfg/encoder_intra_main.cfg` (bit-exact HM 20.0 = mốc BD-rate `0.00%`).
  - `libx265`: `-tune psnr -x265-params aq-mode=0:ipratio=1.0:keyint=1:min-keyint=1:qp=QP` (ép `pools=none:frame-threads=1:wpp=0` cho 1T; đo thêm `x265-medium (MT)` ở QP 32).

---

## 2. Kết quả Tổng hợp theo Clip (QP 32 & BD-rate trên QP `22/27/32/37`)

| Clip | Config | QP32 FPS | QP32 Peak MiB | QP32 kbps | QP32 Y-PSNR (dB) | BD-rate Y vs edabk | BD-rate YUV vs edabk | TU/CTU | RDOQ/CTU | CABAC_est/CTU |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| `FourPeople_720p60` | `edabk-hevc (1T)` | 0.46 | 50.9 | 11375.7 | 38.409 | +0.00% | +0.00% | 7411.1 | 7411.1 | 15924.5 |
| `FourPeople_720p60` | `x265-ultrafast (1T)` | 16.07 | 86.1 | 14614.8 | 37.775 | +39.84% | +37.08% | — | — | — |
| `FourPeople_720p60` | `x265-medium (1T)` | 4.64 | 87.4 | 13113.5 | 38.489 | +13.03% | +12.84% | — | — | — |
| `FourPeople_720p60` | `x265-slow (1T)` | 3.16 | 87.4 | 12047.5 | 38.134 | +9.30% | +9.64% | — | — | — |
| `FourPeople_720p60` | `x265-medium (MT)` | 20.00 | 141.4 | 13145.8 | 38.485 | — | — | — | — | — |
| `KristenAndSara_720p60` | `edabk-hevc (1T)` | 0.49 | 49.9 | 8095.6 | 39.424 | +0.00% | +0.00% | 7294.9 | 7294.9 | 15823.8 |
| `KristenAndSara_720p60` | `x265-ultrafast (1T)` | 17.31 | 86.0 | 11390.5 | 38.748 | +54.84% | +52.19% | — | — | — |
| `KristenAndSara_720p60` | `x265-medium (1T)` | 4.97 | 87.0 | 9754.0 | 39.530 | +16.95% | +16.93% | — | — | — |
| `KristenAndSara_720p60` | `x265-slow (1T)` | 3.64 | 87.4 | 8935.2 | 39.188 | +12.95% | +13.52% | — | — | — |
| `KristenAndSara_720p60` | `x265-medium (MT)` | 21.43 | 141.3 | 9785.1 | 39.530 | — | — | — | — | — |
| `PedestrianArea_1080p25` | `edabk-hevc (1T)` | 0.23 | 104.5 | 5092.2 | 39.359 | +0.00% | +0.00% | 7639.2 | 7639.2 | 16627.2 |
| `PedestrianArea_1080p25` | `x265-ultrafast (1T)` | 8.91 | 125.5 | 6325.8 | 39.235 | +27.96% | +25.87% | — | — | — |
| `PedestrianArea_1080p25` | `x265-medium (1T)` | 2.43 | 125.6 | 6079.2 | 39.499 | +13.79% | +13.66% | — | — | — |
| `PedestrianArea_1080p25` | `x265-slow (1T)` | 1.81 | 126.1 | 5307.4 | 39.172 | +8.23% | +8.83% | — | — | — |
| `PedestrianArea_1080p25` | `x265-medium (MT)` | 11.69 | 196.5 | 6102.8 | 39.497 | — | — | — | — | — |
| `Tractor_1080p25` | `edabk-hevc (1T)` | 0.20 | 109.0 | 12671.0 | 37.804 | +0.00% | +0.00% | 7727.5 | 7727.5 | 16765.5 |
| `Tractor_1080p25` | `x265-ultrafast (1T)` | 6.98 | 125.8 | 14702.2 | 37.689 | +18.36% | +16.48% | — | — | — |
| `Tractor_1080p25` | `x265-medium (1T)` | 1.80 | 126.4 | 14293.2 | 37.956 | +9.28% | +8.69% | — | — | — |
| `Tractor_1080p25` | `x265-slow (1T)` | 1.21 | 125.9 | 12552.8 | 37.599 | +2.73% | +3.38% | — | — | — |
| `Tractor_1080p25` | `x265-medium (MT)` | 9.18 | 197.2 | 14317.4 | 37.955 | — | — | — | — | — |

### Trung bình BD-rate trên 4 clip (mốc `edabk-hevc exact = 0.00%`)
- `x265-ultrafast (1T)`: **Y = `+35.25%`**, YUV = `+32.90%`
- `x265-medium (1T)`: **Y = `+13.26%`**, YUV = `+13.03%`
- `x265-slow (1T)`: **Y = `+8.30%`**, YUV = `+8.84%`

---

## 3. Nhận định rút ra cho `--mode=turbo` (#11–#13)

1. **Nút thắt tải tính toán trên phần cứng:** Trung bình mỗi CTU 64×64 của `exact` đang gọi **`~7,300–7,730` lần forward TU/RDOQ** và **`~15,820–16,770` lần ước lượng cú pháp CABAC (`CABAC_est/CTU`)**. Lưu ý từ sau bản cập nhật hậu `#8`: `BenchCounters.h` đếm tách thêm cột **`CABAC_estBit/CTU`** (`CABACWriter::estBit()`, tương đương `~7,300–7,730`/CTU trong vòng RDOQ — nâng tổng số lần chạm CABAC lên **`~23,100–24,500`/CTU**), đồng thời `benchmark_edabk.py` chuẩn hóa `YUV-PSNR` theo công thức JCT-VC `(6*Y + U + V) / 8` và giải mã kiểm chứng `edabk` qua `TAppDecoderStatic`.
2. **Dư địa nén rộng:** `edabk-hevc exact` đang nén tốt hơn `x265-slow` trung bình **+8.30%** và tốt hơn `x265-medium` **+13.26%** trên 4 clip thật; do đó ngân sách đánh đổi **≤ `+3%..+5%` BD-rate** của `turbo` (#11–#13) vẫn bảo đảm hiệu quả nén vượt `x265-slow`/`medium`.

---

## 4. Lệnh tái lập

```bash
# 1. Build Release sạch (zero overhead)
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DEDABK_ENABLE_BENCH_COUNTERS=OFF
cmake --build build -j6

# 2. Build đếm chỉ số tải phần cứng tách riêng
cmake -S . -B /tmp/edabk-bench-stats-build -G Ninja -DCMAKE_BUILD_TYPE=Release -DEDABK_ENABLE_BENCH_COUNTERS=ON
cmake --build /tmp/edabk-bench-stats-build -j6

# 3. Chạy benchmark 4 clip
python3 test/benchmark_edabk.py --set quick_9f \
  --stats-encoder /tmp/edabk-bench-stats-build/bin/EncApp
```
