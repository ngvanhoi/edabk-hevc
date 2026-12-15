# Issue 16 — Entropy và CABAC RTL

**Tổng số chu kỳ CABAC giảm 32,74%** trên bốn frame tổng hợp Gen 1 với seed 0. Cả 38.902 byte đầu ra và vị trí `tlast` đều khớp với C++. Kết quả này đo riêng CABAC. Tốc độ toàn nhân Tile còn phụ thuộc đường cấp dữ liệu, lựa chọn mode và các khối còn lại.

Xem thêm [kết quả 720p, kiểm tra sau route và kế hoạch tích hợp Tile](issue-16-17-zcu104.md) cho Gen 2.

## Thiết kế và ranh giới kiểm chứng

- [cabac_tile_top](../../rtl/cabac/cabac_tile_top.sv) nhận lệnh 64 bit chứa quyết định CTU theo thứ tự mã hóa. Producer duyệt cây CU/RQT, cấp depth lân cận, MPM, cờ và level raster. RTL chọn context, mã hóa SAO, split, partition, mode Intra, CBF, TransformSkip, vị trí cuối, nhóm hệ số, mức, dấu và phần dư Rice.
- [cabac_coeff](../../rtl/cabac/cabac_coeff.sv) dùng hai bank RAM để nạp TB kế tiếp trong lúc mã hóa TB hiện tại. Khi nạp từng level, RTL tra thứ tự quét từ bảng đảo của ROM dùng chung với RDOQ, ghi level kèm địa chỉ raster theo thứ tự quét và cập nhật vị trí khác 0 cuối cùng. Nhờ đó bỏ được lượt quét tìm vị trí cuối. FIFO 16 phần tử giữ thứ tự giữa cú pháp và các TB. Mỗi TB giữ một bank từ khi nhận header đến khi xử lý xong nhóm hệ số cuối.
- [cabac_bins](../../rtl/cabac/cabac_bins.sv) nạp lệnh tiếp theo ngay khi chuyển bin cuối của lệnh hiện tại sang thanh ghi đầu vào của lõi số học. Khi lõi bị chặn, bộ đếm và các bit chưa phát được giữ lại.
- [bac_core](../../rtl/cabac/bac_core.sv) khởi tạo 202 context cho I-slice theo QP, nhận bin thường, bypass và terminate. Đường phản hồi cập nhật xác suất, low và range trong một chu kỳ. Bộ mã hóa ưu tiên xác định số bit dịch để chuẩn hóa. FIFO lưu mô tả dãy byte chờ carry, sau đó phát byte theo thứ tự, có `tlast` kết thúc substream.
- [hevc_rbsp_escape](../../rtl/cabac/hevc_rbsp_escape.sv) chèn `0x03` và ghi `cabac_zero_word` theo số lượng do lớp NAL cấp. Đặt khối này sau bước ghép RBSP để giữ trạng thái chuỗi zero qua ranh giới header và substream, phù hợp với `NALWriter.cpp`. Lõi CABAC chỉ xuất byte CABAC đã căn chỉnh. Mô phỏng escape độc lập với kiểm tra ghép Annex-B bằng C++.

Xem [giao diện, cách chạy XSim và Vivado](../../fpga/README.md). Mã tham chiếu là C++17 Release từ tag `gen1-golden-model` tại `6090bab92b15ce2c1d4b2f956925bdcdd806c4bf`. Trình chạy tạo bản có ghi trace trong thư mục build và đối chiếu bitstream của bản này với bản gốc. Không thay đổi mã nguồn Golden Model trong repo.

## Sau tối ưu trên Verilator 5.020, Gen 1

Cùng bộ vector Gen 1 trước và sau thay đổi, `--mode=fast`, `encoder_intra_main.cfg`, Main 8-bit 4:2:0, 30 fps, `ConformanceWindowMode=1`. Mỗi ca dùng một frame do `make_yuv` trong [run.py](../../sim/rtl/run.py) tạo. Bản trước dùng một bộ nhớ TB, nạp và tìm hệ số cuối tuần tự, có một chu kỳ trống khi chuyển sang gói bypass tiếp theo.

[Testbench](../../sim/rtl/tb_cabac.sv) đo từ lúc nhận lệnh `INIT` đầu tiên tới lúc phía nhận lấy byte mang `tlast` cuối cùng, tính cả hai chu kỳ. Cột bin đếm các giao dịch CTX, EP và TRM tại lõi số học. Seed 0 cấp lệnh liên tục và luôn sẵn sàng nhận đầu ra.

| Frame | QP | Bin | Chu kỳ trước | Chu kỳ sau | Giảm |
|---|---:|---:|---:|---:|---:|
| 66×66 | 0 | 56.224 | 81.255 | 64.170 | 21,03% |
| 128×128 | 22 | 88.432 | 148.557 | 108.999 | 26,63% |
| 416×240 | 37 | 203.625 | 473.685 | 310.430 | 34,46% |
| 128×128 | 51 | 6.750 | 52.013 | 24.550 | 52,80% |
| **Tổng** | | **355.031** | **755.510** | **508.149** | **32,74%** |

Riêng 416×240 QP 37 có 28 CTU, trung bình 11.087 chu kỳ/CTU. Đếm theo opcode tại đầu vào `bac_core` được 129.308 CTX, 74.289 EP và 28 TRM. Chỉ riêng CTX đã cần 4.618 chu kỳ/CTU nếu xử lý tuần tự từng bin. Dù tăng tốc toàn bộ bypass, số này vẫn vượt cả ngân sách 2.500 chu kỳ/CTU lẫn mức 3.470 chu kỳ/CTU cho [4K60 hai nhân](../DESIGN_TARGETS.md) trên mẫu tổng hợp này. Đường vào cũng cần 140.880 lệnh level, tương đương 5.031 chu kỳ/CTU ở một level mỗi chu kỳ.

Bước tiếp theo nên đo phân bố bin và level trên clip thật, sau đó đánh giá đóng gói nhiều level mỗi lệnh cùng mã hóa nhiều bin/chu kỳ, kể cả xử lý phụ thuộc khi hai bin liên tiếp dùng cùng context. Thay đổi thứ tự xử lý nội bộ giữ nguyên dữ liệu mã hóa nên không làm đổi bitrate hay chất lượng ở cùng quyết định RDO.

| Seed | Byte khớp, QP 0–51 | Chuỗi bin liên tiếp dài nhất sau tối ưu | Chu kỳ toàn bộ 52 gói |
|---:|---:|---:|---:|
| 0 | 30.620 | 4.302 | 255.966 |
| 17 | 30.342 | 4.821 | 254.195 |
| 2026 | 30.566 | 4.434 | 255.984 |

Ở seed 0, bộ thử 52 gói trước tối ưu cần 275.670 chu kỳ, chuỗi dài nhất 204 bin. Testbench mới yêu cầu ít nhất 3.072 bin liền nhau cho bộ thử có 96 gói bypass 32 bit nối tiếp. Kiểm tra thêm tràn FIFO, đọc và ghi đồng thời vào cùng bank, cùng độ ổn định của byte và `tlast` khi chờ. Kết quả Verilator khớp từng byte cho cả 9 seed (`0 17 2026 1 23 99 561 2048 65535`), mỗi seed gồm 52 gói độc lập và bốn frame. Các seed khác 0 chặn ngẫu nhiên đầu ra và chèn khoảng nghỉ ở đầu vào khi chạy frame.

## Trước tối ưu trên XSim 2024.2 và Verilator 5.020, Gen 1

[Testbench CABAC](../../sim/rtl/tb_cabac.sv) kiểm từng byte và vị trí `tlast` với `OutputBitstream`. Mỗi seed chạy 52 QP từ 0 đến 51, bao phủ 202 context, SAO merge trái/trên, BO qua biên band 31, EO, bypass, unary, các ngưỡng Rice và dãy 383 byte chờ carry. [Testbench escape](../../sim/rtl/tb_escape.sv) kiểm 64 gói mỗi seed, gồm chuỗi `00 00 00..03`, zero cuối RBSP và 0 đến 4 từ padding. Hai seed có backpressure kiểm thêm tính ổn định dữ liệu trong lúc chờ.

| Seed | Backpressure | Byte CABAC khớp | Chuỗi bin liên tiếp dài nhất | Byte escape khớp |
|---:|---|---:|---:|---:|
| 0 | Không | 30.620 | 204 | 3.634 |
| 17 | Có | 30.342 | 204 | 3.206 |
| 2026 | Có | 30.566 | 204 | 3.241 |

Hai trình mô phỏng chạy cùng bộ testbench và cho cùng các số đo trong bảng. Cả hai cũng qua 12 lần thử với HM dưới đây. Số ca được tính theo cặp frame và seed, không cộng lặp giữa hai trình mô phỏng.

**II = 1 theo bin** khi lõi đã khởi tạo, có lệnh liên tiếp và FIFO còn chỗ. Một lệnh cú pháp có thể phát nhiều bin. Không suy ra thông lượng một lệnh CTU mỗi chu kỳ từ kết quả này.

### Kiểm tra qua decoder HM

Chạy `--mode=fast`, `encoder_intra_main.cfg`, Main 8-bit 4:2:0, 30 fps, `ConformanceWindowMode=1`. Mỗi ca dùng một frame tổng hợp xác định bởi `make_yuv` trong [run.py](../../sim/rtl/run.py). Mỗi seed gồm 40 CTU, 5.324 TB có CBF bằng 1 và 196.112 level. Trace của các frame chỉ chứa cú pháp mức CTU, hệ số và lệnh điều khiển INIT/TRM/FINISH. Trình chạy từ chối trace có bin tính sẵn.

| Frame | QP | Byte CABAC mỗi lần | Annex-B khớp | HM giải mã khớp |
|---|---:|---:|---:|---:|
| 66×66 | 0 | 6.039 | 3/3 | 3/3 |
| 128×128 | 22 | 9.890 | 3/3 | 3/3 |
| 416×240 | 37 | 22.241 | 3/3 | 3/3 |
| 128×128 | 51 | 732 | 3/3 | 3/3 |

[Hàm replay](../../sim/golden/cabac_replay.h) thay phần CABAC bằng byte từ XSim trước khi C++ đóng gói NAL. So toàn bộ Annex-B với `EncApp` gốc rồi giải mã bằng `TAppDecoderStatic` HM 20.0 (`ecca89f`) và so từng byte với ảnh tái tạo gốc. Quyết định mã hóa, level, header và đóng gói NAL trong phép thử frame vẫn do C++ cung cấp. Phần [TQ RTL](issue-17-transform-quant.md) được kiểm chứng riêng.

## Trước tối ưu trên Vivado 2024.2, ZCU104

OOC trên `xczu7ev-ffvc1156-2-e`, chu kỳ 4 ns, delay vào/ra 0 ns. Mỗi hàng là một lần place và route độc lập. WNS và WHS tính bằng ns, gồm cả đường qua cổng. Cột MHz ước tính giới hạn setup bằng `1000 / (4 − WNS)`. BRAM tính theo tile 36 Kb. Tất cả thiết kế dưới đây dùng 0 DSP và 0 URAM.

| Top | LUT | FF | BRAM | WNS | WHS | MHz ước tính |
|---|---:|---:|---:|---:|---:|---:|
| `bac_core` | 899 | 208 | 0,5 | +0,389 | −0,078 | 276,93 |
| `cabac_tile_top` | 3.514 | 880 | 0,5 | +0,040 | −0,080 | 252,53 |
| `hevc_rbsp_escape` | 103 | 39 | 0 | +2,464 | −0,049 | 651,04 |
| `cabac_timing_probe` | 3.490 | 936 | 0,5 | +0,060 | −0,080 | 253,81 |

Giữa các thanh ghi, `bac_core` có setup/hold +0,389/+0,017 ns và `cabac_tile_top` có +0,040/+0,044 ns. Lỗi hold lớn nhất của top xuất hiện từ cổng `s_axis_tdata[9]` tới `ctu/fields_reg[9]`. [Probe](../../fpga/zcu104/cabac_timing_probe.sv) thêm thanh ghi phát và thu quanh DUT để đo cả hai biên đồng bộ. Các đường thanh ghi đến thanh ghi của probe có setup/hold +0,060/+0,042 ns. Cổng kích thích bên ngoài probe vẫn dùng giả định delay 0 ns.

Cần kiểm tra lại clock và hai biên sau khi ghép với producer và consumer thực. Chưa xác nhận 300 MHz, timing toàn chip, chu kỳ/CTU của nhân Tile, nhiều Tile/WPP hay chạy trên board.

## Hồi quy C++ tại mốc cũ

Trên checkout `6a842fc`, CTest Release và Debug ASan/UBSan đều qua 2/2. `verify_hm_matrix.py` qua 234/234 ca hợp lệ, kèm 1 ca HM từ chối đúng dự kiến (`P3-EDGE-06`). Bộ standalone thiếu `RaceHorses_416x240.png`. Chạy riêng phần `screen_mixed` 128×128, 2 frame, QP 22/32/37 đạt 3/3. Chưa xác nhận 6/6 standalone. Không có manifest bộ clip chuẩn để chạy lại `quick_9f`, `screen_content_9f` và `full_90f`. Các kết quả này chỉ áp dụng cho bộ thử được mô tả ở trên.
