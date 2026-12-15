# CABAC và Transform–Quant trên ZCU104

Kết quả [#16](https://github.com/ngvanhoi/edabk-hevc/issues/16) và [#17](https://github.com/ngvanhoi/edabk-hevc/issues/17) trên nền `949fc9c`, phạm vi All-Intra Main 8-bit 4:2:0, không WPP, scaling list phẳng.

## Kết quả sau khi chuẩn hóa SystemVerilog

- **#16 CABAC** — Verilator đối chiếu tám ca phát lại với `gen2-all-intra-ip`, gồm FourPeople 720p. HM 20.0 giải mã khớp từng byte với ảnh tham chiếu trên cả ba seed 0, 17 và 2026.
- **#17 Transform/Quant** — Mỗi seed kiểm tra 1.352 ca biến đổi, 1.352 ca giải lượng tử, 884 ca RDOQ và 676 ca TQ trên dải QP 0–51. Ca 64×64 QP 32 phát lại cả TQ và CABAC. Dữ liệu hợp lệ và thời điểm bắt tay của hai khối khớp bản trước theo từng chu kỳ trong các bài thử đối chiếu.
- **ZCU104 BIST** — Vivado 2024.2 tổng hợp được 17.521 LUT, 5.723 FF, 48 DSP và 27,5 BRAM. XSim xác nhận mạch tự kiểm tra đạt sau tổng hợp. Cần chạy lại place-and-route và thử trên bo cho bản này.

Hai bitstream tự kiểm tra PL ở 200 và 250 MHz cùng số liệu sau route bên dưới thuộc bản trước khi chuẩn hóa. Hai khối nhận dữ liệu từ ROM trên PL. Phần chọn mode, xử lý khung hình và đóng gói NAL vẫn chạy bằng phần mềm trong bài kiểm tra encoder. Xem [hướng dẫn JTAG và LED](../../fpga/zcu104/README.md).

**Nút thắt lớn nhất là số TU ứng viên qua RDOQ.** Chỉ riêng TQ vẫn cần trung bình 655.479 chu kỳ/CTU trên frame FourPeople được đo. Mốc [HW-03](../DESIGN_TARGETS.md) là 2.500 chu kỳ/CTU. Tần số clock đạt mục tiêu trên một cấu hình thử chỉ xác nhận timing cho cấu hình đó.

## Kết quả so với RTL ban đầu

Các phép phát lại dưới đây dùng Verilator 5.020, seed 0, luôn cho phép nhận đầu ra. Đếm chu kỳ riêng từng khối với cùng dữ liệu trước và sau tối ưu. TQ cộng thời gian các TU từ cấu hình đến khi hai luồng đầu ra xong. CABAC tính từ lệnh INIT đầu đến byte kết thúc cuối, gồm cả chi phí khởi tạo. Không cộng hai cột thành độ trễ encoder.

| Tải | Khối | Trước | Sau | Giảm |
|---|---|---:|---:|---:|
| 4 ảnh tổng hợp Gen 1, QP 0, 22, 37, 51 | CABAC | 755.510 | 508.149 | 32,74% |
| 676 TU Gen 1, QP 0…51 | TQ | 4.994.833 | 3.050.086 | 38,94% |
| 1 CTU tổng hợp Gen 2, QP 32 | TQ | 3.245.711 | 1.849.670 | 43,01% |
| FourPeople 1280×720, QP 32 | TQ | 393.485.251 | 157.315.068 | **60,02%** |
| Cùng frame FourPeople | CABAC | 1.793.630 | 918.905 | **48,77%** |

- [CABAC](issue-16-cabac-rtl.md) dùng hai bank RAM để nạp và mã hóa song song, phát hiện vị trí cuối lúc nạp, ghép các gói bypass liên tiếp. Lõi số học đạt II 1 trong chuỗi liên tục dài nhất 4.302 bin trên vector QP 0…51. Chu kỳ cho cả CTU còn gồm nhận level, xử lý cú pháp và chờ dữ liệu. Bộ chèn 0x03 và cabac_zero_word xử lý RBSP sau ghép header để không bỏ sót biên substream.
- [TQ](issue-17-transform-quant.md) dùng 16 tích/chu kỳ trong pha tính biến đổi, bỏ qua đầu vào toàn 0, tái sử dụng giá bit theo QP và chia nhỏ đường tính chi phí. Thử DCT-II thuận và nghịch 4×4 đến 32×32, DST-VII luma 4×4, TransformSkip, RDOQ số nguyên và Dequant. Độ trễ và II theo kích thước xem bảng trong báo cáo khối. Đầu ra từng mức và mẫu giữ nguyên ở cùng quyết định mã hóa.

## Phát lại xuyên qua tìm kiếm mode

Dùng C++17 Release `gen2-all-intra-ip` tại `e6ea55c`, chế độ fast, frame đầu FourPeople, hai tile ngang, mỗi tile một slice, tắt lọc xuyên biên, TransformSkip và SAO. Đặt `HM_DECODER` trỏ đến HM 20.0 `ecca89f`. Dùng tệp YUV420p 8-bit từ [bộ đo chất lượng](issue-17-quality.md).

```bash
python3 sim/rtl/run.py --golden gen2-all-intra-ip --simulator verilator \
  --build build-joint --blocks cabac tq quant --seeds 0 --hm-decoder "$HM_DECODER" \
  --yuv-720p build-metrics/FourPeople_720p60_9f.yuv --joint-720p --profile-720p fast-2x1-no-sao
```

[Trình chạy](../../sim/rtl/run.py) xuất bản sao riêng của mã C++ tham chiếu, kiểm tra bản ghi trace không đổi bitstream. Chạy TQ RTL cho toàn bộ 196.748 TU ứng viên, 15.276.608 mẫu. Nạp lại level, tổng trị tuyệt đối trước giấu dấu và residual tái tạo từ RTL vào vòng chọn mode C++. Phát cú pháp đã quyết định qua CABAC RTL, ghép lại 24.425 byte payload vào encoder trước khi ghi kích thước substream. Cả 24.515 byte Annex-B và ảnh tái tạo khớp từng byte với bản gốc. HM giải mã đúng ảnh tái tạo. Phép phát lại đặt tham số 30 fps, chỉ dùng để kiểm tra dữ liệu. Các phép đo bitrate dùng FPS thực của clip.

| Dữ liệu trên 240 CTU | Tổng | Trung bình / CTU |
|---|---:|---:|
| TU ứng viên | 196.748 | 819,8 |
| Mẫu cấp vào TQ | 15.276.608 | 63.652,5 |
| Chu kỳ TQ | 157.315.068 | 655.479,5 |
| Lệnh chứa level cho CABAC | 767.520 | 3.198 |
| Bin CTX / bypass / terminate | 157.293 / 71.998 / 240 | 655,4 / 300,0 / 1 |
| Chu kỳ CABAC | 918.905 | 3.828,8 |

Riêng 16×16 và 32×32 dùng 111.791.975 chu kỳ, khoảng 71% tổng thời gian TQ. Ngay cả khi tính toán miễn phí, một cổng vào một mẫu/chu kỳ vẫn cần trung bình trên 25 lần ngân sách HW-03 chỉ để nạp dữ liệu. Các giá trị này là tải của một ảnh 720p và chưa cho biết phân vị xấu nhất ở 4K.

## Kiểm chứng

- Gen 1 tại `6090bab` với XSim 2024.2 trên 3 seed và Verilator trên 9 seed, gồm QP 0…51, chặn đầu ra, thử byte escape riêng và giải mã HM bốn ảnh/seed. Gen 2 bổ sung 64×64 phát lại TQ và CABAC, 512×256 với 2 tile chung slice, 514×258 với 4 slice độc lập, và FourPeople. Xem [cách tái lập](../../fpga/README.md).
- C++ tại `949fc9c` qua CTest 3/3 trên Release và Debug ASan/UBSan. Ma trận HM qua 234/234 ca hợp lệ và một ca HM từ chối đúng dự kiến. Thiếu RaceHorses PNG để chạy trọn bộ standalone. Không sửa thuật toán C++ trong cây nguồn.
- Top [tự kiểm tra trên PL](../../fpga/zcu104/README.md) chứa ROM riêng cho 17 TU, 2.144 mẫu, 6.619 lệnh CABAC và 1.426 byte tham chiếu ở QP 32. Chạy hai khối độc lập. Testbench kiểm cả MMCM, reset và LED. Verilator phát hiện đúng lỗi khi cố ý thay một byte CABAC hoặc một level TQ ở hai lần chạy riêng.
- **Lỗi tìm được nhờ mô phỏng sau route.** Bản đầu đạt timing nhưng quét TU 32×32 từ địa chỉ 0 thay vì 1023, và đường giá bit chỉ còn địa chỉ CBF. Sửa bằng cách chọn địa chỉ đọc scan_map tường minh, truy cập trực tiếp rates0 và rates1, bỏ hai hàm đọc RAM từ phạm vi ngoài. [Bước kiểm tra netlist](../../fpga/zcu104/verify_bist.tcl) yêu cầu thông báo thành công từ testbench, vì XSim có thể trả mã thoát 0 cả khi gặp $fatal.

## ZCU104 sau place và route trước khi chuẩn hóa SystemVerilog

Vivado 2024.2, part `xczu7ev-ffvc1156-2-e`, top `zcu104_bist`. Clock vào vi sai 300 MHz, MMCM và BUFG tạo một clock xử lý. Cả hai bản dùng cùng RTL và dữ liệu ROM. XSim báo đạt cho cả hai netlist chức năng sau route, sau đó Vivado tạo thành công hai bitstream. Các chân LED là đầu ra chỉ báo bất đồng bộ. Không có đường nội bộ thiếu ràng buộc và không có lỗi định tuyến.

| Clock PL | LUT | FF | DSP | BRAM 36 Kb | WNS setup | WHS hold | Đường đã route |
|---|---:|---:|---:|---:|---:|---:|---:|
| 200 MHz | 17.209 | 5.702 | 48 | 27,5 | +0,269 ns | +0,010 ns | 20.846/20.846 |
| 250 MHz | 17.354 | 5.721 | 48 | 27,5 | +0,045 ns | +0,010 ns | 20.864/20.864 |

Bản 250 MHz dùng khoảng 7,53% LUT, 1,24% FF, 2,78% DSP, 8,81% BRAM và không dùng URAM. Các tỷ lệ này bao gồm ROM và mạch kiểm tra, với hằng số được Vivado tối ưu theo dữ liệu kiểm thử. Không suy rộng sang một Tile có giao tiếp tự do. So với bản trung gian 250 MHz trước khi thu gọn bảng chi phí nhóm và đường tính Q8, số LUT giảm từ 20.736 xuống 17.354, FF từ 8.735 xuống 5.721, WNS tăng từ +0,002 lên +0,045 ns.

Biên thời gian còn nhỏ. Đường setup hạn chế xung 250 MHz đi từ `log2_n` đến bảng `last_y` của RDOQ. Nếu nâng xung, ưu tiên tách phép chọn context khỏi phép cộng prefix. DRC có 68 cảnh báo ở 250 MHz và 67 ở 200 MHz, thuộc nhóm pipeline DSP và ghép LUT A5/A6 (PDRC-132, PDRC-140). Không có lỗi DRC. Cần kiểm tra lại timing khi đổi cách đặt khối hoặc thêm AXI. Chưa xác nhận 300 MHz cho lõi.

### Đo riêng từng khối ở chu kỳ 4 ns

Vivado chạy OOC với delay cổng vào và ra 0 ns, theo [measure_core.tcl](../../fpga/zcu104/measure_core.tcl). WNS/WHS toàn khối gồm cả cổng. Cột nội bộ là setup/hold giữa thanh ghi. Tất cả slack tính bằng ns. Fmax chỉ là ước tính từ setup bằng `1000 / (4 − WNS)`, chưa quét tần số hoặc đo trên bo. Mỗi hàng được tổng hợp riêng, không cộng các hàng với nhau.

| Top | Bước | LUT | FF | DSP | BRAM | WNS/WHS | Nội bộ | Fmax ước tính |
|---|---|---:|---:|---:|---:|---:|---:|---:|
| `cabac_tile_top` | Route | 2.733 | 1.068 | 0 | 2 | +0,264/−0,079 | +0,264/+0,026 | 267,67 MHz |
| `hevc_transform` | Route | 2.781 | 588 | 16 | 2 | +0,376/−0,079 | +0,376/+0,048 | 275,94 MHz |
| `hevc_quant_rdoq` | Synth | 8.868 | 3.288 | 14 | 9,5 | +0,326/−0,135 | Chưa đo riêng | 272,18 MHz |
| `hevc_tq_top` | Route | 14.571 | 4.566 | 48 | 13,5 | +0,155/−0,080 | +0,155/+0,016 | 260,08 MHz |

**Các cổng OOC còn vi phạm hold** với mô hình delay 0 ns. Khi ghép bộ đệm phát và thu thật của Tile, cần kiểm tra lại cả hai biên. Hai top tự kiểm tra đã dùng clock và các thanh ghi phát, thu riêng. Mô phỏng chức năng sau route kiểm tra logic trong primitive, không gắn SDF. Dùng báo cáo static timing để kiểm tra trễ. Không có ZCU104 kết nối JTAG trong phiên này, chưa đo FPS, điện năng hoặc LED trên phần cứng.

## Tối ưu bitrate và hướng tích hợp

1. **Tách thay đổi chất lượng khỏi tối ưu RTL.** Tại cùng cấu hình, RTL cho cùng dữ liệu và không thay đổi bitrate. Với C++ ở `949fc9c`, [144 điểm đo](data/issue-17-quality.csv) cho thấy nên thử [cấu hình 2×1](../../fpga/zcu104/fast-2x1.cfg) kèm `--SAO=0` khi ưu tiên VMAF. Trên 4 clip × 90 frame, QP 22/27/32/37, so với hai tile độc lập bật TS và SAO, tắt cả hai cho BD-rate trung bình −6,03% theo VMAF, −0,01% theo SSIM, +0,78% theo PSNR-Y. Tại QP 32 cố định, bitrate giảm 0,815% và SSIM giảm 0,000135. Không đổi mặc định của encoder. Xem [phương pháp và giới hạn](issue-17-quality.md), đặc biệt ảnh hưởng bão hòa VMAF của Tractor. Cần thêm screen content và đối chiếu BD-Y với exact trước khi chốt cấu hình.
2. **Giảm tải trước TQ.** Với [#29](https://github.com/ngvanhoi/edabk-hevc/issues/29), so tìm kiếm phân cấp và gradient với đầy đủ 35 mode. Đo mẫu SATD, số TU và lượng mẫu thực vào RDOQ, trung bình, p95 và cực đại theo CTU cùng các đường bitrate–chất lượng. Chỉ chuyển thuật toán thắng sang RTL sau khi chốt Golden Model qua [#31](https://github.com/ngvanhoi/edabk-hevc/issues/31) và [#32](https://github.com/ngvanhoi/edabk-hevc/issues/32). Tách bước nạp, biến đổi, xử lý nhóm và xuất bằng các bộ đệm luân phiên. Tăng số mẫu/chu kỳ và đo lại xung đột RAM trước khi nhân lane.
3. **Đo đường vào CABAC.** Thử lệnh mang 2 hoặc 4 level liên tiếp thay cho một level, đo lại thời gian chờ giữa các TB và tỷ lệ đầy của FIFO. Tách số bin CTX và bypass để đánh giá xử lý nhiều bin/chu kỳ. Giữ kiểm tra carry, áp lực ngược và dữ liệu HM ở mỗi bước.
4. **Tích hợp theo thứ tự.** Hoàn tất hợp đồng dữ liệu và vector sáu khối theo [#15](https://github.com/ngvanhoi/edabk-hevc/issues/15). Sau bước tự kiểm tra JTAG, ghép một Tile với Intra, RDO, lưu phương án thắng, deblocking, SAO tùy cấu hình và NAL theo [#18](https://github.com/ngvanhoi/edabk-hevc/issues/18). Xác minh một nhân 1080p60 rồi mới nhân 2–4 Tile, nối DMA/PS và đo 4K theo [#19](https://github.com/ngvanhoi/edabk-hevc/issues/19). Đo thực từ mẫu đầu đến byte dữ liệu CTU đầu, tốc độ khung ổn định, phân bố tải tile, công suất và tài nguyên sau route.
