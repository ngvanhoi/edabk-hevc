# #18 · RDOQ, pipeline giữa TU và PreAnalysis

Ngày 28/12/2026. Đối chiếu [mốc b698e94](issue-18-tu.md) trên cùng Golden Model Gen 2.2 tại 7400f1b, chế độ fast, Main 8-bit 4:2:0, encoder_intra_main.cfg. Dùng Vitis HLS và Vivado 2024.2, xczu7ev-ffvc1156-2-e, chu kỳ mục tiêu 4 ns. Các phép đo Intra–TQ dùng Transform 4 làn.

## Kết quả XSim

Ảnh tổng hợp 64×64, QP 32, 1.678 lượt thử TU. Tổng gồm reset, thời gian nghỉ và chặn đầu ra. [CSV](data/issue-18-p0/cycles.csv) tách số chu kỳ theo cỡ TU của bản tuần tự.

| Cấu hình | Trước, chu kỳ | Sau, chu kỳ | Giảm |
|---|---:|---:|---:|
| Một bộ tuần tự | 2.950.531 | 2.627.951 | 10,93% |
| Một bộ có pipeline, so với một bộ tuần tự cũ | 2.950.531 | 2.402.946 | 18,56% |
| Hai bộ độc lập | 1.791.684 | 1.596.248 | 10,91% |

**RDOQ** dùng hai RAM cục bộ chứa 48 giá greaterOneBits và 12 giá levelAbsBits. Trong lúc Transform thuận chạy, adapter nạp 60 word từ cổng giá cũ. Với TU ngắn, nếu chưa đủ giá thì adapter đợi trước khi khởi động IP. Chỉ tách RAM cho II 3 vì vòng chọn mức còn ghi costSig nhiều lần. Tính hai mức thử trong thanh ghi rồi ghi mỗi chi phí một lần đưa II từ 6 xuống 2, độ sâu từ 19 xuống 15. Đây là II của vòng chọn mức trong nhóm hệ số. Thời gian RUN cộng dồn của RDOQ giảm từ 2.124.467 xuống 1.801.790 chu kỳ, vẫn chiếm 68,56% thời gian bộ tuần tự mới.

**Pipeline giữa TU** tiết kiệm thêm 225.005 chu kỳ (8,56%) so với bộ tuần tự đã tách RAM. Cả hai cấu hình xử lý cùng 340 cặp luma, 376 cặp Cb/Cr và 246 TU đơn theo thứ tự. Bản tuần tự xử lý từng TU riêng lẻ. Với pipeline, trong 94.196 chu kỳ tính residual hoặc Transform thuận của TU sau, RDOQ của TU trước đang chạy. Trong 92.798 chu kỳ, nạp hoặc chạy RDOQ của TU sau trùng với tính Transform nghịch hoặc trả pixel của TU trước. Hai bộ đếm chỉ tính các trạng thái này nên tổng không bằng toàn bộ số chu kỳ tiết kiệm.

**Hai bộ độc lập** cho số chu kỳ thấp nhất. Phép đo này dùng hai đường Intra–TQ song song, mỗi đường nhận một TU mỗi lần. Chưa kết hợp hai bản pipeline hoặc định tuyến cả cặp. Host vẫn chọn cặp đủ điều kiện dựa trên vòng tìm mode và nạp sẵn ảnh, biên, scan và bảng giá. Các số đo trên không bao gồm quyết định CU, cập nhật reference, DMA, lọc, CABAC và đóng NAL của cả tile.

## SATD và Gradient

Vòng tạo residual của SATD xử lý hai pixel mỗi lần ở II 1 nhờ hai bản sao biên góc. Gradient cập nhật histogram ở II 1 với 32 thanh ghi, chọn cực đại theo bốn nhóm và ưu tiên bin nhỏ nhất khi bằng điểm. Tối đa 4.096 mẫu, mỗi mẫu có độ lớn gradient tối đa 510. Tổng vừa 21 bit và giá trị sau làm trơn vừa 22 bit. Hai vòng tính tổng và độ lệch của đặc trưng biên cũng đạt II 1.

| CTU tổng hợp | Trước | Sau | Giảm |
|---|---:|---:|---:|
| 8×8, QP 0 | 24.274 | 22.276 | 8,23% |
| 16×24, QP 51 | 78.899 | 65.321 | 17,21% |
| 64×64 phẳng, QP 32 | 161.416 | 126.599 | 21,57% |
| 64×64 nhiễu, QP 32 | 954.490 | 719.396 | 24,63% |

Ước lượng HLS của PreAnalysis tăng từ 32.344 lên 42.904 LUT, từ 16.369 lên 20.879 FF và từ 19 lên 24 DSP. BRAM18 giảm từ 71 xuống 69. Đây là chi phí của việc tăng độ song song. [Số liệu HLS](data/issue-18-p0/hls.csv) gồm cả score và gradient là hai top đo riêng, có logic trùng với PreAnalysis.

## Timing và tài nguyên sau định tuyến

Vivado chạy riêng từng top ở chế độ out-of-context, clock 4 ns và delay I/O 0 ns. [CSV định tuyến](data/issue-18-p0/route.csv) dùng đơn vị BRAM36.

| Một bộ 4 làn | LUT | FF | BRAM36 | DSP | WNS nội bộ | WHS nội bộ | WHS gồm I/O |
|---|---:|---:|---:|---:|---:|---:|---:|
| b698e94 | 16.274 | 9.407 | 11,5 | 69 | +0,327 ns | +0,019 ns | −0,080 ns |
| Tuần tự mới | 16.720 | 9.609 | 11,5 | 81 | +0,385 ns | +0,019 ns | −0,135 ns |
| Pipeline mới | 16.976 | 9.881 | 11,5 | 81 | +0,251 ns | +0,020 ns | −0,135 ns |

Bản tuần tự đã định tuyến đủ 24.491 net và pipeline đủ 25.095 net. Không có lỗi đi dây. Hai bản mới đạt setup và hold giữa thanh ghi ở 250 MHz. Đường setup nội bộ chậm nhất đều ở Dequant. Hold gồm I/O còn vi phạm tại 575 và 515 endpoint tương ứng, đường xấu nhất bắt đầu từ price_data[1]. Các cổng OOC thiếu vị trí thực. Cần ghép RAM giá với thanh ghi ở biên, căn lại độ trễ đọc và chạy lại mô phỏng cùng định tuyến trước khi nghiệm thu timing toàn khối.

Đề xuất giữ pipeline làm phương án một bộ cho bước tích hợp. Chi phí tăng thêm 256 LUT và 272 FF so với bản tuần tự mới, cùng số DSP và BRAM. Nếu ưu tiên chu kỳ, cần đo tiếp hai bộ cùng RAM thật và bộ điều phối trước khi chọn cấu hình cho tile. Chưa đo FPS hoặc công suất trên bo.

## Kiểm chứng và tái lập

Chạy theo [README](../../hls/encoder/README.md) và [giao diện hai slot](../../hls/encoder/INTERFACE.md). Dùng HEVC_HM trỏ tới TAppDecoderStatic 20.0, để trống HEVC_RACE. Các phép thử đã thực hiện gồm

- C++ đối chiếu 491.505 tổ hợp Rice, 4.368 TU RDOQ, 2.975 điểm SATD và 208 bảng CTU, có QP 0–51. Host so sánh tám cấu hình với model và FFmpeg.
- XSim qua 624 TU lượng tử, 212.160 level trong 2.017.103 chu kỳ. PreAnalysis khớp đủ 4.774 word cho từng CTU trong bốn ca trên.
- Kiểm tra pipeline với 56 TU trộn cỡ, QP và DST, cố ý chặn dài kênh level và pixel. So sánh toàn bộ dữ liệu theo thứ tự phát lệnh, gồm absSum lưu riêng khi nhận level đầu của từng TU.
- Trên mỗi đường xử lý 1.678 TU, kiểm tra level, absSum, pixel và TLAST. CABAC phát lại 1.471 byte. So sánh SHA-256 Annex B và ảnh tái tạo với mốc trước, HM giải mã khớp 6.144 byte.
