# EDABK HEVC — Mục tiêu thiết kế và lộ trình phát triển

**Hiện tại, Gen 2 cần chứng minh All-Intra 4K60 trên một ZCU104 với hai nhân RTL.** Gen 3 và Gen 4 sẽ đánh giá Inter theo từng cấu trúc dự đoán. Hai báo cáo MSU 2025 giúp chọn đối thủ cho giai đoạn đó. Chưa có kết quả EDABK trên bộ thử MSU hay số đo xác nhận 4K60 trên bo.

[PROJECT_SPEC.md][spec] quy định điều kiện nghiệm thu. Các mục tiêu nâng cao, tần số dự kiến và mốc cạnh tranh dưới đây cần kiểm chứng thực nghiệm. Mục tiêu nghiên cứu dài hạn là **≥ 4K480 trên một luồng video duy nhất**, đồng thời vượt đối thủ thương mại về hiệu quả nén ở chính cấu hình đạt thông lượng đó.

## 1. All-Intra hiện tại — Gen 2.1/2.2 đã chốt và Gen 2 FPGA

### 1.1. Hiệu quả nén và tải tính toán của Golden Model

`Gen 2.1` (`gen2.1-rmd-opt`) và `Gen 2.2` (`gen2.2-tq-opt`) đã hoàn tất tối ưu chọn mode sơ bộ (RMD), MPM, ước lượng số bit, `IntraPreAnalysis`, `IntraRdoSearch`, `16-wide Parallel-RDOQ`, tỉa `TransformSkip 4×4` winner-only và van an toàn worst-case CABAC (xem [issue-46-parallel-rdoq-ts-lut.md](reports/issue-46-parallel-rdoq-ts-lut.md) và [issue-47-worst-case-bin-budget-signoff.md](reports/issue-47-worst-case-bin-budget-signoff.md)). Đo `--mode=fast` với Main 8-bit, YUV 4:2:0, CTU 64×64, QP cố định 22, 27, 32 và 37. Các ngưỡng sau trích từ [NFR-02][spec]. Cột nâng cao giữ cùng giao thức đo.

| Chỉ tiêu | Nghiệm thu Gen 2.1 | Mục tiêu nâng cao |
|---|---:|---:|
| BD-Y so với HM 20.0, `1x1` | ≤ +5,0% | ≤ +3,5% |
| BD-Y so với HM 20.0, `2x1-lf0` | ≤ +5,5% | ≤ +4,0% |
| BD-Y trực tiếp so với x265-medium 1T, EDABK `2x1-lf0` | ≤ 0,0% | ≤ −1,5% |
| Mẫu SATD tối đa/CTU | ≤ 250.000 | ≤ 204.800 |
| Lượt thử TU tối đa/CTU, hình học mặc định [#28][tu] | ≤ 2.272 | Giữ cùng giới hạn |

- **BD-Y** lấy trung bình đều trên 4 clip `full_90f`. Dùng x265 1T, `--tune psnr`, `aq-mode=0`, `keyint=1`. Tính trực tiếp từng cặp đường cong trên cùng miền chất lượng. Không lấy hiệu hai BD-rate cùng so với HM.
- **Cực đại SATD và TU** lấy trên `quick_9f`, `screen_content_9f` và `full_90f` cho cả `1x1`, `2x1-lf0`, `2x2-lf0`, kèm cận trên lý thuyết ở cấu hình mặc định. Mốc 204.800 giảm 71,4% so với 716.800 mẫu của [#28][tu].

**Bằng chứng hiện có.** Ở [baseline CPU `f8df94a`][cpu], Fast hai tile đạt BD-Y −0,80% trực tiếp so với x265-medium trên 4 clip nhưng chạm 716.800 mẫu SATD/CTU. Tại mốc **`Gen 2.2` (`gen2.2-tq-opt`, Cloud CI `full_90f` run `51836554720` trên `ce8047a`, không trigger van an toàn `#47`)**, `--mode=fast` đạt `1x1` **`+5,06%`** so với HM 20.0 (`-0,53%` vs `x265-medium`), `2x1-lf0` **`+5,52%`** (`-0,09%` vs `x265-medium`), `avgTU = 975,8`, `maxTU = 1.557`, `maxSATD = 172.512` và khóa cứng cận worst-case `24.576` bins/CTU (`16.384 B` dự trữ/ngưỡng kiểm chứng).

### 1.2. Kiểm chứng trên ZCU104

| Hạng mục | Mốc và cách kiểm chứng |
|---|---|
| Thông lượng | Theo [NFR-03][spec], hai nhân RTL mã hóa **một luồng 3840×2160 ở 60 FPS**. Tính đến bitstream hoàn chỉnh, gồm CABAC, lọc vòng, AXI/DDR và thời gian chờ. |
| Tài nguyên | LUT, DSP và BRAM mỗi loại ≤ 75% sau đặt và định tuyến. Báo thêm FF, URAM, Fmax và độ dư thời gian tại tần số chạy thực tế. |
| Độ trễ | Mục tiêu < 1 ms từ mẫu đầu vào đầu tiên đến byte dữ liệu CTU đầu tiên sau slice header. Đo riêng thời gian đến byte cuối của khung hình, báo trung vị, p95 và cực đại. |
| Chất lượng | Đo lại ở đúng cấu hình 4K60. Ưu tiên chạy [AMD VCU][amd] trên cùng bo ở All-Intra. Mục tiêu đề xuất là BD-Y ≤ 0% so với VCU nếu khớp được cấu hình và miền chất lượng. |
| Năng lượng | Đo công suất toàn bo khi nghỉ và khi mã hóa, FPS/W và J/frame. Chỉ đặt trần watt sau khi có số đo tải thực tế. |

**Kiểm tra khả thi ở 250 MHz đề xuất.** Một ảnh 4K có 60 × 34 = 2.040 CTU, kể cả hàng cuối không đủ 64 dòng. Ở 60 FPS, hai nhân chia đều phải xử lý 61.200 CTU/s mỗi nhân. Ngân sách trung bình là `250.000.000 / 61.200 ≈ 4.085` chu kỳ giữa hai lần nhận CTU liên tiếp trên mỗi nhân. Một CTU có thể đi qua nhiều tầng pipeline lâu hơn khoảng này.

Nếu mọi CTU đều đạt trần 250.000 mẫu SATD, riêng tầng SATD cần xử lý trung bình 61,2 mẫu/chu kỳ/nhân. Với 64 mẫu/chu kỳ ở tải lý tưởng, tầng này đã dùng khoảng 95,6% công suất tính toán. Ở mốc 204.800 mẫu, tỷ lệ giảm còn 78,3%. Đây là phép kiểm tra tải giả định. Phải đo cả lệch tải giữa tile, xung đột cổng bộ nhớ, chu kỳ chờ và băng thông DDR trước khi kết luận đạt 4K60.

[AMD VCU][vcu] là đối chứng cùng SoC. [Kvazaar HW][kv] là tham chiếu kiến trúc All-Intra kết hợp CPU và hai FPGA Arria 10, đạt tới 4K120. Khi so sánh, ghi rõ phần xử lý trên CPU, số FPGA và phạm vi mã hóa được tính vào FPS.

## 2. Inter sau này — Gen 3 và Gen 4

Các ngưỡng Inter trong [NFR-02][spec] là định hướng. Nhóm sẽ chốt tiêu chí sau khi có kết quả `exact` và baseline cho từng cấu hình. Dùng chuỗi frame liên tiếp và tách Low-Delay P (LDP), Low-Delay B (LDB) và Random Access (RA).

| Giai đoạn | Công việc | Mốc đối chiếu đề xuất |
|---|---|---|
| **Gen 3.1 — LDP** | P-slice, DPB/RPS, L0, tìm kiếm và bù chuyển động, Merge/AMVP, RDO và lọc biên Inter | So với HM ở QP cố định trước khi thêm CBR, VBR và HRD. Phấn đấu BD-Y ≤ 0% so với x265-medium LDP, sau đó tiệm cận x265-slow LDP. Đo 4K60 trước 4K120. |
| **Gen 3.2 — LDB** | B-slice với L0 và L1 chỉ chứa ảnh quá khứ. Giữ thứ tự mã hóa trùng thứ tự hiển thị. | Phấn đấu BD-Y ≤ 0% so với x265-medium LDB, sau đó tiệm cận x265-slow LDB. Đo chi phí dự đoán hai chiều so với LDP về độ trễ và DDR. |
| **Gen 4 — RA** | GOP phân cấp, ảnh tương lai, sắp xếp lại frame, phân tích trước, phát hiện chuyển cảnh, Main 10 và VBR | Giải mã lại từ điểm truy cập ngẫu nhiên thứ hai theo [VER-01.6][spec]. Phấn đấu BD-Y < 0% so với x265-slow RA và từng encoder phần cứng đo cùng điều kiện. Kiểm chứng 4K240 trước 4K480. |

Với LDP và LDB, mục tiêu nâng cao là vượt encoder phần cứng đo trực tiếp trong cùng chế độ. Đánh giá riêng clip tự nhiên và nội dung màn hình.

**Khả năng mở rộng.** Các mốc 4K120–240 ở 250–300 MHz và ≥ 4K480 ở ≥ 300 MHz trên một hoặc nhiều FPGA là giả thuyết thiết kế. 4K480 đòi hỏi tốc độ xử lý CTU gấp 8 lần 4K60 ngay cả trước khi tính chi phí Inter. Đo mức tăng FPS/LUT trên cùng họ FPGA, chi phí trao đổi ảnh tham chiếu, đồng bộ liên bo và tổn thất BD-Y khi chia vùng. Báo riêng Main 10 và 4:2:2 nếu có profile phù hợp.

[NVIDIA NVENC trên RTX 6000 Ada][nv] minh họa cách chia vùng để mã hóa 8K60. [Chips&Media WAVE663][wave] công bố 4K240 ở 1 GHz trên ASIC. Hai mốc này giúp chọn kiến trúc và quy mô thử nghiệm. Khác biệt công nghệ, chế độ mã hóa và công suất chưa cho phép xếp hạng trực tiếp với FPGA.

## 3. Đối thủ tham chiếu từ MSU 2025

MSU đánh giá video Full HD 1920×1080. **Mỗi nhóm tốc độ có mốc chuẩn riêng.** BSQ-rate biểu diễn tỷ lệ bitrate tại cùng chất lượng, mốc chuẩn bằng 100%. Ví dụ 80% nghĩa là cần ít hơn 20% bitrate theo metric đó. Thời gian 0,80× nghĩa là dùng 80% thời gian mã hóa của mốc chuẩn theo cùng metric. Cả hai chỉ số càng thấp càng tốt.

Các bảng sau trích một số encoder HEVC. Cột thời gian và BSQ-PSNR dùng YUV-PSNR (MSE trung bình, trọng số 6:1:1). BSQ-NEG dùng Y-VMAF-NEG 0.6.1. Số FPS là yêu cầu của nhóm, không suy ra FPS thực, độ trễ hay công suất từ tỷ lệ thời gian.

### 3.1. Phần mềm — chọn đối thủ thuật toán

[Bảng FullHD của MSU][sw] có Slow 1 FPS, Medium 5 FPS và Fast 30 FPS. Các tên này chỉ nhóm tốc độ. Preset x265 của dự án phải ghi riêng. Thời gian dưới đây lấy từ [HTML phần 2, Speed/Quality, all sequences][swdata] cho nhóm Slow.

| HEVC | Slow · BSQ-PSNR | Slow · thời gian | Fast · BSQ-PSNR | Fast · BSQ-NEG |
|---|---:|---:|---:|---:|
| Reference x265 | 100% | 1,000× | 100% | 100% |
| SVT-HEVC | 134,22% | 0,311× | 108,44% | 140,84% |
| xin26x | 93,51% | 0,898× | 76,91% | 89,90% |
| BILIHEVC | 65,05% | 0,728× | 51,62% | 65,60% |
| Tencent V265 | 61,83% | 0,657× | 48,85% | 52,11% |

Ở Slow, SVT-HEVC giảm khoảng 69% thời gian nhưng cần thêm 34% bitrate theo PSNR. Ở Fast, xin26x có lợi thế 23% theo PSNR và 10% theo NEG. Vì vậy, sau khi đạt mốc x265 trong từng chế độ Inter, ưu tiên so thêm chất lượng cảm nhận với xin26x nếu có thể chạy cùng điều kiện. BILIHEVC và Tencent V265 là mốc nghiên cứu dài hạn.

### 3.2. Phần cứng — chọn đối thủ theo ứng dụng

[Bảng Hardware của MSU][hw] dùng x265 ở các nhóm 30, 60 và 120 FPS, chuyển sang **x264 ở 240 FPS**. Bảng dưới dùng duy nhất nhóm Superfast 120 FPS, có số liệu thời gian từ [HTML phần 1, Speed/Quality, all sequences][hwdata].

| HEVC | BSQ-PSNR | BSQ-NEG | Thời gian theo PSNR |
|---|---:|---:|---:|
| Reference x265 | 100% | 100% | 1,000× |
| AMD Alveo MA35D | 80,95% | 74,63% | 0,825× |
| Intel Arc A380 | 70,04% | 66,33% | 0,864× |
| NVIDIA NVENC RTX 5060 Ti | 66,23% | 70,92% | 1,282× |
| NETINT Quadra T1A | 61,02% | 59,48% | 1,058× |
| StreamLake-200 | 41,14% | 51,74% | 1,809× |
| Tencent Canghai V1 | 38,23% | 39,96% | 1,582× |

Ưu tiên **Arc A380** để so đồng thời thời gian và bitrate, **Quadra T1A** để đánh giá mức nén cao hơn với thời gian gần x265. NVENC 5060 Ti và A380 đổi thứ tự khi chuyển từ PSNR sang NEG. Tencent Canghai V1 là ASIC HEVC. FPGA Canghai V2 trên Alveo U250 dùng VVC nên nằm ngoài bảng HEVC.

**Giới hạn so sánh.** MSU cung cấp đường cong công khai cho 3 clip phần mềm và 5 clip phần cứng. Không đủ dữ liệu để tái lập toàn bộ bảng trên tập nội bộ. Không so chéo hai bảng, quy đổi BSQ-rate thành BD-Y hay dùng điểm MSU làm ngưỡng nghiệm thu All-Intra. Muốn công bố vị trí so với MSU phải tái lập tập clip, phiên bản, preset, nền tảng, lớp tốc độ và [phương pháp BSQ-rate][bsq]. Nếu chưa đủ điều kiện, công bố kết quả đối chứng nội bộ theo mục 4.

**Độ trễ và công suất** lấy từ tài liệu thiết bị riêng vì bảng MSU không đo hai đại lượng này. [AMD PG252][vcu] ghi 4 ms cho khâu mã hóa HEVC ở chế độ độ trễ thấp. [AMD MA35D][ma] công bố H.265 tới 4 luồng 4K60 và công suất thẻ điển hình 35 W. [NETINT][net] đo T1A ở 4K HEVC đạt 16,60 ms trung bình cho một phiên độ trễ thấp và 344 FPS tổng trong phép đo riêng với 8 phiên. [Thông số T1A][power] ghi 20 W. Không ghép các phép đo riêng để tính FPS/W hoặc so độ trễ khung hình với thời gian xuất CTU đầu tiên.

## 4. Phương pháp đánh giá và bàn giao

1. **Khóa điều kiện đo.** Dùng [ba cấp dữ liệu của dự án][spec]. Tập `4k_evaluation` đã được hỗ trợ trong `test/benchmark_edabk.py` (đã kiểm chứng thông lượng, Peak RAM và giải mã HM 20.0 trên mosaic `2×2` 4K ở `Gen 2.2`; BD-rate trên JVET Class A 4K gốc sẽ bổ sung sau). Ghi phiên bản, phần cứng, số luồng, bit depth, chroma, tile, GOP, IDR, số ảnh tham chiếu, lookahead, giới hạn trễ, CQP hoặc CBR/VBR và VBV. Báo riêng từng chế độ và từng clip.
2. **Đo cùng cấu hình.** Lưu bitrate thực, PSNR Y/YUV, BD-Y và BD-YUV trực tiếp với từng đối thủ. Khi đối chiếu MSU, bổ sung SSIM, VMAF và VMAF-NEG theo đúng phiên bản. Nêu rõ điểm thiếu hoặc miền chất lượng không giao nhau. Không dùng chất lượng của cấu hình chậm để báo cho cấu hình nhanh.
3. **Đo trên bo.** Tách FPS một luồng khỏi tổng FPS nhiều luồng. 4K60 và 1080p240 cùng đạt khoảng 498 triệu pixel/s nhưng cần chạy cả hai nếu muốn xác nhận cả hai. Tính J/frame bằng W trung bình chia FPS duy trì trong cùng khoảng đo, tính đủ các bo và ghi rõ phần tải CPU host.
4. **Kiểm tra tính đúng.** Đối chiếu từng khối RTL với Golden Model C++. Giải mã bitstream bằng HM Decoder và FFmpeg, so sánh từng mẫu với ảnh tái tạo của encoder.

### Phân công triển khai song song

| Giai đoạn | `ngvanhoi` — Thuật toán và mô hình tham chiếu C++ | `nbaduc311` — RTL và FPGA |
|---|---|---|
| Gen 2.1 | Tối ưu thuật toán Intra (`gen2.1-rmd-opt`) | Triển khai CABAC và Transform/Quant |
| Gen 2.2 | `Parallel-RDOQ`, tỉa `TS 4×4`, van an toàn worst-case CABAC (`gen2.2-tq-opt`) | Nâng cấp Transform/Quant RTL `#17 v2` và tích hợp 1 nhân Tile |
| Gen 3.1 | Phát triển LDP và điều khiển tốc độ bit | Tích hợp All-Intra trên ZCU104, triển khai DPB và bộ đệm cửa sổ tìm kiếm |
| Gen 3.2 | Bổ sung LDB, kiểm chứng dự đoán hai chiều | Tích hợp LDP, mở rộng đường dữ liệu cho L0/L1 |
| Gen 4 | Phát triển RA và đánh giá hiệu quả nén | Tích hợp RA, đa nhân và đa FPGA |

**Vòng phản hồi RTL → Golden Model.** Kết quả tổng hợp và đặt định tuyến (`Fmax`, chu kỳ/CTU, LUT/DSP/BRAM, băng thông bộ nhớ) của từng khối lõi và bản tích hợp được dùng để rà soát, điều chỉnh thuật toán và kiến trúc trên Golden Model C++ trước khi đóng băng RTL.

**Hướng mở rộng ASIC.** Khi có bộ thiết kế công nghệ (PDK), thư viện cell và mô hình SRAM, đánh giá công suất, hiệu năng và diện tích sau đặt và định tuyến. Ghi rõ tiến trình, điện áp và nhiệt độ. Báo cáo riêng kết quả ước tính và số đo trên chip thực.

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
