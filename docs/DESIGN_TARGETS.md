# EDABK HEVC — Mục tiêu thiết kế và lộ trình phát triển

## 1. Mục tiêu nghiên cứu

Phát triển bộ mã hóa HEVC/H.265 có thể chạy song song trên nhiều nhân và nhiều FPGA. Mục tiêu nghiên cứu là đạt **4K480 trên một luồng video duy nhất**, đồng thời **đạt hiệu quả nén vượt đối thủ thương mại ngay tại chính cấu hình đo thông lượng** ở cùng điều kiện thử nghiệm.

Mốc kiểm chứng đầu tiên là **4K60 trên một ZCU104** với hai nhân RTL, chế độ All-Intra, Main 8-bit, YUV 4:2:0 và CTU 64×64. Sau khi kiểm chứng RTL trên FPGA, nhóm có thể đánh giá khả năng triển khai ASIC.

### Các đối tượng tham chiếu

| Bộ mã hóa | Nền tảng | Công nghệ | Thông lượng | Mục đích đối chiếu |
|---|---|---|---:|---|
| [HM 20.0][cpu] | CPU | Phần mềm tham chiếu | — | Mốc BD-rate và kiểm tra thuật toán |
| [x265 medium / slow][cpu] | CPU | Phần mềm | — | Hiệu quả nén |
| [AMD VCU][amd] | ZCU104 | IP cứng | 4K60 | Thông lượng trên cùng SoC |
| [Kvazaar HW][kv] | CPU và 2 FPGA Arria 10 | FPGA, HLS | Tới 4K120 | Kiến trúc All-Intra đa FPGA |
| [NVIDIA NVENC][nv] | RTX 6000 Ada | Phần cứng chuyên dụng | 8K60 | Mã hóa song song theo vùng ảnh |
| [Chips&Media WAVE663][wave] | IP hai nhân | ASIC, 1 GHz | 4K240 | Thông lượng IP thương mại |
| **EDABK HEVC** | **Một hoặc nhiều FPGA** | **RTL** | **≥ 4K480** | **Mục tiêu nghiên cứu** |

4K480 gấp đôi mức 4K240 mà Chips&Media công bố cho WAVE663. Các hãng sử dụng điều kiện đo khác nhau. Chỉ so sánh trực tiếp khi có kết quả cùng điều kiện theo mục 4.

## 2. Mục tiêu thiết kế

| Thông số | Mốc kiểm chứng ban đầu | Mục tiêu phát triển | Mục tiêu nghiên cứu |
|---|---|---|---|
| Độ phân giải | 3840×2160 | 3840×2160 | 3840×2160 |
| Thông lượng (một luồng duy nhất) | **4K60** | **4K120–240** | **≥ 4K480** |
| Nền tảng | ZCU104 | FPGA hiệu năng cao | Một hoặc nhiều FPGA, có thể mở rộng sang ASIC |
| Tần số mục tiêu trên FPGA | 250 MHz | 250–300 MHz | ≥ 300 MHz |
| Profile | Main | Main | Main, Main 10 (`Gen 4`) |
| Lấy mẫu màu | 4:2:0 | 4:2:0 | 4:2:0, tùy chọn 4:2:2 với profile phù hợp |
| Cấu trúc mã hóa | All-Intra (AI) | Low-Delay P (LDP), Low-Delay B (LDB) | AI, LDP, LDB, Random Access (RA) |
| Điều khiển tốc độ bit | QP cố định (CQP) | CQP, CBR | CQP, CBR, VBR |
| Hiệu quả nén | Ngang hoặc hơn x265 medium | Tiệm cận x265 slow | Vượt x265 slow và các bộ mã hóa phần cứng được đo trực tiếp cùng điều kiện (BD-Y < 0%) |
| Tài nguyên FPGA | LUT, DSP, BRAM mỗi loại ≤ 75% | Tăng FPS/LUT | Tăng FPS/LUT trên cùng họ FPGA |
| Hiệu suất năng lượng | Đo công suất toàn bo | Tăng FPS/W | Vượt đối thủ về FPS/W |
| Độ trễ | Đo đầu cuối | < 1 ms ở chế độ độ trễ thấp | Tối ưu theo ứng dụng |

Trong cột `Mốc kiểm chứng ban đầu`, yêu cầu bắt buộc cho `Gen 2 FPGA` tại [PROJECT_SPEC.md][spec] gồm `4K60` trên `ZCU104`, hai nhân RTL và trần tài nguyên `≤ 75%` mỗi loại (LUT, DSP, BRAM); các thông số còn lại cùng hai cột `Mục tiêu phát triển` và `Mục tiêu nghiên cứu` là mục tiêu đề xuất cần kiểm chứng thực nghiệm. Yêu cầu chính thức, tiêu chí hoàn thành và phân định trách nhiệm tài liệu được quy định tại [PROJECT_SPEC.md][spec]. Cần kiểm tra ngân sách chu kỳ/CTU, băng thông bộ nhớ và tài nguyên sau đặt và định tuyến trước khi đo trên bo mạch.

## 3. Lộ trình phát triển

**AI → LDP → LDB → RA.** Gen 3 tách việc bổ sung dự đoán hai chiều khỏi việc thay đổi thứ tự mã hóa ở Gen 4.

| Giai đoạn | Trọng tâm | Nội dung triển khai | Mốc kiểm chứng |
|---|---|---|---|
| **Gen 2.1** | Tối ưu All-Intra | Chọn mode sơ bộ (RMD), MPM, ước lượng số bit, `IntraPreAnalysis` và `IntraRdoSearch` | Đạt [tiêu chí hoàn thành Gen 2.1 tại PROJECT_SPEC.md][spec]. Mục tiêu nâng cao (cùng giao thức đo): `≤ 204.800` mẫu SATD tối đa/CTU (giảm `≥ 71%` so với `716.800`), `BD-Y ≤ +3,5%` (`1x1`) và `≤ +4,0%` (`2x1-lf0`) so với HM, `≤ −1,5%` trực tiếp so với x265 medium (`2x1-lf0`). Gen 2.1 ưu tiên giảm độ phức tạp và duy trì hiệu quả nén; vượt chất lượng Gen 2 cần cải tiến thuật toán bổ sung ngoài cắt giảm RMD. |
| **Gen 2 FPGA** | Tích hợp phần cứng | Transform/Quant, CABAC, Deblocking, SAO, xử lý tuần tự theo CTU, AXI/DDR | Mã hóa đầu cuối 4K60 trên ZCU104. Đo tài nguyên, độ trễ và công suất. |
| **Gen 3.1** | Low-Delay P | P-slice, DPB/RPS, L0, tìm kiếm và bù chuyển động, Merge/AMVP, RDO và lọc biên Inter | Đối chiếu với HM ở QP cố định trước khi thêm CBR/VBR. Đo ở 4K60 rồi thử 4K120. |
| **Gen 3.2** | Low-Delay B | B-slice, dự đoán hai chiều với L0 và L1 chỉ chứa ảnh quá khứ | Kiểm tra thứ tự mã hóa trùng thứ tự hiển thị. So sánh BD-Y, độ trễ và băng thông DDR với LDP. |
| **Gen 4** | Random Access | GOP phân cấp, tham chiếu ảnh tương lai, sắp xếp lại khung hình, phân tích trước, phát hiện chuyển cảnh và Main 10 | Kiểm tra điểm truy cập ngẫu nhiên và thứ tự hiển thị. Kiểm chứng 4K240 trước khi đánh giá 4K480. |

### Phân công triển khai song song

| Giai đoạn | `ngvanhoi` — Thuật toán và mô hình tham chiếu C++ | `nbaduc311` — RTL và FPGA |
|---|---|---|
| Gen 2.1 | Tối ưu thuật toán Intra | Triển khai CABAC và Transform/Quant |
| Gen 3.1 | Phát triển LDP và điều khiển tốc độ bit | Tích hợp All-Intra trên ZCU104, triển khai DPB và bộ đệm cửa sổ tìm kiếm |
| Gen 3.2 | Bổ sung LDB, kiểm chứng dự đoán hai chiều | Tích hợp LDP, mở rộng đường dữ liệu cho L0/L1 |
| Gen 4 | Phát triển RA và đánh giá hiệu quả nén | Tích hợp RA, đa nhân và đa FPGA |

**Vòng phản hồi RTL → Golden Model.** Kết quả tổng hợp và đặt định tuyến (`Fmax`, chu kỳ/CTU, LUT/DSP/BRAM, băng thông bộ nhớ) của từng khối lõi và bản tích hợp được dùng để rà soát, điều chỉnh thuật toán và kiến trúc trên Golden Model C++ trước khi đóng băng RTL.

## 4. Phương pháp đánh giá

- **Bộ dữ liệu phân tầng.** Áp dụng [phân tầng 3 cấp dữ liệu tại PROJECT_SPEC.md][spec]; với Inter (`LDP`, `LDB`, `RA`), bắt buộc dùng chuỗi **frame liên tiếp** để bảo toàn tương quan thời gian. `4k_evaluation` là tập dữ liệu dự kiến bổ sung vào công cụ benchmark.
- **Hiệu quả nén.** Đo riêng từng cấu hình AI, LDP, LDB và RA. So sánh BD-rate Y/YUV, PSNR và VMAF trên cùng tập video, profile, GOP và chế độ điều khiển tốc độ bit. Tính BD-Y trực tiếp với từng đối thủ ngay tại cấu hình đạt thông lượng báo cáo.
- **Thông lượng và độ trễ.** Đo số khung hình hoàn chỉnh mỗi giây trên **một luồng video liên tục duy nhất**; mục tiêu `4K480` chỉ tính trên một luồng đơn và phải đồng thời đạt mục tiêu hiệu quả nén tại chính cấu hình đó. Báo cáo riêng tổng FPS đa luồng. Với mục tiêu < 1 ms, đo từ mẫu đầu vào đầu tiên đến byte dữ liệu CTU đầu tiên sau phần đầu slice. Ghi riêng thời gian hoàn tất cả khung hình.
- **Phần cứng.** Báo cáo Fmax, LUT, FF, DSP, BRAM và URAM sau đặt và định tuyến. Đo chu kỳ/CTU và băng thông DDR trên bo mạch.
- **Năng lượng.** Đo công suất, FPS/W và năng lượng mỗi khung hình trên cùng phạm vi hệ thống, tính đủ các bo tham gia mã hóa.
- **Tính chính xác.** Đối chiếu từng khối RTL với mô hình C++. Giải mã bitstream bằng HM Decoder và FFmpeg, so sánh từng mẫu với ảnh tái tạo của encoder.

**Hướng mở rộng ASIC.** Khi có bộ thiết kế công nghệ (PDK), thư viện cell và mô hình SRAM, đánh giá công suất, hiệu năng và diện tích sau đặt và định tuyến. Ghi rõ tiến trình, điện áp và nhiệt độ. Báo cáo riêng kết quả ước tính và số đo trên chip thực.

[cpu]: reports/gen2-baseline-x265cli-full90f.md
[amd]: https://www.amd.com/en/products/adaptive-socs-and-fpgas/evaluation-boards/zcu104.html
[kv]: https://researchportal.tuni.fi/en/publications/fpga-powered-4k120p-hevc-intra-encoder/
[nv]: https://developer.nvidia.com/blog/video-encoding-at-8k60-with-split-frame-encoding-and-nvidia-ada-lovelace-architecture/
[wave]: https://chipsnmedia.com/en/products/video
[spec]: PROJECT_SPEC.md
