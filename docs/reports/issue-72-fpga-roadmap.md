# HEVC Gen 2.2 trên ZCU104 • Lộ trình và kết quả kiểm chứng ngày 29/12/2026

**Nguyễn Bá Đức** · Golden Model [7400f1b](https://github.com/ngvanhoi/edabk-hevc/commit/7400f1b9630764537bb9052fdecd59f617ce21b7) · [Mã và dữ liệu thử nghiệm](https://github.com/ngvanhoi/edabk-hevc/commit/f780c191190c3fd863ed25fcfe5307145ff3e181)

**Đã chạy trên ZCU104 ở 200 MHz.** Năm mạch tự kiểm tra (BIST) đều đạt khi nạp riêng qua JTAG. Bảy lượt của các bản cuối trả về đúng số chu kỳ, chỉ số kết thúc và trạng thái VIO. Mốc tiếp theo là **một Tile tự mã hóa từ ảnh gốc tới luồng HEVC**. Chưa đo FPS toàn encoder hay truyền video qua DDR trên bo.

**Cập nhật 31/12/2026.** [M2.1 đã qua mô phỏng và định tuyến riêng](issue-76-ctu-refs.md). Bộ điều khiển đã tự cấp biên giữa các CTU, giữ được tham chiếu khi hủy và thử lại. Mạch mới chưa nạp lên bo. Các số liệu BIST trên bo dưới đây thuộc lần chạy 29/12.

## 1. Lộ trình sau khi kiểm thử trên bo

### 1.1. Những phần đã chạy được

Vivado 2024.2, ZCU104 `xczu7ev-ffvc1156-2-e`, RTL nền [6e9355f](https://github.com/ngvanhoi/edabk-hevc/tree/6e9355f1b0ba434c36591cf51114f657bfbc300a) cùng mạch thử riêng cho từng khối. Mỗi hàng là **một cấu hình FPGA độc lập**. Một chu kỳ ở 200 MHz dài 5 ns. Thời gian dưới đây tính từ bộ đếm trên bo cho toàn bộ bài thử của hàng tương ứng, không gồm thời gian nạp. Không cộng các hàng hoặc dùng chúng làm thời gian cho một CTU.

| Khối đã PASS | Dữ liệu thực sự được kiểm tra | Lượt đạt bản cuối | Chu kỳ/lượt | Thời gian (µs) | Setup / hold xấu nhất (ns) |
|---|---|---:|---:|---:|---:|
| Chọn cây CU bằng quy hoạch động | 4 CTU có sẵn chi phí, QP 22/27/32/37, so 108 TU | 1/1 | 6.480 | 32,400 | +1,569 / +0,011 |
| CABAC | 4.829 lệnh từ vùng giữa RaceHorses, QP 32, so 475 byte và TLAST | 1/1 | 7.558 | 37,790 | +0,656 / +0,005 |
| Intra–TQ hai bộ | 76 TU tổng hợp đầu tiên, QP 32, cỡ 4–32, so 24.400 mẫu | 3/3 | 434.832 | 2.174,160 | +0,448 / +0,010 |
| SAO | 12 ca 32×32 và 64×64, tắt lọc, bốn hướng cạnh và lọc theo dải, so 30.720 mẫu | 1/1 | 32.429 | 162,145 | +0,740 / +0,004 |
| DMA và AXI | 5 ca với BRAM trong PL, đọc, ghi, thiếu dung lượng, lỗi đọc và lỗi ghi | 1/1 | 676 | 3,380 | +1,636 / +0,010 |

**Bằng chứng.** [CSV từng lần nạp, trạng thái VIO, timing và SHA-256 của bitstream, LTX, log](https://github.com/ngvanhoi/edabk-hevc/blob/067d0d09277c8ea3ac2c30a46a79d26da37bc151/docs/reports/data/issue-72-fpga/zcu104-board-200mhz.csv). Đã đối chiếu bitstream với tệp thăm dò LTX, kiểm tra EOS và DONE sau cấu hình, CRC không báo lỗi. Mỗi mạch báo `RST_N=1, DONE=1, FAILED=0`. Chỉ số cuối của CU, CABAC và Intra–TQ đếm từ 0. SAO trả số mẫu và DMA trả số ca. Cả năm báo cáo sau định tuyến đều có TNS và THS bằng 0, không có điểm cuối nội bộ thiếu ràng buộc. Bốn đầu ra LED được loại khỏi kiểm tra thời gian. Cột setup/hold lấy giá trị xấu nhất toàn thiết kế, gồm cả logic debug.

**Vì sao chỉ tính bản cuối của Intra–TQ?** Bản gốc lỗi ngay chu kỳ 1.029 ở cả 200 và 125 MHz. Sau khi chia ROM thành sáu bank, bản chưa giới hạn vị trí vẫn lỗi ở chu kỳ 25.153. Đặt lại cùng thiết kế trong vùng CLOCKREGION X0Y0–X3Y3 và tránh các vị trí RAM phía trên đã cho cùng kết quả trong ba lần nạp. Kết quả phụ thuộc cách bố trí trên bo đã thử. Chưa xác định nguyên nhân vật lý. Cần lặp lại khi ghép Tile và kiểm tra trên bo thứ hai nếu có.

### 1.2. Trạng thái các mốc và tiêu chí chuyển bước

| Mốc | Trạng thái | Bước nghiệm thu |
|---|---|---|
| [M0 #72](https://github.com/ngvanhoi/edabk-hevc/issues/72), [SDH #64](https://github.com/ngvanhoi/edabk-hevc/issues/64) | **Hoàn thành** | Giữ kiểm tra tự động số chu kỳ và ẩn bit dấu khi thay đổi RTL. |
| [M1 #73](https://github.com/ngvanhoi/edabk-hevc/issues/73) | **Hoàn thành** | Luồng chọn cây CU và xuất TU đã kiểm tra 896 CTU trong mô phỏng. Bo đã qua tập con 4 CTU. |
| [Hai Intra–TQ #66](https://github.com/ngvanhoi/edabk-hevc/issues/66), [SAO #68](https://github.com/ngvanhoi/edabk-hevc/issues/68), [CABAC #69](https://github.com/ngvanhoi/edabk-hevc/issues/69) | **Đạt BIST riêng** | Thay lệnh và chi phí từ ROM bằng dữ liệu thực, kiểm tra phụ thuộc tham chiếu, chặn luồng và thứ tự kết quả. |
| [M2.1 #76](https://github.com/ngvanhoi/edabk-hevc/issues/76) | **Hoàn thành phần RTL giữa CTU** | XSim 938 CTU mỗi chế độ. Phát lại qua host và HM khớp 8/8 cấu hình, gồm 1080p. Kiểm tra lại hold khi ghép nguồn pixel. |
| [M2.2 #77](https://github.com/ngvanhoi/edabk-hevc/issues/77) | [Đang làm, 31/12](issue-77-cu-search.md) | Đã nối PreAnalysis với xếp hạng mode và chọn cây với RAM biên. XSim qua 149 CTU mỗi chế độ. Tiếp theo cần khôi phục pixel thử theo từng TU, ghép hai Intra–TQ và xử lý hold ở giao tiếp. Host còn cấp ứng viên và sửa bin. |
| [M2 #74](https://github.com/ngvanhoi/edabk-hevc/issues/74), [một Tile #18](https://github.com/ngvanhoi/edabk-hevc/issues/18) | **Ưu tiên 1, đang mở** | Ghép điều phối CU, chọn mode, tái tạo, DBF, SAO, CABAC và đóng gói NAL. So cây, hệ số, pixel và từng byte với model, giải mã bằng HM 20.0 rồi chạy BIST toàn Tile. |
| [Timing #70](https://github.com/ngvanhoi/edabk-hevc/issues/70) | **Đạt riêng 200 MHz** | Định tuyến lại thiết kế ghép ở 4 ns, kiểm tra cả setup và hold, tài nguyên và ảnh hưởng của vị trí BRAM. |
| [M3 #75](https://github.com/ngvanhoi/edabk-hevc/issues/75) | **Đã qua AXI với BRAM** | Chuẩn bị driver PS song song M2. Dùng DDR thật để kiểm tra cache, lỗi, timeout, vùng biên và ít nhất hai khung liên tiếp, đo byte, thời gian chờ và FPS. |
| [Nhiều nhân #19](https://github.com/ngvanhoi/edabk-hevc/issues/19) | **Chờ M2 và M3** | Sau khi một Tile chạy đúng với DDR, đo tải hai nhân, tài nguyên, băng thông và FPS toàn hệ thống. |

**Phần còn thiếu để tự mã hóa** gồm tạo chi phí từ ảnh gốc, quyết định mode và chia CU/TU, giữ hoặc khôi phục tham chiếu theo nhánh thắng, giới hạn bin, lọc và đóng gói luồng cuối. Chưa có phép thử riêng trên bo cho toàn bộ PreAnalysis, Full RDO, bộ nhớ tham chiếu hay DBF trong bộ kết quả này. Hai bộ Intra–TQ xử lý các lượt thử bên trong một nhân.

### 1.3. Nút thắt và phép đo kế tiếp

- [Đo hai Intra–TQ trong XSim](https://github.com/ngvanhoi/edabk-hevc/blob/67fb638c41e80e9a7f4abd26b19a87ebdc7edae8/docs/reports/issue-66-dual-tile.md) cho thấy 2.988 lượt thử trên hai CTU. Chạy song song giảm 36,45% tổng chu kỳ. Khoảng nhận duy nhất giữa hai CTU vẫn là 1.080.153 nhịp. **434.832 nhịp trên bo chỉ bao gồm 76 lượt thử** nên không thể dùng hai con số này để tính mức tăng tốc.
- Ưu tiên [giảm số nhánh phải tính đầy đủ #71](https://github.com/ngvanhoi/edabk-hevc/issues/71), giữ đúng quy tắc đồng điểm. Với [PreAnalysis #67](https://github.com/ngvanhoi/edabk-hevc/issues/67), dùng lại SATD giảm 23,06% trên ảnh phẳng nhưng tăng 1.033 chu kỳ ở mỗi ảnh có chi tiết. Cần đo nhiều khung trước khi chốt.
- Kiểm thử M2 theo thứ tự 128×128, RaceHorses 416×240 và 1080p trong XSim. Đo khoảng nhận liên tục, chu kỳ mỗi khung và thời gian chờ ở từng khâu. Đưa tập nhỏ đã khớp lên bo. Mục tiêu 4K60 hai nhân cân tải cho phép khoảng **3.268 nhịp/CTU/nhân ở 200 MHz** hoặc **4.085 ở 250 MHz**. Đây là ngân sách thiết kế.

## Các phép đo mô phỏng và định tuyến trước khi chạy bo

Các mục 2–6 lưu mốc so sánh, gồm cả bản tuần tự và phép định tuyến từng khối riêng ở 4 ns. Kết quả chạy bo mới nhất nằm ở mục 1.

## 2. Tối ưu thời gian thử khối biến đổi

**Cách đo.** HEVC All-Intra Main 8-bit 4:2:0, `fast`, một tile, QP 32. XSim 2024.2, Intra–TQ tuần tự, biến đổi 4 làn. Cắt hai vùng 64×64 tại (176, 88) và (0, 0) từ khung đầu RaceHorses 416×240. Mã hóa riêng từng ảnh, thêm ảnh hoa văn và ảnh phẳng giá trị 128. CPU cấp lệnh thử. Đầu ra hệ số phải chờ 2 trong 7 nhịp, đầu ra ảnh chờ 1 trong 5 nhịp. Đã chạy lại [mốc cũ](https://github.com/ngvanhoi/edabk-hevc/blob/1dbed4ebaf9f0d0932243cf438cbb53df3e5b32c/docs/reports/data/issue-18-system/trace.csv) trước khi thay đổi.

**Thay đổi ở khối lượng tử hóa.** Để ẩn một bit dấu (SDH), cần tìm hệ số khác 0 đầu tiên, cuối cùng và tính chẵn lẻ trong nhóm 16 hệ số. Một lượt đọc đủ để lấy cả ba thông tin. Phép XOR các bit thấp nhất cho cùng tính chẵn lẻ với phép cộng, kể cả hệ số âm. Giữ nguyên thứ tự xét chi phí từ cuối về đầu và quy tắc bằng điểm. Cả vòng quét và vòng xét chi phí đều đạt khoảng khởi đầu vòng lặp II = 1 trong Vitis HLS.

Bảng ghi **chu kỳ trước → sau**. SDH nằm trong RUN của lượng tử hóa, RUN nằm trong Intra–TQ. Ví dụ ở vùng giữa, giảm 73,68% thời gian SDH giúp giảm 16,96% toàn Intra–TQ. Các cột không cộng lại.

| Ảnh | Lượt thử TU | SDH | RUN | Intra–TQ | Giảm Intra–TQ |
|---|---:|---:|---:|---:|---:|
| Hoa văn | 1.678 | 632.702 → 199.027 | 1.801.790 → 1.368.115 | 2.627.951 → 2.194.266 | 16,50% |
| Giữa | 1.507 | 465.263 → 122.475 | 1.224.377 → 881.589 | 2.020.861 → 1.678.109 | 16,96% |
| Góc | 1.493 | 381.244 → 97.141 | 1.113.196 → 829.093 | 1.896.616 → 1.612.495 | 14,98% |
| Phẳng | 48 | 0 → 0 | 20.640 → 20.640 | 109.856 → 109.856 | 0% |

**Đối chiếu.** XSim khớp 4.726/4.726 lượt thử về hệ số, tổng trị tuyệt đối, dấu kết thúc và điểm ảnh. Cả 4 bitstream và ảnh tái tạo qua phát lại đều khớp model. HM 20.0 giải mã khớp. Khi hai đầu ra luôn sẵn sàng, ảnh hoa văn giảm từ 2.573.173 xuống 2.139.498 nhịp. Bộ kiểm tra độc lập bao phủ TU 4–32, QP 0–51, khối rỗng, hệ số có dấu, ngưỡng lượng tử và TransformSkip. Đã kiểm tra 4.368 khối C++, 624 khối RTL gồm 212.160 hệ số, 28 giao dịch Intra–TQ và 56 giao dịch gối đầu.

[Dữ liệu từng ảnh](https://github.com/ngvanhoi/edabk-hevc/blob/f780c191190c3fd863ed25fcfe5307145ff3e181/docs/reports/data/issue-72-fpga/trace.csv) · [Phân bố theo cỡ TU](https://github.com/ngvanhoi/edabk-hevc/blob/f780c191190c3fd863ed25fcfe5307145ff3e181/docs/reports/data/issue-72-fpga/sizes.csv) · [Mã sinh HLS](https://github.com/ngvanhoi/edabk-hevc/blob/f780c191190c3fd863ed25fcfe5307145ff3e181/hls/encoder/stage.py)

## 3. Chọn cây CU liên tục và tự kiểm tra

**Thiết lập.** Dùng chi phí C++ trước giới hạn bin của 8 khung đầu RaceHorses 416×240 cho mỗi QP 22, 27, 32, 37. Mỗi CTU nhận 85 từ vào, sau đó mạch quy hoạch động chọn các khối giữ hoặc chia và xuất danh sách TU. Trong lúc trả kết quả cũ, bộ nhớ đầu vào nhận CTU kế. Thử hai chế độ nhận liên tục và chặn 180 nhịp đầu mỗi 1.024 nhịp kết hợp chặn 2 trong 7 nhịp.

Mỗi dòng là 224 CTU và 223 khoảng nhận liên tiếp. **Khoảng nhận** đo giữa hai từ đầu của hai CTU. **Độ trễ** đo từ lần nhận từ dữ liệu đầu tiên tới TU cuối được nhận. Ví dụ, ở QP 32 khi bị chặn, CTU kế tiếp bắt đầu trung bình sau 3.206 nhịp. 95% CTU hoàn tất trong tối đa 4.921 nhịp.

| QP | Khoảng nhận khi luôn sẵn sàng | Khoảng nhận khi chặn | Độ trễ trung bình khi chặn | P95 độ trễ khi chặn |
|---|---:|---:|---:|---:|
| 22 | 3.305,46 | 3.382,42 | 3.554,19 | 5.260 |
| 27 | 3.241,00 | 3.303,39 | 3.451,64 | 5.069 |
| 32 | 3.151,96 | 3.206,04 | 3.336,89 | 4.921 |
| 37 | 2.907,54 | 2.945,50 | 3.044,23 | 4.841 |

Mỗi chế độ khớp **69.324 TU/896 CTU** với dữ liệu chuẩn. Kiểm tra cả tổng bit ước lượng, sai số, thứ tự, kết thúc gói và độ ổn định khi bị chặn. Đã thử gói ngắn, gói dài, QP sai, reset khi nhận, khi tính và khi đang giữ kết quả.

**Tự kiểm tra bằng ROM.** Chọn 4 CTU gồm vùng đầy đủ, biên phải, biên dưới và góc ở bốn QP. Mô phỏng đúng 108 TU sau 6.480 nhịp. Đảo một bit dữ liệu kỳ vọng của TU thứ tư, mạch báo lỗi đúng chỉ số 3 tại nhịp 1.346. ROM chứa chi phí và kết quả đối chiếu. Mạch này chưa tạo chi phí từ ảnh gốc.

[Số liệu luồng CTU](https://github.com/ngvanhoi/edabk-hevc/blob/f780c191190c3fd863ed25fcfe5307145ff3e181/docs/reports/data/issue-72-fpga/partition_axis.csv) · [Đặc tả giao diện](https://github.com/ngvanhoi/edabk-hevc/blob/f780c191190c3fd863ed25fcfe5307145ff3e181/hls/encoder/INTERFACE.md) · [Mạch tự kiểm tra](https://github.com/ngvanhoi/edabk-hevc/blob/f780c191190c3fd863ed25fcfe5307145ff3e181/hls/encoder/partition_bist.sv)

## 4. CABAC và DMA

**CABAC.** Dùng khung đầu của mỗi bản RaceHorses, cùng QP 32 và cùng lệnh cho từng kích thước. So đầu ra luôn sẵn sàng, mẫu chặn cũ với seed 1 có cả khoảng nghỉ đầu vào, và chặn 512 nhịp trong mỗi 1.024 nhịp với đầu vào liên tục. Bảng ghi số nhịp trung bình mỗi CTU. Ví dụ, 160.908 nhịp chia 28 CTU bằng 5.746,71.

| Khung | CTU | Ký hiệu nhị phân (bin) | Luôn sẵn sàng | Seed 1 | Chặn dài |
|---|---:|---:|---:|---:|---:|
| 416×240 | 28 | 75.115 | 5.746,71 | 5.838,89 | 7.076,96 |
| 832×480 | 104 | 242.658 | 5.897,88 | 6.006,27 | 6.939,65 |

Cả sáu lượt khớp từng byte CABAC và dấu kết thúc. Khi luôn sẵn sàng, chỉ đạt 0,467 và 0,396 bin/nhịp. Nhóm chu kỳ còn lại ở khâu cấp cú pháp và điều phối chiếm 85.561/160.908 và 370.291/613.380 nhịp. Cần tách tiếp phần tạo cú pháp, đọc hệ số và khoảng trống giữa lệnh. Thời gian chờ đầu ra và các lần chuẩn hóa lại số học có thể trùng công việc khác.

**DMA.** Mô phỏng AXI 32 bit với thời gian chờ, hai khung tổng hợp 96×72 YUV 4:2:0, địa chỉ lệch 3 byte, mỗi hàng có 7 byte đệm. Kiểm tra từng thành phần qua bộ nhớ Tile, không chạy mã hóa trong bài này. Tổng 20.736 byte ghi khớp, giữ nguyên vùng bảo vệ, xử lý CTU biên và không có burst vượt ranh giới 4 KiB. Từ chối vùng thiếu 1 byte. Bộ giám sát phát hiện SLVERR khi đọc và DECERR khi ghi. Cờ lỗi còn cần nối tới ARM trước khi phần mềm có thể loại dữ liệu lỗi.

[Chu kỳ CABAC](https://github.com/ngvanhoi/edabk-hevc/blob/f780c191190c3fd863ed25fcfe5307145ff3e181/docs/reports/data/issue-72-fpga/cabac_profile.csv) · [Kiểm tra DMA](https://github.com/ngvanhoi/edabk-hevc/blob/f780c191190c3fd863ed25fcfe5307145ff3e181/docs/reports/data/issue-72-fpga/dma.csv) · [Bộ giám sát lỗi AXI](https://github.com/ngvanhoi/edabk-hevc/blob/f780c191190c3fd863ed25fcfe5307145ff3e181/hls/encoder/dma_status.sv)

## 5. Chi phí phần cứng và việc tiếp theo

Vivado 2024.2 định tuyến từng khối độc lập trên `xczu7ev-ffvc1156-2-e`, một clock 4 ns, độ trễ vào/ra 0 ns. WNS phản ánh biên setup, WHS phản ánh biên hold. Giá trị âm là còn vi phạm. Ví dụ, Intra–TQ mới có setup dư 0,312 ns nhưng còn 578 điểm cuối vi phạm hold. BRAM tính theo khối 36 Kb. Các cấu hình đều dùng 0 URAM.

| Khối | LUT | FF | BRAM | DSP | WNS (ns) | WHS (ns) | Tổng thiếu hold (ns) | Điểm lỗi hold |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| Intra–TQ cũ | 16.720 | 9.609 | 11,5 | 81 | +0,385 | −0,135 | −34,440 | 575 |
| Intra–TQ gộp SDH | 17.124 | 9.837 | 11,5 | 83 | +0,312 | −0,135 | −34,353 | 578 |
| Tự kiểm tra CU ban đầu | 2.449 | 1.974 | 1 | 2 | +1,193 | −0,029 | −0,074 | 4 |
| Tự kiểm tra CU sau sửa | 2.632 | 2.018 | 0,5 | 2 | +1,246 | 0,000 | 0,000 | 0 |

**Đánh đổi.** SDH mới tăng 404 LUT, 228 FF và 2 DSP. Đường hold xấu nhất đi từ `price_data[1]` vào bộ nhớ giá RDOQ. Hold giữa các thanh ghi nội bộ còn +0,019 ns. Phép đo này có trước khi ghép RAM và bộ điều phối hai Intra–TQ. Ở mạch tự kiểm tra CU, bỏ bộ chọn theo reset tại thanh ghi dữ liệu ROM đã loại 4 lỗi hold. Có đủ thời gian nạp từ chuẩn đầu tiên trước khi kết quả xuất hiện. WHS sau sửa vừa chạm 0,000 ns. Hai thiết kế sau sửa đều định tuyến đủ, không có lỗi setup, độ rộng xung hoặc điểm cuối nội bộ thiếu ràng buộc.

### 5.1. Từ 22 đến 29/12, khối lượng tính toán thay đổi thế nào?

**Cùng 1.678 lượt thử trên một CTU hoa văn, một bộ Intra–TQ dùng ít hơn 76,63% số nhịp trong XSim.** Trên hai vùng ảnh thật RaceHorses, riêng lần tối ưu ẩn bit dấu cuối tuần giảm 14,98–16,96% số nhịp của cả đường Intra–TQ (mục 2). Ảnh phẳng không kích hoạt bước này nên không giảm.

Ngày 22/12, [nhánh FPGA](https://github.com/ngvanhoi/edabk-hevc/tree/c69be26d1a2342ddbe54ceb9ac2b70e7227aa382) đã có TQ và CABAC riêng, còn [Golden Model](https://github.com/ngvanhoi/edabk-hevc/tree/82987699981e948cfd56e45cfbe9f036b4865b99) đã có Gradient10. Chưa có phép đo Intra–TQ tích hợp tương ứng ngày 22/12.

#### Phần cứng xử lý cùng một ảnh nhanh hơn bao nhiêu?

Bảng dùng số nhịp mô phỏng XSim. Cột cuối cho biết cứ 100 nhịp trước đây thì nay cần bao nhiêu nhịp. Ví dụ, Intra–TQ chỉ còn cần khoảng 23 nhịp để làm cùng lượng việc.

| Khối xử lý | Ảnh thử và QP | Mốc 27/12 | Mới nhất đến 29/12 | Giảm | Còn lại trên 100 nhịp |
|---|---|---:|---:|---:|---:|
| **Intra–TQ** | Hoa văn 64×64, QP 32 | 9.388.208 | **2.194.266** | **76,63%** | **23** |
| Phân tích trước | Nhiễu 64×64, QP 32 | 3.473.438 | 719.396 | 79,29% | 21 |
| Phân tích trước | Phẳng 64×64, QP 32 | 568.921 | 126.599 | 77,75% | 22 |
| Phân tích trước | 16×24, QP 51 | 209.128 | 65.321 | 68,77% | 31 |
| Phân tích trước | 8×8, QP 0 | 44.516 | 22.276 | 49,96% | 50 |

<details>
<summary>Chi tiết 4 lần tối ưu Intra–TQ trên cùng 1.678 lượt thử</summary>

Mỗi hàng cho biết số nhịp sau một thay đổi. Ví dụ, gộp bước ẩn bit dấu tiết kiệm thêm 433.685 nhịp so với phiên bản ngay trước đó.

| Phiên bản | Tổng nhịp | Nhịp tiết kiệm thêm |
|---|---:|---:|
| Ban đầu | 9.388.208 | — |
| [Tối ưu lượng tử hóa RDOQ](https://github.com/ngvanhoi/edabk-hevc/blob/38a5d7caf2991feec740b7a679ecf51e4774f421/docs/reports/issue-18-fast.md) | 4.852.256 | 4.535.952 |
| [Tối ưu xử lý khối biến đổi TU](https://github.com/ngvanhoi/edabk-hevc/blob/38a5d7caf2991feec740b7a679ecf51e4774f421/docs/reports/issue-18-tu.md) | 2.950.531 | 1.901.725 |
| [Chia RAM thành các vùng truy cập độc lập](https://github.com/ngvanhoi/edabk-hevc/blob/38a5d7caf2991feec740b7a679ecf51e4774f421/docs/reports/issue-18-p0.md) | 2.627.951 | 322.580 |
| Gộp bước ẩn bit dấu SDH | 2.194.266 | 433.685 |

</details>

#### Golden Model giảm được bao nhiêu công việc?

[Thử nghiệm trên quick_9f](https://github.com/ngvanhoi/edabk-hevc/blob/7400f1b9630764537bb9052fdecd59f617ce21b7/docs/reports/issue-46-parallel-rdoq-ts-lut.md) so sánh Full RDOQ với Parallel RDOQ kết hợp thử Transform Skip có điều kiện cho mode thắng. Ví dụ, mỗi CTU giảm trung bình gần 262 lượt thử khối biến đổi.

| Công việc trên một CTU | Trước | Sau | Mức giảm |
|---|---:|---:|---:|
| Lượt thử khối biến đổi TU trung bình | 1.233,7 | 971,8 | 21,23% |
| Lượt lượng tử hóa RDOQ trung bình | 752,8 | 618,6 | 17,83% |
| Phép chia 64 bit khi [quyết định bộ lọc SAO](https://github.com/ngvanhoi/edabk-hevc/blob/7400f1b9630764537bb9052fdecd59f617ce21b7/docs/reports/issue-45-sao-ram-rdcost.md) | 144 | 0 | Thay bằng vòng lặp cố định |

BD-rate Y tăng 0,1352% so với bản đối chứng trên quick_9f. Không nhân mức giảm lượt thử với mức giảm số nhịp XSim vì hai phép đo dùng dữ liệu khác nhau.

### 5.2. Còn cách mục tiêu 4K60 bao xa?

**Mục tiêu là mã hóa 60 khung hình 3840×2160 mỗi giây.** Mỗi khung có 2.040 CTU. Nếu hai nhân Tile chia đều tải ở 250 MHz, mỗi nhân cần nhận một CTU mới sau trung bình **4.085 nhịp** (16,34 µs). Mốc nội bộ HW-03 chặt hơn, ở 2.500 nhịp.

**Khối nào theo kịp nhịp nhận CTU?** Bảng so sánh với mốc 4.085 nhịp. Ví dụ, ở 416×240, CABAC phải tiết kiệm thêm khoảng 1.662 nhịp mỗi CTU ngay cả khi đầu ra luôn sẵn sàng.

| Khối | Điều kiện đo | Nhịp/CTU | So với mục tiêu 4K60 |
|---|---|---:|---|
| Chọn cây CU | QP 32, đã có sẵn chi phí | 3.152 | **Dư 933 nhịp** |
| CABAC | 416×240, đầu ra sẵn sàng | 5.747 | **Vượt 1.662 nhịp** |
| CABAC | 832×480, đầu ra sẵn sàng | 5.898 | **Vượt 1.813 nhịp** |

**Khối nào cần ưu tiên tối ưu?** Trên cùng vùng giữa ảnh RaceHorses 64×64, QP 32, Intra–TQ tốn 2,33 lần số nhịp phân tích trước. Bảng quy đổi thời gian xử lý tuần tự ở 250 MHz để thấy quy mô công việc so với 16,34 µs.

| Khối | Nhịp xử lý một vùng | Thời gian quy đổi | Ưu tiên |
|---|---:|---:|---|
| Intra–TQ, 1.507 lượt thử | 1.678.109 | 6,71 ms | 1 · Giảm lượt thử và xử lý song song |
| [Phân tích trước](https://github.com/ngvanhoi/edabk-hevc/blob/38a5d7caf2991feec740b7a679ecf51e4774f421/docs/reports/data/issue-18-system/pre.csv) | 721.478 | 2,89 ms | 2 · Giảm phép tính SATD lặp lại |

**Chưa xác nhận 4K60 trên bo.** Thời gian xử lý một vùng có thể dài hơn khoảng cách giữa hai lần nhận CTU khi các công đoạn chạy chồng lên nhau. Cần đo luồng liên tục để xác định FPS toàn hệ thống.

**Cập nhật sau lần đo này.** Hai bộ Intra–TQ đã chạy chung với bộ điều phối và RAM trong BIST riêng. Mục 1.2 liệt kê các bước ghép toàn Tile và đo từ DDR đến luồng HEVC.

[CSV sau định tuyến](https://github.com/ngvanhoi/edabk-hevc/blob/f780c191190c3fd863ed25fcfe5307145ff3e181/docs/reports/data/issue-72-fpga/route.csv) · [Quy trình Intra–TQ](https://github.com/ngvanhoi/edabk-hevc/blob/f780c191190c3fd863ed25fcfe5307145ff3e181/hls/encoder/tu.tcl) · [Quy trình thử từ ROM](https://github.com/ngvanhoi/edabk-hevc/blob/f780c191190c3fd863ed25fcfe5307145ff3e181/hls/encoder/partition_bist.tcl)

## 6. Tái hiện kết quả

Trong `hls/encoder` của [nhánh RTL tại f780c19](https://github.com/ngvanhoi/edabk-hevc/blob/f780c191190c3fd863ed25fcfe5307145ff3e181/hls/encoder/), kiểm tra trực tiếp các CSV đã lưu bằng Python 3.

```sh
python -m unittest test_fpga_check
python fpga_check.py ../../docs/reports/data/issue-72-fpga/trace.csv --axis ../../docs/reports/data/issue-72-fpga/partition_axis.csv
```

Để chạy lại mô phỏng, dùng Windows, GCC MinGW 13.2, CMake, Ninja, Vitis HLS và Vivado 2024.2. Chuẩn bị worktree `model-gen2.2` sạch ở `7400f1b` cạnh repo RTL, môi trường Python theo [verify.py](https://github.com/ngvanhoi/edabk-hevc/blob/f780c191190c3fd863ed25fcfe5307145ff3e181/hls/encoder/verify.py), `HEVC_RACE` trỏ đến RaceHorses 416×240 với bản 832×480 cùng thư mục, `HEVC_HM` trỏ tới HM 20.0 TAppDecoderStatic. Giữ file video và file build ở máy thử nghiệm.

```sh
python verify.py --hls --rtl
python rtl.py --pipe
python system_cpu.py
python system_rtl.py trace cabac_profile entropy io
python partition_profile.py
python partition_axis.py
python partition_bist.py
python fpga_check.py build/system/trace.csv --axis build/system/partition_axis.csv
vivado -mode batch -source tu.tcl -tclargs route
vivado -mode batch -source partition_bist.tcl
```

Phiên này dùng lại RTL đã tổng hợp của các IP không đổi, tổng hợp mới `parallel_quant` và dựng lại các mô phỏng liên quan. Các lệnh trên gồm cả bước dựng lại toàn bộ IP từ đầu. Các lệnh này phục vụ mô phỏng và định tuyến. Kết quả nạp riêng từng mạch lên PL được ghi ở mục 1. Chưa chạy toàn Tile với PS và DDR trên ZCU104.
