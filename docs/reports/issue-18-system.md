# Profiling encoder Gen 2.2 sau ba tối ưu P0

Ngày 28/12/2026, nhánh phần cứng `nguyen-ba-duc` tại `f6d45d0`, model `7400f1b9630764537bb9052fdecd59f617ce21b7`. Main 8-bit 4:2:0, All Intra, `encoder_intra_main.cfg`, `--mode=fast`. Các tỷ lệ CPU và chu kỳ XSim có mẫu số riêng.

**Nút thắt lớn nhất là khối thử TU trong tìm mode Intra.** Trên hai vùng RaceHorses, Intra–TQ một bộ mất gấp 2,65–2,80 lần PreAnalysis. Riêng Sign Data Hiding (SDH) đã chiếm 20–23% chu kỳ Intra–TQ. Với ảnh phẳng chỉ có 48 lượt thử, PreAnalysis lại mất nhiều thời gian nhất trong ba khối đo cùng ảnh.

Host vẫn quyết định ứng viên, phân hoạch CU/TU, cập nhật reference và đóng gói bitstream. Phép đo toàn frame là của encoder CPU. XSim phát lại trace từng khối có sẵn dữ liệu, chưa có top FPGA chạy liên tục từ DDR tới bitstream. Vì vậy không cộng thời gian các khối thành FPS hệ thống.

## Đường mã hóa trọn frame trên CPU

Đo 40 frame trên 6 cấu hình, 1.728 CTU, 2.073.173 lượt thử TU. Mỗi cấu hình dùng 8 frame đầu của RaceHorses 416×240 hoặc 4 frame đầu của RaceHorses 832×480, nguồn 30 fps. Hai tile chia đều theo cột CTU, mỗi tile một slice, tắt lọc qua biên tile. CPU chạy tuần tự.

| Clip, tile | QP | FPS Release | Stage 1 | RDOQ | PreAnalysis | TU/CTU TB | P95 | Max |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| 416×240, 1 | 22 | 9,52 | 94,57% | 35,15% | 11,73% | 1.285 | 1.556 | 1.579 |
| 416×240, 1 | 27 | 9,92 | 94,75% | 31,82% | 13,59% | 1.255 | 1.544 | 1.576 |
| 416×240, 1 | 32 | 13,17 | 94,85% | 27,82% | 16,06% | 1.203 | 1.525 | 1.560 |
| 416×240, 1 | 37 | 15,96 | 95,16% | 23,43% | 19,33% | 1.095 | 1.470 | 1.517 |
| 832×480, 1 | 32 | 3,45 | 95,16% | 25,64% | 17,53% | 1.189 | 1.520 | 1.579 |
| 832×480, 2 | 32 | 3,16 | 95,14% | 25,74% | 17,63% | 1.190 | 1.521 | 1.579 |

Stage 1 gồm cả RDOQ và PreAnalysis. P95 lấy vị trí làm tròn lên của 95% số CTU đã sắp xếp, gồm CTU biên. Ở 832×480 hai tile có 6 và 7 cột, xử lý 227.433 và 267.526 lượt TU. Tile nặng hơn cao hơn trung bình 8,1%. Chỉ đổi cấu hình tile trong model chưa tạo ra hai luồng phần cứng.

### Phân rã 416×240, QP 32

Trong 704,10 ms của `encodeFrame` ở bản có bộ đo, Stage 1 dùng 667,85 ms. Riêng `intraCodingTuBlock` gồm các hàm con chiếm 58,61% tổng thời gian. Bảng dưới đã trừ thời gian hàm con có đo để tránh cộng trùng.

| Công việc | % thời gian trong encodeFrame |
|---|---:|
| quantIntParallelRdoq, gồm quét ban đầu | 27,82 |
| PreAnalysis | 16,06 |
| Phần còn lại của intraCodingTuBlock, gồm prediction, residual và reconstruction | 15,61 |
| Forward ngoài RDOQ và inverse | 15,18 |
| Ước lượng bit tĩnh của cây, CU và chroma | 10,35 |
| Chọn mode sơ bộ | 3,27 |
| Điều phối Stage 1 và phần còn lại của tìm mode luma, chroma | 6,58 |
| Deblocking | 0,47 |
| Quyết định SAO và điều phối Stage 3 | 2,22 |
| encodeSingleCtu gồm CABAC cuối | 2,05 |
| Tái tạo SAO | 0,28 |
| Phần còn lại của encodeFrame | 0,13 |

Trong 269.423 lần vào hàm lượng tử, 203.286 lần qua ngưỡng hệ số khác 0 để tăng `RDOQ_calls`. 24,55% còn lại đã tốn chi phí chuẩn bị và quét. Tỷ lệ thoát sớm tăng từ 8,64% tại QP 22 lên 32,50% tại QP 37. Số lượt thử giảm chậm hơn số bin CABAC cuối, từ 1.285 xuống 1.095 lượt TU/CTU trong khi số bin giảm từ 6.885 xuống 1.381. Cần phân biệt chi phí tìm ứng viên với chi phí mã hóa phương án thắng.

Đo trên Core i7-14700K, GCC MinGW 13.2.0, CMake Ninja Release. FPS dùng trung vị ba lần chạy sau một lần làm nóng, gồm khởi động tiến trình và I/O. Tỷ lệ lấy từ một lần chạy riêng với bộ đếm và đồng hồ steady_clock trong bản sao model. Việc gắn đồng hồ ảnh hưởng hàm ngắn. Tổng các cột exclusive_ns bằng thời gian encodeFrame, trong khi inclusive_ns gồm hàm con. So sánh từng byte bitstream và ảnh giữa Release, bản bật bộ đếm và bản có đồng hồ, rồi giải mã HM 20.0 khớp cả 6/6.

[Thời gian](data/issue-18-system/runtime.csv) · [Hàm](data/issue-18-system/stages.csv) · [Bộ đếm](data/issue-18-system/workload.csv) · [Từng CTU](data/issue-18-system/ctu.csv)

## Đo RTL trên cùng đầu vào

XSim 2024.2, QP 32, ảnh 64×64 độc lập. Hai vùng cắt nguyên mẫu YUV420 từ frame đầu RaceHorses 416×240 ở (176,88) và (0,0) dùng biên của ảnh riêng. Khi mã hóa cả frame, CTU có thể dùng reference và trạng thái khác. Mẫu tổng hợp lấy đúng công thức của `cabac.py`. Ảnh phẳng có Y, Cb và Cr đều bằng 128.

| Ảnh | Lượt TU | PreAnalysis | Intra–TQ tuần tự | RDOQ RUN trong Intra–TQ | SDH trong RUN | CABAC cuối |
|---|---:|---:|---:|---:|---:|---:|
| Tổng hợp | 1.678 | 698.219 | 2.627.951 | 1.801.790 | 632.702 | 17.583 |
| Giữa RaceHorses | 1.507 | 721.478 | 2.020.861 | 1.224.377 | 465.263 | 7.667 |
| Góc RaceHorses | 1.493 | 715.766 | 1.896.616 | 1.113.196 | 381.244 | 7.009 |
| Phẳng | 48 | 126.599 | 109.856 | 20.640 | 0 | 249 |

Đơn vị chu kỳ, trừ cột số lượt. PreAnalysis đối chiếu 4.774 word/ảnh. Intra–TQ dùng Transform 4 làn, gồm reset, khoảng nghỉ và backpressure. Đã kiểm tra level, absSum, TLAST và pixel của 4.726/4.726 lượt TU trên bốn ảnh. Cả 4/4 replay Intra–TQ nối với CABAC qua host khớp bitstream và reconstruction với model, HM giải mã khớp.

### Phân rã RDOQ

| Cửa sổ hoạt động | Tổng hợp | Giữa RaceHorses | Góc RaceHorses |
|---|---:|---:|---:|
| Quét và xóa đầu ra | 95.142 | 91.551 | 91.257 |
| Xóa cờ nhóm | 7.084 | 6.255 | 5.623 |
| Lượng tử sơ bộ | 116.397 | 60.956 | 54.572 |
| Dự tính context | 169.278 | 83.152 | 75.076 |
| Chọn level | 227.501 | 118.682 | 106.305 |
| Ghi hệ số có dấu | 157.620 | 55.889 | 41.065 |
| **Sign Data Hiding** | **632.702** | **465.263** | **381.244** |
| RUN ngoài bảy cửa sổ | 396.066 | 342.629 | 358.054 |

Testbench đếm từ ap_start đến ap_done trong trạng thái RUN, giữ cờ khi ap_start hạ sớm và báo lỗi nếu các cửa sổ trùng nhau. Phần dư gồm cả tính toán và điều khiển chưa tách. Cột issue trong [số liệu theo cỡ](data/issue-18-system/sizes.csv) đếm trạng thái ISSUE của Transform thuận hoặc nghịch, chỉ phản ánh một phần hoạt động của Transform.

- Trên hai vùng thật, RUN chiếm 58,69–60,59% Intra–TQ. SDH chiếm 34,25–38,00% RUN, gấp 3,59–3,92 lần vòng chọn level. Báo cáo HLS của signBitHidingHdqInt cho thấy bốn vòng tìm phần tử cuối, đầu, tính tổng và thử sửa hệ số đều chưa pipeline.
- TU 16×16 chiếm 30,31–33,03% chu kỳ Intra–TQ trên hai vùng thật, cao nhất theo cỡ. Vùng giữa có 112 lượt 16×16 mất 667.409 chu kỳ, trong khi 1.027 lượt 4×4 mất 392.228 chu kỳ. Chỉ giảm số lượt TU nhỏ sẽ bỏ sót chi phí chính.
- Mẫu tổng hợp có 34.597 chu kỳ chặn level và 21.349 chu kỳ chặn reconstruction. Hai bộ đếm có thể trùng. Khi cả hai đầu ra luôn sẵn sàng, 1.678 lượt khớp từng byte và tổng giảm 54.778 chu kỳ xuống 2.573.173 (2,08%). RUN giữ nguyên. Kết quả này chỉ áp dụng cho mẫu chặn của testbench.
- Chạy lại [ba kiến trúc P0](data/issue-18-system/p0_cycles.csv) trên cùng mẫu tổng hợp cho 2.627.951 chu kỳ tuần tự, 2.402.946 với pipeline và 1.596.248 với hai bộ độc lập. Mức giảm tương ứng 8,56% và 39,26% so với tuần tự hiện tại. Cột reduction_pct trong CSV so với b698e94. Cả ba khớp hash và HM. Chưa đo hai bộ trên hai vùng thật.

[PreAnalysis](data/issue-18-system/pre.csv) · [Các cửa sổ RUN, backpressure và CABAC](data/issue-18-system/trace.csv)

### Lọc, DMA và CABAC

| Testbench | Phạm vi | Chu kỳ |
|---|---|---:|
| DBF | 156 đoạn, mỗi đoạn 4 hàng × 8 mẫu | 141–220, trung vị 168 |
| SAO | 24 ca 16×8 | 8.990–10.288 |
| SAO | 24 ca 32×32 | 10.830–21.136 |
| SAO | 24 ca 64×64 | 17.038–58.128 |
| AXI đọc | 61×64 byte, stride 73 | 4.898 |
| AXI ghi | Cùng hình học | 6.272 |
| AXI từ chối vượt dung lượng | Không phát giao dịch dữ liệu | 32 |
| CABAC frame 416×240 | 28 CTU, 75.115 bin | 163.489, TB 5.839/CTU |
| CABAC frame 832×480 | 104 CTU, 242.658 bin | 624.652, TB 6.006/CTU |

DBF và SAO tính từ start tới done. SAO đọc cả vùng đệm 66×66 mỗi lần gọi, kể cả khối nhỏ. Nếu gọi tuần tự một lần cho Y và hai lần cho Cb/Cr ở mức cao nhất đã đo, tổng là 100.400 chu kỳ. Đây là phép tính cho ba lời gọi, chưa gồm quyết định SAO, chia vùng và trao đổi biên. DMA tính cả ghi thanh ghi, polling và đọc trạng thái với mô hình AXI có chặn định kỳ. Chưa đo DDR thật, tranh chấp bus và chi phí trao đổi host.

CABAC dùng lệnh chốt từ frame đầu mỗi clip ở QP 32, một tile, seed 1, có khoảng nghỉ đầu vào và chặn đầu ra. Tính từ lệnh đầu được nhận đến byte cuối được nhận. Đã kiểm tra 156/156 đoạn DBF, 72/72 khối SAO, 3/3 ca AXI và 2/2 frame CABAC khớp model và HM sau replay. [Lọc và DMA](data/issue-18-system/io.csv) · [CABAC](data/issue-18-system/entropy.csv)

### Timing vật lý

Đọc lại các báo cáo Vivado 2024.2 đã định tuyến riêng từng top, xczu7ev-ffvc1156-2-e, 4 ns, delay I/O 0 ns. Không chạy lại định tuyến trong đợt profiling. Các báo cáo này có TNS bằng 0, không có clock thiếu hoặc endpoint nội bộ chưa ràng buộc.

| Top OOC | WNS (ns) | WHS nội bộ (ns) | WHS gồm I/O (ns) | THS (ns) | Endpoint lỗi hold |
|---|---:|---:|---:|---:|---:|
| intra_tq | +0,385 | +0,019 | −0,135 | −34,440 | 575 |
| tu_pipe | +0,251 | +0,020 | −0,135 | −29,409 | 515 |
| cabac_tile_top | +0,256 | +0,033 | −0,080 | −3,316 | 82 |

Đường setup chậm nhất của tu_pipe nằm ở Dequant, từ shift_q_reg[0] đến m_axis_tdata_reg[2], trễ dữ liệu 3,729 ns, gồm 1,930 ns logic và 1,799 ns routing. Hold xấu nhất bắt đầu ở price_data[1] của TQ và s_axis_tdata[12] của CABAC. Cần kiểm tra lại với RAM, thanh ghi biên và kết nối thật. Chưa có timing toàn tile, cặp hai bộ hoặc số FPS trên bo. [Tài nguyên và timing P0](issue-18-p0.md)

## Thứ tự xử lý

1. **Thử gộp các vòng quét SDH trong từng nhóm 16 hệ số.** Lấy vị trí đầu, cuối và parity trong một lượt, giữ nguyên quy tắc chọn khi bằng chi phí và kiểm tra lại mọi level, absSum, pixel, bitstream. Nếu giảm một nửa chu kỳ SDH và giữ nguyên phần khác thì Intra–TQ tuần tự có thể giảm khoảng 10,1–11,5% trên hai vùng thật. Đây là ước lượng.
2. **Đo số lượt TU có thể tránh trước khi tăng số bộ.** Phân loại theo mode, cỡ, skip và kết quả thắng. Thử cận dưới bảo toàn quyết định RDO trước với TU 16×16. Nếu dùng heuristic loại mode, cần phối hợp với nhánh model và đo BD-rate. PreAnalysis cũng cần giảm tải trên vùng phẳng.
3. **Đo khoảng nhận CTU của tile tích hợp.** Mục tiêu 3840×2160, 60 fps với hai nhân 250 MHz cân bằng tải cho phép khoảng 4.085 chu kỳ giữa hai CTU mỗi nhân (2.040 CTU/frame). Ngay cả CABAC trên hai frame nhỏ đã dùng trung bình 5.839–6.006 chu kỳ/CTU với mẫu chặn đã thử. Cần đo lại theo tải 4K thực, ghép RAM, reference, bộ điều phối và DMA, kiểm tra hold sau định tuyến. Độ trễ của một ảnh độc lập chưa cho biết khoảng nhận CTU trong pipeline.

## Tái lập

Thực hiện trong `hls/encoder` theo [README](../../hls/encoder/README.md). Giữ model sạch tại revision đã ghim. Chuẩn bị HLS Intra, parallel_quant, preanalysis, deblock, sao, transfer và các snapshot P0. Chạy `python host.py --trace` và `python rtl.py --paired --pipe` để tạo trace.exe và tq_parallel.sv. Đặt HEVC_HM trỏ tới TAppDecoderStatic 20.0. HEVC_RACE trỏ tới RaceHorses_416x240_30.yuv và file RaceHorses_832x480_30.yuv phải ở cùng thư mục.

```powershell
python system_cpu.py
python system_rtl.py
Remove-Item Env:HEVC_RACE
python profile_p0.py
```

Kết quả nằm trong `build/system/*.csv` và `build/p0_cycles.csv`. Có thể chạy riêng từng nhóm bằng `python system_rtl.py pre trace io entropy` với các tên cần đo. Nếu thay phiên bản Vitis hoặc nguồn RDOQ, đối chiếu lại tên vòng trong RTL sinh ra trước khi dùng bộ đếm. Bản gắn đồng hồ và testbench có bộ đo nằm trong thư mục build. Mã thuật toán, RTL thiết kế và XDC giữ nguyên.
