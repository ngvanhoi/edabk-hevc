# Issue 17 — Transform, FixedPointQuant và Dequant RTL

**Một lane TQ giảm 43,01% số chu kỳ** khi phát lại các TU của một CTU tổng hợp 64×64 ở QP 32 theo `gen2-all-intra-ip`. Kết quả khớp từng level, tổng trị tuyệt đối và mẫu residual tái tạo. Lane hiện xử lý tuần tự từng TU và còn vượt xa ngân sách 2.500 chu kỳ/CTU.

Xem [báo cáo ZCU104](issue-16-17-zcu104.md) để biết số liệu sau tối ưu 16 tích mỗi chu kỳ, kiểm tra netlist và tải của một frame 720p. Số liệu Vivado ở cuối báo cáo này chỉ phản ánh phiên bản cũ.

## Kiến trúc

[hevc_tq_top](../../rtl/transform/hevc_tq_top.sv) xử lý một TU vuông mỗi lần, Main 8-bit 4:2:0, scaling list phẳng. Hai nhánh ra có thể bị chặn độc lập. Xem [giao diện và lệnh kiểm thử](../../fpga/README.md).

- [Transform](../../rtl/transform/hevc_transform.sv) tính DCT-II thuận và nghịch cho N bằng 4, 8, 16 và 32. DST-VII chỉ dùng cho luma 4×4. TransformSkip có tùy chọn đảo thứ tự mẫu. Mỗi lượt tích lũy và làm tròn có dấu 32 bit rồi giới hạn kết quả ở 16 bit.
- [RDOQ](../../rtl/transform/hevc_quant_rdoq.sv) theo `quantIntRdoq` trong `FixedPointQuant.cpp`. FSM quét nhóm hệ số, chọn level, loại nhóm, tìm vị trí cuối và điều chỉnh dấu. Chi phí tích lũy dùng số nguyên 64 bit. Bên gọi tính QP hiệu dụng. Giá bit Q15 lấy từ trạng thái khởi tạo của I-slice và độc lập với trạng thái CABAC khi mã hóa.
- [Dequant](../../rtl/transform/hevc_dequant.sv) nhân và dịch theo QP hiệu dụng, làm tròn, bão hòa về miền có dấu 16 bit rồi cấp cho biến đổi nghịch. Lưu tích cùng số bit dịch cho phép nhận liên tiếp các TU khác QP.

### Các thay đổi ảnh hưởng tới thông lượng

1. Transform dùng chung bốn mẫu cho bốn đầu ra, tính 16 tích mỗi chu kỳ trong pha ISSUE. ROM trọng số sinh khi biên dịch RTL. Chọn bank RAM bằng XOR hai bit thấp của hàng và cột để đọc bốn mẫu cùng hàng và ghi bốn kết quả chuyển vị cùng cột mà không xung đột. Sau mỗi lượt, đợi sáu chu kỳ để ghi xong kết quả cuối rồi mới đổi vai trò hai bộ nhớ. Với TU đầu vào toàn 0, bỏ qua cả hai lượt.
2. RDOQ giữ lại bảng giá khi QP slice không đổi, tiết kiệm 205 chu kỳ. Nếu cả kích thước và loại kênh (Y hoặc chroma) cũng giữ nguyên, tái sử dụng bảng vị trí cuối, tiết kiệm thêm 2 × log₂N chu kỳ. QP hiệu dụng và các tham số lượng tử hóa vẫn được nạp mới cho từng TU.
3. Khi nạp hệ số, RDOQ kiểm tra `abs(coeff) × qScale >= halfStep`. Nếu không có mẫu nào đạt ngưỡng, xuất toàn 0 ngay sau khi xử lý xong tích cuối. Nếu có, tìm vị trí cuối theo thứ tự quét ngược với tốc độ một vị trí mỗi chu kỳ. Phần chọn level và cập nhật context cần 7 chu kỳ ở vị trí dưới ngưỡng và 10 chu kỳ ở vị trí còn lại, trước đây đều là 11. Ba phép so sánh chi phí được tính song song theo thứ tự ưu tiên khi bằng nhau của C++ (0, max, max−1).
4. Khôi phục dấu và thu thập thống kê từng nhóm trong cùng lượt. Khi tìm ứng viên giấu dấu, đưa một vị trí vào mỗi chu kỳ theo thứ tự quét ngược. Khi chi phí bằng nhau, giữ ứng viên gặp trước giống C++.
5. Dùng chỉ số 6 bit cho tối đa 64 nhóm và chia chi phí giữ hoặc loại nhóm qua các trạng thái sẵn có. Đọc bảng quét bằng một địa chỉ tường minh mỗi chu kỳ và truy cập trực tiếp từng bảng giá Q15. Việc sửa đường đọc bộ nhớ giữ nguyên số chu kỳ và khắc phục sai lệch giữa RTL và mạch sau tổng hợp.
6. Ghép bit tọa độ X/Y để tính chỉ số nhóm, giữ cờ nhóm theo cả thứ tự quét và raster. Đọc trước địa chỉ khi xóa nhóm. Mỗi nhóm có nhiều nhất một chi phí báo hiệu với giá bin tối đa 245.691 và hệ số lambda tối đa 5.977. Sau làm tròn Q15, chi phí này không quá 44.815 nên lưu bằng 16 bit không dấu, rồi mở rộng trước khi trừ khỏi tổng 64 bit. Mọi nhóm được ghi trước khi đọc, không cần xóa toàn bộ bảng khi bắt đầu TU.
7. Chia sẻ một phép dịch hệ số đã nhân và giới hạn về Q8 để tính sai lệch ở level 0 và ứng viên lớn nhất. Với tích không âm và QBits từ 16 đến 27, lấy phần nguyên Q8 cộng bit 7 cho cùng kết quả như cộng nửa bước rồi dịch. Tổng trị tuyệt đối vẫn tính trước bước giấu dấu.

## Mô phỏng theo `gen1-golden-model`

Golden Model C++17 Release ở commit `6090bab92b15ce2c1d4b2f956925bdcdd806c4bf`. [Bộ tạo vector](../../sim/golden/gen_vectors.cpp) gọi trực tiếp các hàm trong `Transform.cpp`, `FixedPointQuant.cpp` và `Quant.cpp`. Kiểm thử trên XSim 2024.2 và Verilator 5.020 với seed 0, 17 và 2026. Mỗi seed quét QP 0 đến 51 và cả bốn kích thước. Hai seed sau có backpressure. Bộ thử TU độc lập dùng mẫu tổng hợp.

| Phép so sánh | TU mỗi seed | Số vị trí mỗi seed | Kết quả 3 seed |
|---|---:|---:|---|
| Transform thuận và nghịch | 1.352 | 425.984 | Khớp |
| RDOQ, gồm cả tổng trị tuyệt đối trước SDH | 884 | 283.712 | Khớp |
| Dequant | 1.352 | 425.984 | Khớp |
| Dequant liên tiếp 4×4, đổi QP theo thứ tự 0, 51, 1, 50, … | 52 | 832 | Khớp |
| Chuỗi TQ, kiểm cả level và residual tái tạo | 676 | 212.992 mỗi đầu ra | Khớp |

Hai trình mô phỏng báo cùng số chu kỳ TQ trên cả ba seed. Chạy bổ sung sáu seed trên Verilator cũng khớp, gồm 4.056 TU qua cả chuỗi TQ và 5.304 TU qua RDOQ độc lập. Có thể lặp lại từ gốc repo bằng lệnh sau.

```bash
python3 sim/rtl/run.py --simulator verilator --blocks transform quant tq --seeds 1 23 99 561 2048 65535
```

Mẫu thử gồm khối toàn 0, xung −255, sọc xen kẽ ±255 và dữ liệu giả ngẫu nhiên. Các ca thử thay đổi thành phần Y/Cb/Cr, offset chroma từ −3 đến +3, scan chéo/ngang/dọc, CBF và SDH. Mỗi seed có thêm 208 TU cho RDOQ với hệ số thưa và giá trị đầu/cuối ±1.000.000. Dequant được thử thêm ở −32768, 32767 và ±1. Đây là bộ thử có chọn lọc, chưa vét cạn mọi tổ hợp.

## Latency và initiation interval (II)

Đo bằng Verilator với seed 0, không chặn đầu ra. Đơn vị là chu kỳ clock. Với Transform, latency tính từ mẫu vào cuối tới mẫu ra đầu của TU khác 0. Khoảng cấu hình lớn nhất gồm một chu kỳ nghỉ của testbench. Với TQ, tính từ giao dịch cấu hình đến level đầu hoặc đến khi cả hai luồng hoàn tất và có thể nhận TU kế. Các cột TQ dùng tất cả các TU DCT-II kể cả TU toàn 0. Bản trước là RTL cục bộ dùng bốn tích mỗi chu kỳ và khởi tạo lại giá bit cho từng TU. Hai bản dùng cùng vector và [testbench TQ](../../sim/rtl/tb_tq.sv).

| N | Latency Transform | Khoảng cấu hình Transform lớn nhất | Latency level TQ lớn nhất | II TQ trước, min–max | II TQ sau, min–max |
|---:|---:|---:|---:|---:|---:|
| 4 | 22 | 55 | 448 | 336–544 | 265–503 |
| 8 | 78 | 207 | 1.276 | 920–1.992 | 265–1.483 |
| 16 | 526 | 1.039 | 4.985 | 5.656–9.712 | 1.033–6.024 |
| 32 | 4.110 | 6.159 | 22.261 | 38.936–55.626 | 4.105–28.420 |

Tổng cộng 676 TU, gồm cả DST và TransformSkip, giảm từ 4.994.833 xuống 3.050.086 chu kỳ (−38,94%). Trong bộ thử này, mỗi DCT-II 4×4 mở đầu một QP mới nên luôn tính cả khởi tạo bảng giá. Khi xử lý nhiều TU liên tiếp cùng QP, chi phí khởi tạo chỉ xuất hiện một lần.

[Testbench Transform](../../sim/rtl/tb_transform.sv) kiểm latency N³/8 + 14 chu kỳ với DCT-II và DST-VII khác 0, 2 chu kỳ với TransformSkip hay đầu vào toàn 0. Transform nhận một mẫu mỗi chu kỳ trong LOAD và xuất một mẫu mỗi chu kỳ trong SEND. [Testbench RDOQ](../../sim/rtl/tb_quant.sv) kiểm thời gian khởi tạo theo QP, kênh và kích thước, cùng độ trễ 4 chu kỳ từ mẫu vào cuối đến level đầu với TU toàn 0. RDOQ độc lập có latency lớn nhất 19.475 chu kỳ từ cấu hình tới level đầu và cần 40–20.499 chu kỳ/TU. Trong SEND, RDOQ xuất một level mỗi chu kỳ. Dequant có latency 2 và II 1 theo level.

## Phát lại một CTU theo `gen2-all-intra-ip`

Dùng C++17 Release tại `e6ea55cbfdc566920031f24dca3aa0437b5fcdb9`, `--mode=fast`, `encoder_intra_main.cfg`, Main 8-bit 4:2:0, QP 32, một frame 64×64 do `make_yuv` trong [run.py](../../sim/rtl/run.py) tạo. [TuTrace](../../sim/golden/tq_trace.h) ghi các đầu vào và kết quả tham chiếu cho mọi ứng viên, gồm cả phương án RDO loại bỏ. Phát lại trên Verilator seed 0 không chặn đầu ra.

| Kích thước | DCT-II | DST-VII | TransformSkip | Số mẫu | Chu kỳ TQ sau tối ưu |
|---:|---:|---:|---:|---:|---:|
| 4×4 | 512 | 512 | 700 | 27.584 | 489.933 |
| 8×8 | 352 | 0 | 0 | 22.528 | 403.915 |
| 16×16 | 112 | 0 | 0 | 28.672 | 577.418 |
| 32×32 | 16 | 0 | 0 | 16.384 | 378.404 |
| **Tổng** | **992** | **512** | **700** | **95.168** | **1.849.670** |

Trên cùng 2.204 TU, tổng thời gian xử lý riêng của một lane TQ giảm từ 3.245.711 xuống 1.849.670 chu kỳ. Hai bản trả về cùng kết quả từng mẫu. Tổng này loại trừ thời gian nghỉ giữa các giao dịch của testbench và chưa bao gồm chọn mode, lọc, CABAC hay DMA. Các khối 4×4 chiếm 78,2% số TU và 26,5% số chu kỳ. Hai cỡ 16×16 và 32×32 chiếm 51,7% số chu kỳ. Đây là tải của một CTU tổng hợp, chưa đo thông lượng nhân Tile.

**Giới hạn giao tiếp.** Riêng 95.168 mẫu đầu vào đã cần trung bình 38,07 mẫu/chu kỳ để đạt [HW-03](../DESIGN_TARGETS.md) ở 2.500 chu kỳ/CTU. Bốn lane với giao diện một mẫu mỗi chu kỳ mỗi lane vẫn cần ít nhất 23.792 chu kỳ chỉ để nạp dữ liệu. Cần đo lại phân bố trên clip thật, giảm số ứng viên từ Golden Model và xem xét giao diện nhiều mẫu, chồng lấp xử lý các TU và song song hóa RDOQ. Cần đo thay đổi bitrate, SSIM và VMAF nếu thay đổi tập ứng viên.

## Số đo lịch sử trước tối ưu trên Vivado 2024.2

Các số đo dưới đây thuộc phiên bản trước khi tăng từ bốn lên 16 tích mỗi chu kỳ. Phiên bản đó chưa kiểm tra netlist chức năng. Do đã phát hiện rủi ro ánh xạ sai đường đọc bộ nhớ RDOQ, không dùng kết quả này để xác nhận thiết kế hiện tại hoặc lựa chọn bitstream.

Thiết bị `xczu7ev-ffvc1156-2-e`, OOC ở 4 ns, delay vào/ra 0 ns. Mỗi hàng là một lần chạy riêng. WNS và WHS tính bằng ns, gồm cả đường qua cổng. Cột MHz ước tính giới hạn setup bằng `1000 / (4 − WNS)`, chưa tính điều kiện hold hoặc phân phối clock trên board. BRAM tính theo tile 36 Kb. URAM đều bằng 0.

| Top | Bước | LUT | FF | DSP | BRAM | WNS | WHS | MHz ước tính |
|---|---|---:|---:|---:|---:|---:|---:|---:|
| `hevc_transform` | Sau route | 1.635 | 250 | 4 | 2 | +0,346 | −0,079 | 273,67 |
| `hevc_quant_rdoq` | Sau synth | 11.404 | 5.646 | 17 | 9,5 | +0,539 | −0,135 | 288,93 |
| `hevc_dequant` | Sau route | 364 | 25 | 2 | 0 | +0,383 | −0,076 | 276,47 |
| `hevc_tq_top` | Sau route | 15.380 | 6.193 | 27 | 13,5 | +0,030 | −0,080 | 251,89 |

**Giữa các thanh ghi, TQ đạt 250 MHz sau route** với setup +0,030 ns và hold +0,019 ns. Đường setup xấu nhất đi từ `quant/trial_max_reg[16]` tới `quant/current_rate_reg[18]`. So với bản đầu cùng điều kiện OOC, WNS cải thiện từ −1,984 ns lên +0,030 ns. TQ giảm từ 61 xuống 27 DSP, 16.548 xuống 15.380 LUT và 14,5 xuống 13,5 BRAM. Số FF tăng từ 5.710 lên 6.193 do thêm thanh ghi đường ống.

**Chưa đạt hold trên toàn bộ cổng OOC.** Với giả định delay 0 ns, Vivado báo 212 điểm cuối vi phạm hold, xấu nhất −0,080 ns từ `cfg_log2_size[2]` tới `forward_path/last_address_reg[6]`. Cổng OOC chưa gắn vị trí vật lý của thiết kế tích hợp. Cần đo lại với clock và các khối phát, thu thực tế. Chưa chạy board, Main10 hoặc luồng encoder RTL hoàn chỉnh.

Xem thêm [báo cáo CABAC và hồi quy phần mềm](issue-16-cabac-rtl.md).
