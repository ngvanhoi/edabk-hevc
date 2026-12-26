# Đánh giá kiến trúc HEVC All-Intra trên ZCU104

> Đây là mốc trước tối ưu. Xem [kết quả mới của #18](issue-18-fast.md) để so sánh RDOQ, Gradient10 và SATD.

Ngày 26/12/2026 · Nhánh phần cứng nguyen-ba-duc tại c69be26 cùng mã HLS cục bộ · Vivado và Vitis 2024.2 · xczu7ev-ffvc1156-2-e.

**Giữ RTL hiện có và chốt [Gen 2.2 tại 7400f1b](https://github.com/ngvanhoi/edabk-hevc/tree/7400f1b9630764537bb9052fdecd59f617ce21b7) cho tích hợp.** Gen 2.2 giảm số lần thử TU và tăng tốc model CPU. Ở phiên bản FPGA hiện tại, đường TU mới tốn gấp 3,36 lần số chu kỳ trên cùng bộ 28 đầu vào. Ưu tiên tối ưu một nhân và xác minh thông lượng trước khi nhân đôi. Chưa có bitstream FPGA cho encoder hoàn chỉnh.

## Ranh giới hiện tại

| Tầng | Đã chạy | Việc còn lại trên PL |
|---|---|---|
| DDR → CTU | IP chuyển hình chữ nhật, test AXI-Lite và bộ nhớ AXI, kiểm tra descriptor và AU bằng C | Kết nối PS, DMA burst, cache và hàng đợi tile thực |
| Gradient10 | HLS tạo bảng 341 PU, 85 cờ prune, 256 cờ TS, XSim so từng word | Song song hóa gradient, SATD và quản lý hai vùng luma |
| MPM → Full RDO → FlatEncCu | HLS shortlist, RD cost, chọn partition, CPU duyệt cây và giữ trạng thái | Lịch thử, ước lượng bit đầy đủ, snapshot và rollback, bộ giới hạn bin Gen 2.2 |
| Prediction → Transform → Quant → inverse → reconstruction | Đường TU RTL trực tiếp, hai lựa chọn RDOQ, XSim có backpressure | Giảm khoảng nhận TU, cung cấp bảng rate/scan, line buffer reference trước lọc |
| DBF và SAO | XSim cho 156 cửa sổ DBF, 24 block SAO. Host điều phối biên và thống kê | Lịch DBF lệch 4 mẫu, SAO lệch 5, line buffer, quyết định và merge SAO |
| CABAC → Annex B | RTL nhận cú pháp đã chốt, kiểm tra RBSP và escape. Host đóng NAL | Nối FIFO trực tiếp, điều phối từng slice và phát AU trên ARM |

Trong thử nghiệm chung, CPU ghi danh sách ứng viên, XSim tính level và mẫu tái tạo, CPU đọc lại để quyết định, sau đó XSim mã hóa cú pháp thắng. Chỉ commit CU thắng sang CABAC. Reference để dự đoán phải lấy trước lọc. Giao dịch qua file chưa mô phỏng được nghẽn đồng thời giữa các tầng. Không cộng các độ trễ riêng để suy ra FPS hệ thống.

## So sánh trực tiếp hai model

RaceHorses 416×240, 8 frame đầu, YUV420p8, fast, 1 tile, 30 fps nguồn. CMake Release, MinGW 13.2, i7-14700K. Mỗi QP chạy xen kẽ hai bản, bỏ lần đầu, lấy trung vị 5 lần tính cả khởi động và I/O. Máy có tác vụ Vivado đồng thời. PSNR-Y gộp theo SSE của 8 frame. HM 20.0 giải mã khớp từng byte cho cả 8 bitstream.

| QP | FPS CPU 2.1 → 2.2 | Thay đổi | kbit/s 2.1 → 2.2 | PSNR-Y dB 2.1 → 2.2 |
|---:|---:|---:|---:|---:|
| 22 | 8,70 → 9,80 | +12,62% | 5.153,25 → 5.167,98 | 41,997 → 41,989 |
| 27 | 10,27 → 11,25 | +9,51% | 3.229,26 → 3.236,10 | 37,872 → 37,870 |
| 32 | 12,33 → 13,32 | +8,03% | 1.856,37 → 1.866,36 | 33,879 → 33,883 |
| 37 | 15,39 → 16,21 | +5,30% | 1.001,94 → 1.007,37 | 30,471 → 30,475 |

Trên clip này bitrate tăng 0,21–0,54% ở cùng QP, |ΔPSNR-Y| dưới 0,009 dB. [Dữ liệu từng lần chạy](data/gen22-fpga/results.json) và [bảng so sánh](data/gen22-fpga/benchmark.csv).

Để tham khảo chất lượng trên nhiều clip, [báo cáo CI #46 tại ce8047a](https://github.com/ngvanhoi/edabk-hevc/blob/7400f1b9630764537bb9052fdecd59f617ce21b7/docs/reports/issue-46-parallel-rdoq-ts-lut.md) cho bộ full_90f. BD-Y dương nghĩa là tốn thêm bitrate ở cùng chất lượng. Đây là kết quả model được công bố trước đó, cấu hình đo trên bo vẫn cần đánh giá riêng.

| Cấu hình | BD-Y so HM 20.0 | So x265-medium 1T | So Gen 2.1 cùng cấu hình | TU/CTU trung bình |
|---|---:|---:|---:|---:|
| 1×1 | +5,0579% | −0,5294% | +0,1336% | 975,1 |
| 2×1 LF0 | +5,5219% | −0,0939% | +0,1411% | 975,8 |
| 2×2 LF0 | +6,1942% | +0,5360% | +0,1341% | 977,1 |

## Vivado sau định tuyến từng khối

OOC, clock 4 ns, input và output delay 0 ns. BRAM tính theo tile 36 Kb. Cột MHz là ước lượng từ setup nội bộ 1.000/(4−WNS), chưa quét Fmax và chưa xác nhận toàn hệ thống. [CSV](data/gen22-fpga/route.csv).

| Top | LUT | FF | BRAM | DSP | URAM | WNS/WHS nội bộ ns | WHS gồm I/O ns | MHz ước lượng |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| cabac_tile_top | 2.743 | 1.068 | 2 | 0 | 0 | +0,256 / +0,033 | −0,080 | 267,09 |
| CABAC với thanh ghi đo hai phía | 2.690 | 1.133 | 2 | 0 | 0 | +0,251 / +0,017 | −0,080 | 266,74 |
| hevc_tq_top cũ | 14.397 | 4.549 | 13,5 | 48 | 0 | +0,059 / +0,018 | −0,080 | 253,74 |
| intra_tq DirectParallel | 18.461 | 10.825 | 38,5 | 77 | 0 | +0,501 / +0,019 | −0,080 | 285,80 |

Các đường xấu nhất về hold xuất phát từ s_axis_tdata[12], drive[25], cfg_sign_hiding và mode[0]. Lần lượt có 82, 53, 193 và 589 endpoint lỗi. Đường nội bộ đạt ở 250 MHz. Khi ghép tile cần định tuyến lại với thanh ghi nguồn/đích thực và kiểm tra toàn bộ setup lẫn hold. Hai dòng cuối khác phạm vi vì intra_tq còn có predictor và reconstruction. Không quy toàn bộ chênh lệch cho RDOQ. Không cộng cả hai cấu hình vào ngân sách một tile.

## Nút thắt thông lượng

XSim cùng 28 giao dịch luma, 7 mỗi kích thước, cùng tín hiệu chặn đầu ra. Mỗi đường so với thuật toán tương ứng. Thống kê theo kích thước tính từ start đến done. Dòng tổng gồm cả chu kỳ khởi động và nghỉ của testbench.

| TU | Intra + TQ cũ, chu kỳ | Intra + TQ DirectParallel, chu kỳ | Tỷ số mới/cũ |
|---|---:|---:|---:|
| 4×4 | 2.976 | 24.799 | 8,33 |
| 8×8 | 8.996 | 47.433 | 5,27 |
| 16×16 | 37.063 | 139.963 | 3,78 |
| 32×32 | 175.408 | 542.716 | 3,09 |
| Tổng | 224.476 | 754.944 | 3,36 |

Ở ảnh 64×64 tổng hợp QP 32, 1.678 TU chạy qua đường mới trong 9.388.208 chu kỳ mô phỏng, tương đương 37,55 ms nếu clock 250 MHz. Riêng 1.198 TU 4×4 chiếm 3.966.696 chu kỳ. Trên ảnh nhiễu 1080p QP 37 khác, số TU từ vector giảm 1.110.992 → 925.722 (−16,68%), còn 1.815,1 TU/CTU trung bình. Tên DirectParallel mô tả thuật toán. [Adapter](../../hls/encoder/parallel_axis.sv) hiện nạp đủ một TU rồi mới chạy và đọc kết quả, không nhận chồng TU tiếp theo.

| Phép đo khác | Kết quả | Cách hiểu |
|---|---:|---|
| Preanalysis 64×64 phẳng / nhiễu, QP 32 | 568.921 / 3.473.438 chu kỳ | Độ trễ của từng lần gọi IP |
| CABAC RaceHorses 416×240 QP 32 | 163.489 chu kỳ / 28 CTU | 5.839 chu kỳ/CTU kể cả chặn đầu ra |
| CABAC RaceHorses phóng lên 1080p | 2.700.309 chu kỳ / 510 CTU | 5.295 chu kỳ/CTU trên ảnh nội suy |
| CABAC arithmetic, Gen 1 seed 0 | 4.302 bin liên tiếp | II 1 trong chuỗi liên tục, thời gian cả CTU còn phụ thuộc cú pháp và FIFO |

4K60 cần 60 × 34 × 60 = 122.400 CTU/s. Ở 250 MHz, hai nhân cân bằng tải có trung bình 4.085 chu kỳ giữa hai CTU trên mỗi nhân. #18 đặt mốc riêng 2.500 chu kỳ/CTU. Với 2.040 CTU/frame và mức 975,8 TU/CTU tham khảo, ngân sách bình quân của một nhân chỉ khoảng 4,19 chu kỳ cho mỗi lượt TU nếu xử lý nối tiếp. Đây là ước lượng quy mô cần thiết. Không dùng nó để dự báo FPS. Trước khi chọn số lane cần đo số mẫu/CTU, tỷ lệ zero và tải lệch tile. Giới hạn [24.576 bin/CTU](https://github.com/ngvanhoi/edabk-hevc/blob/7400f1b9630764537bb9052fdecd59f617ce21b7/docs/reports/issue-47-worst-case-bin-budget-signoff.md) bảo vệ tài nguyên đệm nhưng không đảm bảo 4K60.

## Đối chiếu tiêu chí GitHub

| Issue | Bằng chứng tại workspace | Còn thiếu |
|---|---|---|
| [#15](https://github.com/ngvanhoi/edabk-hevc/issues/15) | [Đặc tả và EV01](../../hls/encoder/INTERFACE.md), 6 nhóm × 6 ca × 2 phiên bản. Hai lần xuất khớp hash, đầu ra khớp bản gốc, HM khớp 12/12. Kiểm tra stride, tràn AU và retry | Hai bên duyệt giao diện, testbench độc lập đầy đủ cho phần RDO và bộ điều khiển |
| [#16](https://github.com/ngvanhoi/edabk-hevc/issues/16) | XSim Gen 1 so 52 packet, 30.342 byte, 238.321 bin và 64 packet escape. Verilator + HM 4 ca × 2 seed. XSim + HM Gen 2.2 tại 128×128, 416×240 và 1080p nội suy | Xác nhận timing I/O khi ghép. Escape và zero-word sau ghép header là khối riêng |
| [#17](https://github.com/ngvanhoi/edabk-hevc/issues/17) | XSim Gen 1 QP 0–51, TU 4–32, 1.352 transform, 1.352 dequant, 884 RDOQ, 676 chuỗi TQ. Có P&R, [latency và II](issue-17-transform-quant.md) | Đủ dữ liệu đánh giá chức năng Gen 1. Còn hold tại cổng OOC và xác nhận tần số khi tích hợp |
| [#18](https://github.com/ngvanhoi/edabk-hevc/issues/18) | Đã route TU. Replay TU và CABAC 64×64, 1.471 byte CABAC, bitstream 12.288 bit và YUV khớp HM. Đã thử 8 cấu hình host với FFmpeg | Cần tile RTL tự chạy, nối FIFO, full RDO, buffer dòng, lọc và CABAC. Chưa có P&R hoặc cycles/CTU toàn nhân, chưa nghiệm thu full RTL Gen 2.1 |
| [#19](https://github.com/ngvanhoi/edabk-hevc/issues/19) | Host + HM QP 32 một frame nhiễu mỗi ca. 66×66 một tile, 720p/1080p/4K hai tile, mỗi tile một slice. AU tương ứng 3.267 / 609.055 / 1.373.817 / 5.480.254 byte | Chưa có 2 nhân PL, firmware hoàn chỉnh hoặc bo qua JTAG. Chưa đo 4K60, dưới 1 ms, p95, công suất, FPS/W, J/frame, BD-rate trên bo và trần 75% tài nguyên |

66×66 chỉ có hai cột CTU. Model yêu cầu ít nhất bốn CTU mỗi cột tile khi chia nhiều cột. Không tính ca này là ca hai tile. Hai bản 128×128 và 1080p trong bài CABAC dùng cùng frame RaceHorses 416×240 đã resize. Bộ vector EV01 dùng nhiễu xác định seed 311. Cả ba test CTest của 7400f1b qua trên Linux với HM 20.0 static và FFmpeg. Trên Windows, ModelTests qua, bộ CLI cần khai báo HM còn BenchmarkUtilsTest gặp WinError 193 khi chạy script giả lập Unix.

## Kế hoạch triển khai

1. Đóng băng giao diện bằng SHA và [bộ vector](../../hls/encoder/golden.py). Người làm model chỉ đề nghị đổi mốc khi thay đổi thuật toán, bảng dữ liệu hoặc giới hạn bộ đệm. Người làm FPGA chạy hồi quy rồi quyết định khối phải sửa. Giữ [Gen 2.1](https://github.com/ngvanhoi/edabk-hevc/tree/8ccc66ea5db0b286ca7bc8820baab14449f776cc) cho #15 và #18, Gen 1 cho #16 và #17.
2. Ưu tiên 4×4, kiểm tra bỏ qua TU toàn zero, giữ bảng giá theo QP, phân bank và chồng nạp/tính/đọc. Đo lại 28 TU và 1.678 TU sau từng thay đổi. Song song hóa SATD dùng lại dữ liệu cạnh. Bất kỳ thay đổi cắt ứng viên nào cần model làm chuẩn trước.
3. Ghép một tile có backpressure, ánh xạ line buffer, kiểm tra clamp bin, so cú pháp thắng và phục hồi ảnh. Route với I/O thực. Chỉ nhân hai tile sau khi đo khoảng nhận CTU, tài nguyên và độ lệch tải. Tiếp đó mới đo hai mốc độ trễ và công suất trên bo.

Xem [hướng dẫn chạy](../../hls/encoder/README.md). Với ba top RTL độc lập đặt EDABK_CORE_PORT_TIMING=1 và chạy [measure_core.tcl](../../fpga/zcu104/measure_core.tcl) từ thư mục riêng cho mỗi top với tham số tên top và 4.0. Đối với intra_tq dùng tu.tcl -tclargs route. Chạy metrics.py sau benchmark và định tuyến để xuất CSV.
