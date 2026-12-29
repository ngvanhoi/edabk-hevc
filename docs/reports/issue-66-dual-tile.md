# HEVC Gen 2.2 trên FPGA · Kết quả thử nghiệm ngày 29/12/2026

**Quyết định đề xuất** — Giữ bộ điều phối hai Intra–TQ và SAO dùng bộ đệm dòng làm mốc cho vòng tiếp theo. Ưu tiên giảm số lần thử biến đổi do tìm kiếm CU sinh ra, đồng thời ghép bộ nhớ để đo lại timing. Chưa bật bộ đệm CABAC theo mặc định. Chỉ nên giữ cách dùng lại SATD cho biên đồng nhất nếu phép đo nhiều khung cho thấy lợi ích ròng.

**Khoảng cách tới mục tiêu** — Với CTU 64×64, 3840×2160 cần 60×34 = 2.040 CTU mỗi khung. Giả sử hai nhân encoder cân tải, mỗi nhân chạy 250 MHz, ngân sách 60 hình/s là 500.000.000 / (2.040 × 60) ≈ **4.085 chu kỳ/CTU/nhân**. Hai bộ Intra–TQ trong thí nghiệm là hai bộ xử lý phép thử bên trong một nhân. Khoảng nhận hai CTU của riêng khối này còn **1.080.153 chu kỳ**, gấp 264,4 lần ngân sách. Chỉ có một khoảng đo, chưa đủ suy ra tốc độ ổn định hoặc FPS.

## Thiết lập và phạm vi

- [Golden Model Gen 2.2](https://github.com/ngvanhoi/edabk-hevc/tree/7400f1b9630764537bb9052fdecd59f617ce21b7) chạy Release, All-Intra Main 8-bit 4:2:0, `--mode=fast`, một tile, QP 32 trừ các kiểm thử ghi riêng. [Mã và giao diện](https://github.com/ngvanhoi/edabk-hevc/tree/6e9355f1b0ba434c36591cf51114f657bfbc300a/hls/encoder) · [14 bảng số liệu](https://github.com/ngvanhoi/edabk-hevc/tree/6e9355f1b0ba434c36591cf51114f657bfbc300a/docs/reports/data/issue-66-tile) · [Mốc cũ](https://github.com/ngvanhoi/edabk-hevc/tree/a73df4a9842079b8ef2a34a50520dcb7927db6c4/hls/encoder).
- XSim đo chu kỳ RTL. Vivado và Vitis HLS 2024.2, ZCU104 xczu7ev-ffvc1156-2-e, chu kỳ đặt 4 ns. Mỗi 1.000 chu kỳ tương đương 4 µs nếu chạy được 250 MHz. Các phép đo từng khối có phạm vi khác nhau và có thể chồng lấp. Không cộng chúng thành thời gian mã hóa một khung.
- Dữ liệu 64×64 gồm ảnh tổng hợp, ảnh phẳng giá trị 128, hai vùng cắt tại (176,88) và (0,0) từ khung đầu RaceHorses 416×240. Ảnh 128×64 ghép hai vùng theo từng mặt phẳng rồi mã hóa chung để có phụ thuộc thật qua biên CTU. Bài đo SATD còn có nhiễu seed 311 và cả khung 416×240.

```mermaid
flowchart LR
  Y[Ảnh gốc] --> P[PreAnalysis HLS]
  P -. bảng đối chiếu .-> H[Host quyết định CU và mode]
  H --> Q[Điều phối RTL và hai bank RAM]
  Q --> A[Intra và TQ 0]
  Q --> B[Intra và TQ 1]
  A --> R[Trả kết quả theo thứ tự]
  B --> R
  R -. replay .-> H
  H --> F[DBF rồi SAO]
  H --> C[CABAC RTL]
  C --> N[Host đóng gói NAL và so HM]
```

Sơ đồ mô tả ranh giới kiểm thử. Host còn chuẩn bị lệnh, dữ liệu tham chiếu và cờ độc lập. PreAnalysis, bộ lọc và CABAC có các phép đối chiếu riêng. Chưa có luồng RTL tự xử lý từ ảnh gốc đến NAL qua DDR.

## Điều phối Intra–TQ · #66

TU là khối biến đổi được thử trong lúc chọn cách mã hóa. Một CTU có thể phát sinh hàng nghìn lượt thử, kể cả những phương án cuối cùng bị loại. Cả hai cấu hình dưới đây dùng cùng RTL hai bank, RAM đọc đồng bộ một chu kỳ, mỗi bộ có bốn lane biến đổi. Cột tuần tự tắt tính toán chồng lấp nhưng vẫn cho nạp trước. Độ trễ tính từ bắt tay từ đầu vào đầu tiên đến mẫu đầu ra cuối cùng, kể cả hai đầu.

| Đầu vào | Lượt TU | Tuần tự | Hai bộ | Giảm chu kỳ | Hai bộ có chặn | Cùng bận khi không chặn |
|---|---:|---:|---:|---:|---:|---:|
| Tổng hợp | 1.678 | 2.230.741 | 1.385.394 | 37,90% | 1.521.523 | 59,42% |
| Giữa ảnh | 1.507 | 1.713.819 | 1.080.650 | 36,94% | 1.184.794 | 57,07% |
| Góc ảnh | 1.493 | 1.648.715 | 1.061.723 | 35,60% | 1.169.379 | 54,08% |
| Phẳng | 48 | 117.442 | 89.542 | 23,76% | 100.080 | 25,40% |
| Hai CTU liền nhau, tổng cả ảnh | 2.988 | 3.379.333 | 2.147.647 | 36,45% | 2.368.039 | 56,00% |

Trong ảnh hai CTU, từ đầu của CTU sau được nhận cách CTU trước 1.712.897 / 1.080.153 / 1.184.292 chu kỳ ở ba cấu hình. Khi chạy song song và đầu ra luôn sẵn sàng, bộ 0 bận 1.588.186 chu kỳ, bộ 1 bận 1.610.791, cùng bận 1.202.789. Cả hai vị trí đều có dữ liệu trong 2.124.627 chu kỳ. Nguồn chờ 1.976.639 chu kỳ vì bank chưa được trả. Bộ sau hoàn thành trước và đợi bộ đầu đang tính trong 67.656 chu kỳ. Các bộ đếm này có thể trùng nhau. Mỗi bank có cổng riêng, số chu kỳ chờ đầu vào không đo xung đột cổng RAM.

**Kiểm chứng** — Mỗi cấu hình qua 7.714 lượt TU và 440.608 mẫu. XSim kiểm tra level, tổng trị tuyệt đối, pixel tái tạo, thứ tự và TLAST. Dữ liệu ba cấu hình giống nhau. Mỗi ảnh được replay một lần với kết quả cuối, khớp bitstream và ảnh tái tạo của model, HM 20.0 giải mã khớp 5/5. Thử thêm reset giữa giao dịch, gói ngắn, thiếu bảng giá, chặn ngẫu nhiên và chặn dài tới 516 chu kỳ. [Chi tiết giao thức](https://github.com/ngvanhoi/edabk-hevc/blob/6e9355f1b0ba434c36591cf51114f657bfbc300a/hls/encoder/INTERFACE.md).

**Việc tiếp theo** — Đưa việc xác nhận độc lập và lập danh sách thử vào bộ điều khiển CU. Đề nghị #71 đếm số TU loại được bằng cận dưới chi phí trước khi chạy TQ. Chỉ cắt khi chứng minh không thể thắng và giữ nguyên quy tắc đồng điểm. Đối chiếu cây CU, mode, hệ số, ảnh và bitstream trên cùng tập ảnh. Đo lại khoảng nhận trên nhiều CTU liên tiếp.

## PreAnalysis và SATD · #67, #30

SATD đo độ sai khác sau biến đổi Hadamard. Khi cả hai bộ biên trên và trái trước và sau lọc đều bằng cùng một giá trị ở PU 64×64, bảy mode gốc dự đoán giống nhau. Ta tính SATD một lần rồi dùng lại sáu lần, vẫn giữ từng mode và thứ tự tính điểm. Phần giữa khối có thể thay đổi tùy ý.

| Ảnh | Chu kỳ trước | Chu kỳ sau | Khoảng hai lần khởi động trước → sau | Thay đổi thời gian |
|---|---:|---:|---:|---:|
| Tổng hợp | 698.219 | 699.252 | 698.220 → 699.253 | tăng 0,15% |
| Giữa | 721.478 | 722.511 | 721.479 → 722.512 | tăng 0,14% |
| Góc | 715.766 | 716.799 | 715.767 → 716.800 | tăng 0,14% |
| Phẳng | 126.599 | 97.407 | 126.600 → 97.408 | giảm 23,06% |

Đo khoảng khởi động bằng cách phát bốn CTU rồi lặp CTU đầu. Testbench phát yêu cầu kế tiếp sau khi thấy done và ready, cách một chu kỳ so với độ trễ ghi ở đây. Đây là khoảng cách với bộ điều khiển tuần tự đã thử. HLS chưa cho một II cố định ở đầu khối. Ước lượng HLS tăng 42.904 → 43.140 LUT và 20.879 → 21.025 FF, giữ 69 BRAM18 và 24 DSP. Cả hai báo 3,602 ns với bất định 1,08 ns. Chưa có kết quả định tuyến PreAnalysis mới.

Đã đối chiếu 4.774 từ/CTU ở hai bộ vector RTL, 312 bảng C++ với QP 0–51, tám cấu hình mã hóa host đến 1920×1080 gồm cả nhiều tile. Bitstream và ảnh tái tạo đều khớp. Phép đo sau đếm các giá trị SATD trong model gốc. “Tính muộn” là số phép phát sinh thêm khi tìm mode.

| Mẫu | Tính trước | Đã dùng | Bỏ phí | Tính muộn |
|---|---:|---:|---:|---:|
| Giữa ảnh | 2.387 | 2.275 | 112 | 361 |
| Góc ảnh | 2.387 | 2.359 | 28 | 314 |
| Phẳng | 7 | 7 | 0 | 0 |
| Nhiễu | 2.387 | 2.387 | 0 | 344 |
| RaceHorses, 18 CTU đủ cỡ | 42.322 | 39.445 | 2.877 | 5.491 |
| RaceHorses, 10 CTU thiếu biên | 14.091 | 12.754 | 1.337 | 1.755 |

Trên 28 CTU có 4.060 giá trị 4×4 và 154 giá trị 8×8 bị bỏ phí. Tính theo diện tích, 74.816 / 3.235.456 = **2,31%** số mẫu tính trước. Không có lần đọc lặp trong trace. Chỉ biết chính xác tập bỏ phí sau khi tìm xong. Tỷ lệ này không phải mức giảm thời gian có thể bảo đảm. Ưu tiên thử giảm số ứng viên trước Full RDO, giữ SATD làm mốc so sánh.

## Bộ lọc SAO · #68

Đã thay việc tải trọn vùng 66×66 bằng hai bộ đệm dòng và cửa sổ 3×3. RTL chặn yêu cầu đọc biên không được phép. Khi tắt lọc hoặc lọc theo dải giá trị, đường trực tiếp chỉ đọc mẫu cần ghi. DBF vẫn đi trước SAO.

| Kích thước | Số ca | Chu kỳ trước | Chu kỳ sau | Lần đọc sau | Lần ghi mỗi ca |
|---|---:|---:|---:|---:|---:|
| 2×2 | 60 | 8.730–8.776 | 12–25 | 4–16 | 4 |
| 17×9 | 60 | 9.042–10.592 | 161–218 | 153–209 | 153 |
| 32×32 | 48 | 10.830–21.136 | 1.032–1.165 | 1.024–1.156 | 1.024 |
| 63×61 | 60 | 16.526–55.080 | 3.851–4.104 | 3.843–4.095 | 3.843 |
| 64×64 | 24 | 17.038–58.128 | 4.104–4.365 | 4.096–4.356 | 4.096 |

Bản cũ phát 4.357 yêu cầu đọc mỗi ca, gồm một địa chỉ 4.356 vượt vùng 0–4.355. Tổng yêu cầu đọc giảm 1.097.964 → 394.184 (64,10%), số lần ghi giữ 387.456, tổng chu kỳ giảm 6.228.172 → 410.824 (93,40%). Bản mới qua 4.680 ca C++, 252 ca RTL, không còn đọc vượt vùng trong phép thử. Kiểm thử I/O riêng qua 156 đoạn DBF, 72 ca SAO và DMA.

Đo trực tiếp 24 nhóm Y 64×64, Cb và Cr 32×32 chạy nối tiếp. Chế độ tắt giảm 38.700 → 6.170 chu kỳ, lọc theo dải 100.402 → 6.170, lọc theo cạnh 100.402 → 6.697 (giảm 93,33%). Mốc 100.402 gồm cả chuyển tiếp, hơn hai chu kỳ so với cộng ba lần gọi riêng. Đường nối tiếp còn gấp 1,64 lần ngân sách ở chế độ theo cạnh. Cần đo khả năng chạy chồng lấp chroma với luma và tải RAM khi ghép DBF.

## CABAC và tự kiểm tra · #69, #74

Thêm một thanh ghi đệm ở mỗi đầu luồng. So khung đầu RaceHorses, cùng lệnh, ba cách phục vụ. Cột cuối chặn 512 chu kỳ trong mỗi 1.024 chu kỳ. Đơn vị trong ba cột giữa là tổng chu kỳ/khung trước → sau khi thêm đệm.

| Khung | Luôn sẵn sàng | Ngẫu nhiên seed 1 | Chặn dài | Chu kỳ/CTU sau, luôn sẵn sàng |
|---|---:|---:|---:|---:|
| 416×240, 28 CTU | 160.908 → 160.910 | 163.489 → 163.433 | 198.155 → 195.513 | 5.746,79 |
| 832×480, 104 CTU | 613.380 → 613.382 | 624.652 → 624.448 | 721.724 → 714.512 | 5.897,90 |

Cả 12 lần chạy đều khớp byte và TLAST. HM khớp bốn lần replay cuối theo kích thước và cấu hình. Luôn sẵn sàng đạt 0,4668 và 0,3956 bin/chu kỳ. Với bộ đệm, nhóm xử lý cú pháp và điều khiển chiếm 85.562 và 370.292 chu kỳ (53,2% và 60,4%). Bộ đệm giúp khi chặn dài nhưng tăng hai chu kỳ lúc thông thoáng. Giữ mặc định tắt, ưu tiên tách tiếp thời gian phát lệnh hệ số và chuyển trạng thái. Còn thiếu thử tải bin cao và tình huống carry có chủ đích.

BIST CABAC phát 4.829 lệnh từ ROM, so 475 byte và TLAST của vùng giữa ảnh, qua sau 7.558 chu kỳ. Đảo bit thấp của byte kỳ vọng thứ tám gây báo lỗi đúng chỉ số 7 tại chu kỳ 349. Đây là tự kiểm tra riêng CABAC trong mô phỏng. #74 vẫn cần ghép quyết định CU, bộ nhớ tham chiếu, lọc, đóng gói NAL và giao tiếp PS/DDR.

## Định tuyến và giới hạn timing · #70

Vivado chạy từng khối riêng (OOC), clock 4 ns, delay I/O 0 ns. WNS là dư thời gian setup xấu nhất, WHS là dư hold xấu nhất. Số âm là vi phạm. THS cộng độ hụt hold của các điểm lỗi. Mọi hàng có TNS = 0, URAM = 0. BRAM trong bảng tính theo ô 36 Kb.

| Khối | LUT | FF | BRAM | DSP | WNS (ns) | WHS (ns) | THS (ns) | Điểm lỗi hold |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| Hai Intra–TQ và RAM | 34.152 | 19.619 | 28 | 166 | +0,071 | −0,080 | −9,392 | 257 |
| SAO cũ | 1.197 | 1.213 | 3 | 0 | +1,232 | −0,135 | −10,870 | 141 |
| SAO mới | 866 | 895 | 0 | 4 | +0,828 | −0,080 | −12,408 | 282 |
| CABAC gốc | 2.743 | 1.068 | 2 | 0 | +0,256 | −0,080 | −3,316 | 82 |
| CABAC có đệm | 2.768 | 1.129 | 2 | 0 | +0,306 | −0,080 | −4,274 | 67 |
| BIST CABAC | 2.731 | 1.127 | 10 | 0 | +0,108 | −0,043 | −0,110 | 6 |

Cặp Intra–TQ có hold nội bộ +0,019 ns. Đường setup từ FSM của RDOQ tới CE của baseCost dùng 3,825 ns, trong đó dây nối chiếm 3,746 ns. Đường hold xấu nhất đi từ `s_axis_tdata[3]` đến `data_reg[3]/D`. CABAC có đệm có hold nội bộ +0,016 ns, đường ngoài xấu nhất từ `s_axis_tdata[27]` đến `buffered.in_q_reg[27]/D`. SAO mới vướng `type_r[24]`, BIST vướng `rst_n`. Giảm số điểm lỗi ở CABAC vẫn đi kèm THS xấu hơn.

Không có endpoint nội bộ thiếu ràng buộc trong sáu báo cáo. Vivado cảnh báo Route 35-198 về vị trí cổng OOC khi chưa ghép thiết kế. Cần ghép nguồn, đích và reset đồng bộ thật, đo lại setup và hold trong cùng thiết kế. **Chưa xác nhận 250 MHz trên bo, chưa tạo hay nạp bitstream FPGA.**

## Cách chạy lại

Trong `hls/encoder`, dùng Golden Model đúng commit ở trên, môi trường Vivado/Vitis 2024.2, g++, CMake, Ninja, Python, biến HEVC_RACE trỏ tới RaceHorses 416×240 cạnh bản 832×480 và HEVC_HM trỏ tới decoder HM 20.0. Để so trước/sau, lưu thư mục syn/verilog của preanalysis và sao từ mốc cũ ở hai thư mục riêng. Các lệnh dưới dùng PowerShell sau khi đã tổng hợp Intra và parallel_quant, chạy `python rtl.py` để tạo nguồn TQ và ROM.

```powershell
python verify.py
python host.py --trace
foreach ($top in 'preanalysis','sao') {
    $env:HEVC_TOP=$top
    vitis_hls -f run.tcl
}
python pre_rtl.py
python system_rtl.py pre io entropy cabac_profile cabac_buffered
python pre_interval.py build/pre_baseline_67/hls_ctu/solution/syn/verilog
python satd_usage.py
python sao_profile.py --legacy build/sao_old/verilog
python sao_profile.py
python tu_tile.py --jobs 5
python cabac_bist.py
vivado -mode batch -source tu.tcl -tclargs dual route
vivado -mode batch -source partition_bist.tcl -tclargs cabac
```

Chạy `sao_route.tcl` từ hai thư mục kết quả riêng, truyền đường dẫn Verilog cũ qua `-tclargs` cho bản cũ và bỏ đối số cho bản mới. Dùng `fpga/zcu104/measure_core.tcl` với EDABK_CORE_PORT_TIMING=1, đối số `cabac_tile_top 4.0`, thêm `buffered` khi bật đệm. Dữ liệu gồm các bộ đếm trước và sau, tách riêng ước lượng HLS trong pre_hls.csv và số đo sau định tuyến trong route.csv.
