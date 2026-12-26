# #18 · Tối ưu RDOQ, Gradient10 và SATD cho Gen 2.2

Ngày 27/12/2026. So sánh [368274c](https://github.com/ngvanhoi/edabk-hevc/commit/368274c) và [81e5e45](https://github.com/ngvanhoi/edabk-hevc/commit/81e5e45). Cùng Golden Model [gen2.2-tq-opt, 7400f1b](https://github.com/ngvanhoi/edabk-hevc/tree/7400f1b9630764537bb9052fdecd59f617ce21b7), Main 8-bit 4:2:0, fast. Vitis HLS và Vivado 2024.2, xczu7ev-ffvc1156-2-e, clock mục tiêu 4 ns.

## Kết quả XSim

| Phép đo | Trước, chu kỳ | Sau, chu kỳ | Giảm |
|---|---:|---:|---:|
| PreAnalysis 8×8, QP 0 | 44.516 | 24.274 | 45,47% |
| PreAnalysis 16×24, QP 51 | 209.128 | 78.899 | 62,27% |
| PreAnalysis 64×64 phẳng, QP 32 | 568.921 | 161.416 | 71,63% |
| PreAnalysis 64×64 nhiễu, QP 32 | 3.473.438 | 954.490 | 72,52% |
| Đường Intra + TQ, 28 TU tổng hợp | 754.944 | 622.978 | 17,48% |
| Đường Intra + TQ, 1.678 lượt thử trong một CTU 64×64, QP 32 | 9.388.208 | 4.852.256 | 48,32% |

Trong ca 1.678 lượt thử, 1.198 TU 4×4 giảm từ 3.966.696 xuống 1.055.547 chu kỳ hoạt động (−73,39%). Nhóm 16×16 hiện tốn nhiều thời gian nhất với 1.646.246 chu kỳ. [CSV theo từng kích thước](data/issue-18-fast/cycles.csv) ghi số chu kỳ từ start tới done. Hai dòng tổng Intra + TQ gồm cả reset và thời gian nghỉ giữa các TU. Testbench chặn hai ngõ ra theo chu kỳ như cũ.

Ở 250 MHz, 4.852.256 chu kỳ tương đương 19,41 ms cho riêng các lượt thử của ảnh tổng hợp này. Mục tiêu 4K60 với hai nhân là khoảng 4.085 chu kỳ giữa hai CTU mỗi nhân khi cân bằng tải. Đây là hai đại lượng khác nhau. Cần đo khoảng nhận CTU của tile tích hợp trước khi kết luận về FPS. Trên 28 TU, đường Gen 2.2 vẫn tốn 2,78 lần số chu kỳ của đường cũ 224.476 chu kỳ. Hai thuật toán có thể chọn level khác nhau.

## Thay đổi phần cứng

- **RDOQ** đọc trực tiếp bảng giá đóng gói trên RAM một cổng. Vòng quét tìm vị trí cuối đồng thời xóa vùng level và delta của TU đang chạy. Các mảng chi phí và prefix được ghi trước khi đọc. Bản thử dừng sớm đạt 5.042.331 chu kỳ nhưng có đường tới hạn ước tính 5,067 ns. Bản chọn quét đủ TU, đạt II 1 cho vòng quét và giảm thêm 190.075 chu kỳ trên ca 1.678 TU. II của vòng quét không phải II của toàn TU.
- **SATD** tạo residual từng mẫu từ biên đã chọn rồi tính Hadamard theo hàng và cột trên ô 4×4 hoặc 8×8. Tính trị tuyệt đối rồi chuẩn hóa riêng từng ô. Vùng làm việc không cần chứa toàn bộ ảnh dự đoán của PU.
- **Gradient10** đếm song song số ngưỡng góc đã vượt hoặc bằng, giữ quy tắc bằng ngưỡng của model. Pipeline tính tổng và độ lệch theo dải, giữ phụ thuộc histogram và thứ tự phân xử khi bằng điểm.
- **Đầu vào** giữ nguyên hợp đồng RAM và handshake. Phía cấp dữ liệu phải giữ ổn định bảng giá, scan và cấu hình trong giao dịch. Mã model gốc, thuật toán chọn ứng viên, CABAC và RTL Transform giữ nguyên.

## Ước lượng Vitis HLS

| IP | LUT trước → sau | FF trước → sau | BRAM18 trước → sau | DSP trước → sau | Chu kỳ clock ước tính sau |
|---|---:|---:|---:|---:|---:|
| parallel_quant | 30.242 → 16.749 | 11.950 → 10.835 | 57 → 17 | 34 → 32 | 2,892 ns |
| preanalysis | 35.146 → 32.344 | 15.234 → 16.369 | 108 → 71 | 7 → 19 | 3,602 ns |
| gradient | 15.794 → 17.184 | 6.848 → 7.685 | 20 → 19 | 0 → 8 | 3,490 ns |
| score | 18.309 → 14.288 | 8.087 → 8.594 | 88 → 52 | 7 → 15 | 3,154 ns |

[Bảng số liệu HLS](data/issue-18-fast/hls.csv). Gradient và score là hai top kiểm thử riêng có logic trùng với preanalysis. Không cộng bốn hàng thành diện tích một tile. PreAnalysis tiết kiệm 37 BRAM18 nhưng dùng thêm 12 DSP, 1.135 FF và giảm biên timing dự kiến.

## Vivado sau định tuyến đường Intra + TQ

Đo riêng intra_tq trong chế độ OOC, cùng clock 4 ns và input/output delay 0 ns. Đơn vị BRAM ở bảng này là tile 36 Kb. [CSV sau định tuyến](data/issue-18-fast/route.csv) có cả chỉ số setup và hold.

| Bản đo | LUT | FF | BRAM36 | DSP | URAM | WNS nội bộ | WHS nội bộ | WHS gồm I/O |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| 368274c | 18.461 | 10.825 | 38,5 | 77 | 0 | +0,501 ns | +0,019 ns | −0,080 ns |
| Thử quét ngược, dừng sớm | 15.992 | 9.522 | 12,5 | 73 | 0 | −0,207 ns | +0,019 ns | −0,080 ns |
| 81e5e45 | 15.920 | 9.582 | 12,5 | 73 | 0 | +0,425 ns | +0,019 ns | −0,080 ns |

Đường từ RAM hệ số đến DSP của bản dừng sớm vi phạm setup. Bản 81e5e45 đạt setup và hold giữa các thanh ghi tại 250 MHz, dùng ít hơn 2.541 LUT, 1.243 FF, 26 BRAM36 và 4 DSP so với 368274c. Cả 23.304 net cần định tuyến đều route xong, không có net lỗi. Giá trị 279,72 MHz trong CSV suy ra từ setup, chưa quét tần số.

**Chưa đạt hold toàn khối.** Vivado báo 607 endpoint vi phạm, đường xấu nhất xuất phát từ top1[1]. Trong OOC các cổng chưa có vị trí và đường clock như khi ghép hệ thống. Cần route lại với nguồn và đích đồng bộ thực, ràng buộc I/O theo thiết kế tích hợp và kiểm tra cả hai loại slack trước khi nghiệm thu.

## Kiểm chứng và cách chạy

1. Từ [hls/encoder](../../hls/encoder/README.md), chạy python verify.py --hls --rtl trong môi trường Vitis và Vivado. Đặt HEVC_HM trỏ đến HM 20.0 TAppDecoderStatic và để trống HEVC_RACE cho ca tổng hợp. Có thể chạy riêng python profile_cycles.py sau khi mô phỏng để tạo build/cycles.csv.
2. C++ đối chiếu 4.368 TU RDOQ, 2.975 phép SATD trên 35 mode và 208 bảng CTU trên QP 0–51. Kiểm cả zero, sát ngưỡng, dấu, scan ngắn, stride lớn hơn chiều rộng và phần đệm. XSim độc lập qua 624 TU và 212.160 level với backpressure, thay QP, kích thước và thành phần qua các giao dịch.
3. XSim kiểm tra cả 4.774 word của mỗi CTU, sau đó chạy lại bốn CTU của ảnh 66×66 đệm thành 72×72 bằng python replay_vectors.py. Bộ EV01 trước đó phải tồn tại cho cả Gen 2.1 và 2.2. CABAC khớp 4.995 byte ở bản 2.1 và 3.253 byte ở bản 2.2.
4. Ở ca chung 64×64 QP 32, 1.678 TU khớp mọi level và pixel, CABAC khớp 1.471 byte. SHA-256 của file Annex B và ảnh tái tạo khớp mốc đầu, HM giải mã khớp 6.144 byte. Host qua tám cấu hình so byte với model và FFmpeg. python tiles.py qua 66×66 một tile và 720p, 1080p, 4K hai tile với HM trên một frame nhiễu mỗi ca.
5. Với HEVC_RACE trỏ đến RaceHorses 416×240, chạy python cabac.py. Ở QP 32, XSim kiểm tra 8.073 byte CABAC của frame đầu, 2.117 byte của bản thu về 128×128 và 31.434 byte của bản phóng lên 1920×1080. HM giải mã khớp cả ba. Các phép thử này chỉ phát lại CABAC qua RTL.
6. Chạy vivado -mode batch -nolog -nojournal -source tu.tcl -tclargs route sau khi tạo snapshot direct. Luồng điều phối CU, quản lý reference, quyết định SAO và đóng NAL vẫn dùng host. Thử nghiệm hai tile trên CPU chưa chứng minh được thông lượng hoặc công suất trên bo.
