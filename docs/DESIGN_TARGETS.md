# EDABK HEVC — Mục tiêu thiết kế và lộ trình phát triển

- **Ưu tiên hiện tại (`Gen 2`):** Chứng minh All-Intra `4K60` trên 1 bo ZCU104 với 2 nhân RTL (chưa có số đo xác nhận trên bo).
- **Giai đoạn kế tiếp (`Gen 3–4`):** Mở rộng Inter (`LDP → LDB → RA`); hai báo cáo MSU 2025 dùng để chọn đối thủ tham chiếu (chưa có kết quả EDABK trên bộ thử MSU).
- **Mục tiêu nghiên cứu dài hạn:** **≥ `4K480` đơn luồng**, vượt đối thủ thương mại về nén ở đúng cấu hình đạt thông lượng. Điều kiện nghiệm thu chính thức đặt tại [PROJECT_SPEC.md][spec].

## 1. All-Intra hiện tại — Gen 2.1/2.2 và ZCU104

### 1.1. Hiệu quả nén và tải Golden Model

Giao thức đo chuẩn theo [NFR-02][spec]. Kết quả chi tiết `Gen 2.2` tại [issue-46-parallel-rdoq-ts-lut.md](reports/issue-46-parallel-rdoq-ts-lut.md) và [issue-47-worst-case-bin-budget-signoff.md](reports/issue-47-worst-case-bin-budget-signoff.md).

| Chỉ tiêu | `Gen 2.1` (khóa) | `Gen 2.2` (đạt `full_90f`) | Mục tiêu nâng cao |
|---|---:|---:|---:|
| BD-Y vs HM 20.0 (`1x1`) | ≤ +5,0% | +5,06% | ≤ +3,5% |
| BD-Y vs HM 20.0 (`2x1-lf0`) | ≤ +5,5% | +5,52% | ≤ +4,0% |
| BD-Y trực tiếp vs `x265-medium (1T)` (`2x1-lf0`) | ≤ 0,0% | −0,09% | ≤ −1,5% |
| Mẫu SATD tối đa/CTU | ≤ 250.000 | 172.512 | ≤ 204.800 |
| Lượt thử TU tối đa/CTU (hình học mặc định [#28][tu]) | ≤ 2.272 | 1.557 (cận trên ≤ 2.016) | Giữ cùng giới hạn |

- **Mốc `f8df94a` ([CPU baseline][cpu]):** Fast 2 tile đạt BD-Y `−0,80%` trực tiếp vs `x265-medium`, nhưng chạm `716.800` mẫu SATD/CTU (mốc nâng cao `204.800` giảm `71,4%`).
- **Mốc `Gen 2.2` (`gen2.2-tq-opt`, Cloud CI `51836554720` trên `ce8047a`):** `1x1` đạt `−0,53%` vs `x265-medium`, `avgTU = 975,8`, không trigger van an toàn `#47` (cận cứng `24.576` bins/CTU, ngân sách dự trữ `16.384 B`).

### 1.2. Kiểm chứng trên ZCU104

| Hạng mục | Mốc và cách kiểm chứng |
|---|---|
| Thông lượng | Theo [NFR-03][spec]: 2 nhân RTL mã hóa **1 luồng `3840×2160` @ `60 FPS`** trọn gói (CABAC, lọc vòng, AXI/DDR, thời gian chờ). |
| Tài nguyên | LUT, DSP và BRAM mỗi loại `≤ 75%` (Post-Route); báo thêm FF, URAM, `Fmax` và slack thực tế. |
| Độ trễ | `< 1 ms` từ mẫu đầu vào đầu tiên → byte CTU đầu tiên sau slice header; đo riêng trung vị, p95 và cực đại tới byte cuối frame. |
| Chất lượng | Đo ở đúng cấu hình `4K60`; ưu tiên đối chứng [AMD VCU][amd] cùng bo (mục tiêu BD-Y `≤ 0%` nếu khớp cấu hình/miền chất lượng). |
| Năng lượng | Đo công suất toàn bo (nghỉ & tải), `FPS/W` và `J/frame`; chỉ đặt trần watt sau khi có số đo thực. |

- **Kiểm tra khả thi `250 MHz`:** Ảnh 4K có `60 × 34 = 2.040` CTU → `61.200` CTU/s/nhân (`2` nhân) → ngân sách trung bình `≈ 4.085` chu kỳ/CTU/nhân.
- **Tải SATD giả định:** Ở `64` mẫu/chu kỳ lý tưởng, nếu mọi CTU đều đạt trần `250.000` mẫu thì SATD chiếm `95,6%` công suất (`61,2` mẫu/chu kỳ); ở `204.800` mẫu còn `78,3%`. Vẫn phải đo lệch tải tile, xung đột cổng bộ nhớ, stall và DDR.
- **Tham chiếu kiến trúc:** [AMD VCU][vcu] là đối chứng cùng SoC; [Kvazaar HW][kv] (CPU + 2 FPGA Arria 10, `4K120` All-Intra) là mốc tham chiếu (ghi rõ phần tải CPU và số FPGA khi so sánh).

## 2. Inter sau này — Gen 3 và Gen 4

Ngưỡng Inter tại [NFR-02][spec] là định hướng, sẽ khóa sau khi có `exact` và baseline chuỗi frame liên tiếp cho từng chế độ:

| Giai đoạn | Phạm vi chính | Mốc đối chiếu đề xuất |
|---|---|---|
| **Gen 3.1 — LDP** | P-slice, DPB/RPS, L0, ME/MC, Merge/AMVP, RDO, lọc biên Inter | So HM ở QP cố định trước CBR/VBR/HRD; phấn đấu BD-Y `≤ 0%` vs `x265-medium` LDP, tiệm cận `x265-slow`. Đo `4K60 → 4K120`. |
| **Gen 3.2 — LDB** | B-slice, L0/L1 chỉ ảnh quá khứ; giữ thứ tự mã hóa = hiển thị | Phấn đấu BD-Y `≤ 0%` vs `x265-medium` LDB, tiệm cận `x265-slow`; đo chi phí dự đoán hai chiều (độ trễ, DDR). |
| **Gen 4 — RA** | GOP phân cấp, ảnh tương lai, reorder, lookahead, scene-cut, Main 10, VBR | Giải mã lại từ IRAP thứ 2 theo [VER-01.6][spec]; phấn đấu BD-Y `< 0%` vs `x265-slow` RA và HW cùng điều kiện. Đo `4K240 → 4K480`. |

- **Mục tiêu HW cho LDP/LDB:** Vượt encoder phần cứng đo trực tiếp cùng chế độ; báo riêng clip tự nhiên và Screen Content.
- **Giả thuyết mở rộng:** `4K120–240` (`250–300 MHz`) và `≥ 4K480` (`≥ 300 MHz`, tốc độ CTU gấp `8×` `4K60` trước chi phí Inter) cần đo `FPS/LUT`, băng thông ảnh tham chiếu, đồng bộ liên bo và tổn thất BD-Y khi chia vùng (báo riêng Main 10 / `4:2:2`).
- **Tham chiếu thương mại:** [NVIDIA NVENC RTX 6000 Ada][nv] (split-frame `8K60`) và [Chips&Media WAVE663][wave] (ASIC `4K240` @ `1 GHz`) chỉ dùng định hướng kiến trúc, không xếp hạng trực tiếp với FPGA.

## 3. Đối thủ tham chiếu từ MSU 2025

- **Metric MSU (Full HD `1920×1080`):** Mỗi nhóm tốc độ có mốc `100%` riêng. `BSQ-rate` = tỷ lệ bitrate tại cùng chất lượng (càng thấp càng tốt; `80%` = giảm `20%` bitrate). `BSQ-PSNR` dùng YUV-PSNR `6:1:1`; `BSQ-NEG` dùng Y-VMAF-NEG `0.6.1`.
- **Lưu ý thời gian:** Tỷ lệ `0,80×` = dùng `80%` thời gian mã hóa của mốc chuẩn; không suy ra FPS thực, độ trễ hay công suất từ cột thời gian.

### 3.1. Phần mềm — đối thủ thuật toán

Nguồn: [MSU FullHD][sw], nhóm Slow (`1 FPS`) từ [HTML phần 2][swdata].

| HEVC | Slow · BSQ-PSNR | Slow · thời gian | Fast · BSQ-PSNR | Fast · BSQ-NEG |
|---|---:|---:|---:|---:|
| Reference x265 | 100% | 1,000× | 100% | 100% |
| SVT-HEVC | 134,22% | 0,311× | 108,44% | 140,84% |
| xin26x | 93,51% | 0,898× | 76,91% | 89,90% |
| BILIHEVC | 65,05% | 0,728× | 51,62% | 65,60% |
| Tencent V265 | 61,83% | 0,657× | 48,85% | 52,11% |

- **Ưu tiên đối chiếu sau `x265`:** `xin26x` (lợi thế `23%` PSNR, `10%` NEG ở nhóm Fast).
- **Nhận định khác:** `SVT-HEVC` nhanh hơn `~69%` nhưng tốn thêm `34%` bitrate ở Slow; `BILIHEVC` và `Tencent V265` là mốc nghiên cứu dài hạn.

### 3.2. Phần cứng — đối thủ ứng dụng

Nguồn: [MSU Hardware][hw], duy nhất nhóm Superfast `120 FPS` (mốc `x265`; nhóm `240 FPS` dùng `x264`), thời gian từ [HTML phần 1][hwdata].

| HEVC | BSQ-PSNR | BSQ-NEG | Thời gian (PSNR) |
|---|---:|---:|---:|
| Reference x265 | 100% | 100% | 1,000× |
| AMD Alveo MA35D | 80,95% | 74,63% | 0,825× |
| Intel Arc A380 | 70,04% | 66,33% | 0,864× |
| NVIDIA NVENC RTX 5060 Ti | 66,23% | 70,92% | 1,282× |
| NETINT Quadra T1A | 61,02% | 59,48% | 1,058× |
| StreamLake-200 | 41,14% | 51,74% | 1,809× |
| Tencent Canghai V1 | 38,23% | 39,96% | 1,582× |

- **Đối thủ ưu tiên:** **Arc A380** (cân bằng thời gian & bitrate) và **Quadra T1A** (mức nén cao, thời gian gần `x265`).
- **Ghi chú:** `NVENC 5060 Ti` và `A380` đổi thứ tự giữa PSNR và NEG. `Canghai V1` là ASIC HEVC; FPGA `Canghai V2` (Alveo U250) dùng VVC nên nằm ngoài bảng.

### 3.3. Giới hạn so sánh & độ trễ / công suất tham chiếu

- **Giới hạn MSU:** Chỉ công khai đường cong cho `3` clip SW và `5` clip HW; không so chéo hai bảng, không quy đổi `BSQ-rate` sang `BD-Y`, không dùng làm ngưỡng nghiệm thu All-Intra. Muốn công bố ngang hàng phải tái lập đúng tập clip, phiên bản, preset, nền tảng và [phương pháp BSQ-rate][bsq].

| Thiết bị | Thông lượng / Độ trễ công bố | Công suất | Nguồn |
|---|---|---|---|
| AMD VCU (ZCU104) | `4 ms` mã hóa HEVC low-latency | — | [PG252][vcu] |
| AMD Alveo MA35D | H.265 tới `4` luồng `4K60` | `35 W` điển hình | [AMD MA35D][ma] |
| NETINT Quadra T1A | `16,60 ms` TB (`1` phiên low-latency); `344 FPS` (`8` phiên) | `20 W` | [NETINT][net], [Spec][power] |

> Không ghép các phép đo riêng lẻ để tự tính `FPS/W`, và không so độ trễ cả frame với thời gian xuất CTU đầu tiên.

## 4. Phương pháp đánh giá và phân công

1. **Khóa điều kiện đo:** Tuân thủ 3 cấp dữ liệu tại [NFR-02][spec]. Ghi rõ phiên bản, phần cứng, số luồng, bit depth, chroma, tile, GOP, IDR, số frame tham chiếu, lookahead, giới hạn trễ, CQP/CBR/VBR và VBV; báo riêng từng chế độ và clip.
2. **Đo cùng cấu hình:** Tính `BD-Y`/`BD-YUV` trực tiếp với từng đối thủ (bổ sung `SSIM`, `VMAF`, `VMAF-NEG` khi so MSU); ghi rõ điểm thiếu hoặc miền không giao nhau.
3. **Đo trên bo:** Tách `FPS` đơn luồng khỏi tổng nhiều luồng (`4K60` và `1080p240` đều `≈ 498` Mpx/s nhưng phải chạy riêng). Tính `J/frame = W_tb / FPS_duy_trì` trên cùng khoảng đo, tính đủ các bo và tải CPU host.
4. **Kiểm tra tính đúng:** Cosim từng khối RTL với Golden Model C++; giải mã bằng HM Decoder + FFmpeg khớp từng mẫu với `rec.yuv`.

### Phân công triển khai song song

| Giai đoạn | `ngvanhoi` — Thuật toán & Golden Model C++ | `nbaduc311` — RTL & FPGA |
|---|---|---|
| Gen 2.1 | Tối ưu Intra (`gen2.1-rmd-opt`) | Triển khai CABAC và Transform/Quant |
| Gen 2.2 | `Parallel-RDOQ`, tỉa `TS 4×4`, van an toàn CABAC (`gen2.2-tq-opt`) | Nâng cấp TQ RTL `#17 v2` và tích hợp 1 nhân Tile |
| Gen 3.1 | Phát triển LDP và điều khiển tốc độ bit | Tích hợp AI trên ZCU104, làm DPB & Search Window Cache |
| Gen 3.2 | Bổ sung LDB, kiểm chứng dự đoán hai chiều | Tích hợp LDP, mở rộng đường dữ liệu L0/L1 |
| Gen 4 | Phát triển RA và đánh giá hiệu quả nén | Tích hợp RA, đa nhân và đa FPGA |

- **Vòng phản hồi `RTL → Golden Model`:** Kết quả P&R (`Fmax`, chu kỳ/CTU, LUT/DSP/BRAM, băng thông bộ nhớ) dùng để rà soát và điều chỉnh thuật toán trên C++ trước khi đóng băng RTL.
- **Hướng mở rộng ASIC:** Khi có PDK, cell library và mô hình SRAM, đánh giá PPA sau P&R theo đúng tiến trình/điện áp/nhiệt độ; tách riêng ước tính và số đo silicon thực.

[cpu]: reports/gen2-baseline-x265cli-full90f.md
[amd]: https://www.amd.com/en/products/adaptive-socs-and-fpgas/evaluation-boards/zcu104.html
[kv]: https://researchportal.tuni.fi/en/publications/fpga-powered-4k120p-hevc-intra-encoder/
[nv]: https://developer.nvidia.com/blog/video-encoding-at-8k60-with-split-frame-encoding-and-nvidia-ada-lovelace-architecture/
[wave]: https://chipsnmedia.com/en/products/video
[spec]: PROJECT_SPEC.md
[tu]: reports/issue-28-rmd-tu-counters-orig-view.md
[sw]: https://compression.ru/video/codec_comparison/2025/main_report.html
[swdata]: https://compression.ru/video/codec_comparison/2025/download/MSU-CC-Part2-FullHD-2025-Free.zip
[hw]: https://compression.ru/video/codec_comparison/2025/hardware_report.html
[hwdata]: https://compression.ru/video/codec_comparison/2025/download/MSU-CC-Part1-Hardware-2025-Free.zip
[bsq]: https://link.springer.com/article/10.1134/S0361768820030111
[vcu]: https://docs.amd.com/r/2025.1-English/pg252-vcu/VCU-End-to-End-Latency
[ma]: https://www.amd.com/en/products/accelerators/alveo/ma35d/a-ma35d-p16g-pq-g.html
[net]: https://info.netint.com/hubfs/downloads/NETINT-Buyers-Guide.pdf#page=8
[power]: https://info.netint.com/hubfs/downloads/Quadra-Product-Specifications.pdf#page=2
