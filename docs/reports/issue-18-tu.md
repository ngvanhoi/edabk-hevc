# #18 · Độ rộng Transform và thử hai TU đồng thời

Ngày 27/12/2026. Dùng [Gen 2.2 tại 7400f1b](https://github.com/ngvanhoi/edabk-hevc/tree/7400f1b9630764537bb9052fdecd59f617ce21b7), Main 8-bit 4:2:0, fast, encoder_intra_main.cfg. Vitis HLS và Vivado 2024.2, xczu7ev-ffvc1156-2-e, clock mục tiêu 4 ns. [Mốc cũ 81e5e45](issue-18-fast.md) dùng cùng ảnh tổng hợp 64×64, một CTU ở QP 32.

## Phân tích chu kỳ

Một bộ Intra–TQ gồm Intra Prediction, Transform, RDOQ, Dequant, Inverse Transform và Reconstruction. Độ rộng 4 hoặc 8 dùng cho hai phép biến đổi trong mỗi bộ. Mỗi luồng AXI vẫn truyền tối đa một mẫu mỗi chu kỳ. Hai bộ có vùng lưu và cổng đọc độc lập.

| Số bộ | Làn Transform | Chu kỳ XSim cho 1.678 lượt | Giảm so với mốc cũ | Quy đổi ở 250 MHz |
|---|---|---:|---:|---:|
| 1, mốc cũ | 4 | 4.852.256 | — | 19,41 ms |
| 1 | 4 | 2.950.531 | 39,19% | 11,80 ms |
| 1 | 8 | 2.732.419 | 43,69% | 10,93 ms |
| 2 | 4 | 1.791.684 | 63,08% | 7,17 ms |
| 2 | 8 | 1.655.009 | 65,89% | 6,62 ms |

[CSV kết quả](data/issue-18-tu/cycles.csv) tách chu kỳ hoạt động theo cỡ TU khi chạy một bộ. Tổng toàn bài gồm reset, khoảng nghỉ và thời gian bị chặn đầu ra. Khi chạy hai bộ, các TU có thể chồng thời gian nên chỉ báo tổng. Không dùng thời gian quy đổi để suy ra FPS của encoder.

**RDOQ** giảm 1.901.725 chu kỳ khi giữ nguyên độ rộng Transform. Bản HLS so sánh 14 ngưỡng song song để tính độ dài phần mở rộng Rice cho Main. Hai ứng viên mức cực đại và mức ngay dưới được tính trong cùng vòng đã unroll. Duy trì thứ tự so sánh nghiêm ngặt để phân xử khi bằng giá. Vitis báo II 6 và độ sâu 19 chu kỳ cho vòng chọn mức, dùng RAM bảng giá một cổng. Ước lượng riêng parallel_quant là 19.026 LUT, 10.614 FF, 15 BRAM18, 26 DSP và 2,892 ns.

**Transform** dùng 4×4 hoặc 8×8 phép nhân mỗi bước. Chia RAM theo XOR giữa các bit thấp của hàng và cột cho phép ghi chuyển vị cùng nhịp. Ở 4×4, bản rộng đặt bốn mẫu thừa bằng 0. [Kiểm tra DCT thuận](data/issue-18-tu/transform.csv) với đầu ra luôn sẵn sàng cho kết quả sau.

| Cạnh TU | Chu kỳ từ mẫu vào cuối tới mẫu ra đầu, 4 làn | 8 làn | Số lượt trong CTU | Chu kỳ cả đường TU, 4 làn → 8 làn |
|---|---:|---:|---:|---:|
| 4 | 22 | 22 | 1.198 | 693.890 → 693.851 |
| 8 | 78 | 30 | 352 | 722.623 → 688.831 |
| 16 | 526 | 142 | 112 | 956.283 → 870.299 |
| 32 | 4.110 | 1.038 | 16 | 576.052 → 477.755 |

Mức giảm 7,39% khi tăng độ rộng đến từ các TU lớn. Chênh lệch nhỏ ở 4×4 do thời điểm gặp backpressure. Trong 2.732.419 chu kỳ của bản 8 làn, RDOQ ở trạng thái RUN trong 2.124.467 chu kỳ (77,75%). Hai Transform ở trạng thái ISSUE trong 88.752 chu kỳ (3,25%). Các số đếm này loại thời gian nạp, xả và truyền dữ liệu khỏi từng trạng thái.

**Chạy hai bộ** cần cấp 340 cặp mode luma cùng PU một lá, 376 cặp Cb/Cr và 246 TU đơn. Host đánh dấu cặp độc lập trong vòng tìm mode. Bộ điều khiển RTL phát lệnh cùng lúc, chờ cả hai bộ hoàn tất trước khi trả kết quả. Testbench đọc kết quả theo đúng thứ tự và so mọi level, absSum, pixel, TLAST. Hai bộ dùng cùng quy luật chặn dữ liệu, lệch pha ba nhịp. Kênh báo hoàn tất còn bị chặn 3 trên 11 chu kỳ. [Giao diện](../../hls/encoder/INTERFACE.md) mô tả điều kiện ghép.

## Tài nguyên và timing sau định tuyến

Vivado định tuyến riêng một `intra_tq` ở mỗi độ rộng. [CSV sau định tuyến](data/issue-18-tu/route.csv) dùng đơn vị BRAM36. Các bản hai bộ mới được mô phỏng trong XSim, chưa định tuyến cùng bộ điều khiển và RAM ngoài.

| Một bộ | LUT | FF | BRAM36 | DSP | WNS nội bộ | WHS nội bộ | WHS gồm I/O |
|---|---:|---:|---:|---:|---:|---:|---:|
| 81e5e45 | 15.920 | 9.582 | 12,5 | 73 | +0,425 ns | +0,019 ns | −0,080 ns |
| 4 làn | 16.274 | 9.407 | 11,5 | 69 | +0,327 ns | +0,019 ns | −0,080 ns |
| 8 làn | 20.591 | 11.142 | 7,5 | 165 | +0,170 ns | +0,018 ns | −0,080 ns |

Đã route đủ 23.339 và 31.923 net, không có lỗi đi dây. Đường setup nội bộ chậm nhất đi qua Dequant ở bản 4 làn và từ thanh ghi tần số tới trọng số Transform thuận ở bản 8 làn. Cả hai còn 570 endpoint vi phạm hold khi tính I/O, đường xấu nhất bắt đầu từ left1[2] và mode[1] tương ứng. Các cổng OOC đặt input/output delay 0 ns và chưa có vị trí vật lý. Cần ghép nguồn, đích đồng bộ và kiểm tra lại ràng buộc trước khi xác nhận timing toàn hệ thống.

**Đề xuất dùng hai bộ 4 làn cho lần tích hợp tiếp theo.** Khi chạy hai bộ, mở rộng từ 4 tới 8 làn giảm thêm 7,63% chu kỳ. Đổi lại, mỗi bộ tăng 96 DSP và 4.317 LUT, giảm 4 BRAM36 và còn ít biên setup hơn. Giữ 4 làn làm mặc định. Ưu tiên giảm số lần đọc bảng giá trong vòng chọn mức RDOQ, sau đó đo lại II và thử hai bộ với RAM thật cùng cơ chế lưu riêng kết quả từng ứng viên.

## Kiểm chứng

- C++ kiểm tra toàn bộ 491.505 tổ hợp mức 1–32.767, ba base level và năm tham số Rice với giá context đặt bằng 0. Đối chiếu riêng 4.368 TU với bảng giá thật của model, QP 0–51. XSim qua 624 TU, 212.160 level khi kiểm tra riêng RDOQ.
- [Testbench Transform](../../sim/rtl/tb_transform.sv) dùng bộ vector độc lập trong gen1win, tham số WIDE bằng 0 và 1, SEED bằng 0 và 1. Mỗi lần qua 1.352 Transform và 1.352 Dequant, mỗi loại 425.984 mẫu, thêm burst 832 mẫu. Bài 28 TU tích hợp giảm từ 622.978 chu kỳ xuống 328.113 và 279.056. Đường legacy giữ 224.476 chu kỳ với thuật toán lượng tử cũ.
- [Cách chạy](../../hls/encoder/README.md) dùng sweep_tu.py cho ảnh tổng hợp. Cấu hình HEVC_HM để giải mã bằng HM 20.0. CABAC replay kiểm tra 1.471 byte, so sánh SHA-256 Annex B và reconstruction với mốc cũ và đối chiếu 6.144 byte giải mã.

Đây là replay có sẵn ảnh gốc, biên, bảng và các lệnh thử của host. Chưa đo thời gian phát sinh ứng viên, cập nhật reference, quản lý CU/TU, DMA, lọc và mã hóa cả tile. Mốc 4K60 hai nhân ở 250 MHz cần khoảng 4.085 chu kỳ giữa hai CTU mỗi nhân khi cân bằng tải. Phải đo khoảng nhận CTU trên tile tích hợp để đánh giá mục tiêu đó.
