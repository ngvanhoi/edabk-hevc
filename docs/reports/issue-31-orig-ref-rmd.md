# EDABK HEVC — Tiền phân tích RMD nội CTU và LUT nhóm H (#31, #13)

## Quyết định và phạm vi

Chọn B + LUT H cho Fast Gradient10. Trên bốn clip 90 frame, phương án này đạt các ngưỡng BD-Y Gen 2.1 của [PROJECT_SPEC](../PROJECT_SPEC.md#L96-L106) nhưng vẫn tốn thêm 0,6905% BD-Y so với #29 ở 2×1. B cần làm thêm SATD sau khi có MPM thực. Chưa có cycle model, kết quả timing, tài nguyên sau đặt tuyến hay bằng chứng đạt 4K60.

- **Stage 1.** `runCtuPreAnalysis` nhận luma gốc nội CTU, stride, hình học, QP, độ sâu CU/TU, bit depth, chroma format và hai cờ smoothing. Dùng bốn bản đồ cạnh để xét chia CU. Tính một lần SATD của Planar, DC và năm hướng gradient cho mỗi PU được xét. Ghi SATD thô theo thứ tự cố định, chưa xếp hạng hay loại ứng viên theo giá MPM. Không đọc PCS, mode đã chốt hay mẫu tái tạo.
- **Biên.** Xét các ô 4×4 nằm trọn trong vùng hợp lệ theo thứ tự Z. Dùng quy tắc bù mẫu của `prepareIntraReferences` rồi thay biên trên/trái CTU bằng hàng/cột gốc gần nhất, kẹp chỉ số theo kích thước cắt. Quy tắc này cũng áp dụng tại góc ảnh, tile và slice. Không mượn pixel CTU bên cạnh.
- **Stage 2.** Khi RDO xét PU, lấy MPM thực từ PCS và PU trước trong CU hiện tại. Xếp hạng lại cả bảy mode, nối tối đa ba MPM chưa có theo thứ tự danh sách. Chỉ các mode bổ sung cần SATD muộn, với cùng reference gốc. Giữ Top-K và thứ tự xử lý hòa điểm. Full RDO dùng reference tái tạo như trước. Luồng C++ vẫn nạp biên tái tạo trước khi gọi lõi CTU. Test gọi riêng Stage 1 trước Full RDO và sau khi mã hóa ảnh khác để kiểm tra độc lập dữ liệu. Đây chưa phải kiểm chứng lịch chạy song song RTL.
- **Bộ nhớ.** Với CTU 64×64, 341 vị trí PU dùng 341 × (7 × 4 + 5) = 11.253 byte cho SATD và chỉ số góc. Cộng 341 byte cờ PU và 85 byte cắt nhánh, tổng 11.679 byte trước padding, không phụ thuộc chiều rộng ảnh. Dùng lại luma và bản đồ cạnh nội CTU có sẵn. Không thêm line buffer phụ thuộc chiều rộng hay bộ đệm frame.
- **LUT.** Đếm bin thực xuất của B trên BasketballDrillText 9 frame, theo từng QP và context. Giá của bin b là `round(-32768 × log2((count[b]+1)/(count[0]+count[1]+2)))`, tính offline. Bốn mốc 22/27/32/37 × 12 context × 2 bin × 4 byte = 384 byte. Nội suy giá Q15 với trọng số nguyên, làm tròn gần nhất, kẹp ngoài hai đầu khi khởi tạo bảng. Giữ giá khởi tạo cho context chưa quan sát và cho CBF trong Integer RDOQ qua `quantCbpBits` (thêm 80 byte). Không thay đổi thuật toán SAO, λ, Exact hay lượng tử. Lựa chọn CU khác có thể làm thay đổi đầu vào của các bước sau.

## Các đối chứng và bất biến MPM

| Bản | Reference khi tính SATD | Cách chọn mode vào Full RDO |
|---|---|---|
| T0 (#29, `8298769`) | Mẫu tái tạo hợp lệ | Xét G7 và các MPM thực chưa trùng, dùng giá MPM thực |
| A (Ref-B + H-B2) | Luma gốc, kẹp biên nội CTU | Xếp hạng G7 theo MPM thực. Nếu MPM0 hợp lệ nằm ngoài G7, thay phần tử cuối Top-K bằng MPM0 mà không tính SATD muộn |
| B (Ref-B + H-B1) | Như A | Xét cùng chính sách ứng viên và giá mode như T0. Tính SATD muộn cho từng MPM thực chưa có trong G7 |
| L (B + LUT H) | Như B | Giữ chính sách của B, đổi bảng giá header trong tìm kiếm |

Trong script Cloud, cả A và B bật `DIAG_REFB`. A bật thêm `DIAG_HB2`, B bật thêm `EXP_HB1`. Đây là tên của các nhánh thử nghiệm đã loại khỏi mã tích hợp.

### Vì sao không cần chạy thêm đối chứng giá MPM ở Stage 1?

Với cùng luma, hình học và cấu hình, [Stage 1](../../source/Lib/EncoderLib/IntraPreAnalysis.cpp#L569-L678) lưu đủ bảy cặp mode và SATD thô theo thứ tự G7. Việc cắt nhánh theo cạnh cũng không dùng giá mode. Gọi M là danh sách MPM thực. [Stage 2](../../source/Lib/EncoderLib/IntraRdoSearch.cpp#L392-L445) xét G7 rồi nối các phần tử của M chưa có, theo thứ tự M. Giá dùng để chọn Top-K là `calcRmdCostFracBitsQ12(SATD, estimateLumaModeFracBits(table, mode, M), QP)`.

Nếu gán tạm giá cố định hoặc giá theo MPM ước lượng ở Stage 1, cả hai đều bị bỏ trước khi xếp hạng. Với cùng M và cùng bảng giá, danh sách, SATD, chi phí cuối và thứ tự xử lý hòa điểm đều giống nhau. Do đó Top-K không đổi. Đây là suy luận từ luồng dữ liệu, không phải kết quả của hai lượt encode riêng. Lập luận mất hiệu lực nếu dùng giá tạm để loại hoặc sắp lại ứng viên, cắt nhánh CU hay chuyển chi phí tạm sang Stage 2. Việc thay LUT dùng thật ở Stage 2 và RDO vẫn có thể đổi quyết định.

## Kiểm chứng trên Cloud

All-Intra Main 8-bit 4:2:0, Fast 1T, 2×1 LF0, QP 22/27/32/37. Dùng lại số đo T0/A/B, chạy L bằng Release và bản bật BenchCounters riêng. Tính BD-rate trực tiếp trên từng clip rồi lấy trung bình đều. Các cặp BD ghi Y/YUV theo %, âm là tốt hơn.

| Tập | Bản | vs T0 | vs B | vs x265-medium 1T |
|---|---|---:|---:|---:|
| quick | T0 | 0/0 | −1,0944/−1,0725 | −0,8483/−1,7100 |
| quick | A | +1,6953/+1,6078 | +0,5809/+0,5164 | +0,8150/−0,1391 |
| quick | B | +1,1079/+1,0856 | 0/0 | +0,2341/−0,6518 |
| quick | L | +0,6731/+0,8113 | −0,4286/−0,2708 | −0,2074/−0,9245 |
| screen | T0 | 0/0 | −1,7753/−1,6384 | +0,1542/+0,3069 |
| screen | A | +2,4109/+2,2521 | +0,5925/+0,5770 | +2,5424/+2,5382 |
| screen | B | +1,8073/+1,6657 | 0/0 | +1,9380/+1,9527 |
| screen | L | +1,3066/+1,3187 | −0,4915/−0,3413 | +1,4319/+1,6000 |

`quick_9f` gồm FourPeople, KristenAndSara, PedestrianArea và Tractor, độc lập với clip hiệu chỉnh. `screen_content_9f` chính là clip hiệu chỉnh nên chỉ dùng để kiểm tra hồi quy.

| Bản đo so với anchor | BD-Y quick | BD-Y screen | Yếu tố đánh giá |
|---|---:|---:|---|
| B so với T0 | +1,1079% | +1,8073% | Đổi nguồn reference cùng quy tắc biên và availability, giữ chính sách G7 + MPM thực |
| B so với A | −0,5774% | −0,5891% | Tính và xếp hạng các MPM còn thiếu thay cho việc đưa MPM0 vào vị trí cuối, cùng Ref-B |
| L so với B | −0,4286% | −0,4915% | Hiệu chỉnh giá header |

B so với A được tính trực tiếp với A làm anchor. B so với T0 đo tác động tổng thể của đổi reference, gồm cả ảnh hưởng lan truyền đến các quyết định sau. MPM thực ở từng PU có thể khác giữa hai lượt encode. Phép đo này không tách riêng tác động kẹp biên khỏi thay mẫu gốc.

Tải trung bình đều trên các điểm clip × QP và cực đại quan sát trên cùng tập. Mỗi cặp là trung bình/cực đại mỗi CTU. SATD tổng đã bao gồm SATD muộn. CABAC_est và CABAC_estBit đều bằng 0.

| Tập | Bản | Mẫu SATD | Mẫu SATD muộn | Lượt TU | Mẫu TU | RMD | RDOQ | Mode/PU |
|---|---|---:|---:|---:|---:|---:|---:|---:|
| quick | T0 | 123498/168256 | — | 1209/2120 | 71603/93824 | 191 | 720 | 7,92 |
| quick | A | 126511/143360 | 0/0 | 1235/2092 | 72334/93376 | 281 | 761 | 7,00 |
| quick | B | 137833/169792 | 11322/26432 | 1229/2112 | 72218/93696 | 281 | 750 | 7,61 |
| quick | L | 137856/169552 | 11346/26448 | 1235/2080 | 72367/93184 | 281 | 754 | 7,62 |
| screen | T0 | 133145/169328 | — | 1476/2152 | 77602/94336 | 235 | 979 | 7,86 |
| screen | A | 129952/143360 | 0/0 | 1495/2156 | 77994/94400 | 303 | 1019 | 7,00 |
| screen | B | 142338/169984 | 12386/26624 | 1490/2168 | 77869/94592 | 303 | 1010 | 7,66 |
| screen | L | 142444/169568 | 12492/26208 | 1485/2128 | 77831/93952 | 303 | 1009 | 7,66 |

Ở L, số mode bổ sung trung bình trên mỗi PU tiền phân tích là 0,62 (quick) và 0,66 (screen). Các PU bị bỏ qua sau khi có kết quả RDO tiêu tốn lần lượt 13.375 và 8.769 mẫu SATD/CTU, đã nằm trong tổng.

Đo riêng Release 1T QP 32 trên Cloud AMD EPYC 9V74, tuần tự từng clip, 9 frame, tính cả khởi động tiến trình. RSS lấy từ `wait4` theo KiB. Không dùng FPS CPU để suy ra thông lượng FPGA.

| Clip | FPS | RSS đỉnh (KiB) |
|---|---:|---:|
| FourPeople | 1,184 | 12996 |
| KristenAndSara | 1,366 | 23808 |
| PedestrianArea | 0,589 | 23812 |
| Tractor | 0,456 | 51204 |
| BasketballDrillText | 2,339 | 51204 |

## Đối chiếu full_90f đã đo trước tích hợp

Dữ liệu Cloud của bản thí nghiệm tại bốn mốc LUT, 4 clip × 4 QP × 2 cấu hình. Đây là cùng nguồn video với quick. Không chạy lại 90 frame trên bản tích hợp. HM 20.0 và x265-medium 1T dùng anchor 1×1.

| Tile | BD-Y/YUV vs B | BD-Y/YUV vs HM | BD-Y/YUV vs x265 | Max SATD | Max TU | Max late SATD |
|---|---:|---:|---:|---:|---:|---:|
| 1×1 | −0,4073/−0,2284 | +4,9196/+4,1026 | −0,6591/−1,3851 | 171664 | 2084 | 28304 |
| 2×1 LF0 | −0,4087/−0,2393 | +5,3757/+4,5767 | −0,2310/−0,9387 | 171664 | 2080 | 28304 |

### Chênh lệch tích lũy so với Gen 2

Dùng [JSON Gen 2 Full35 tại `f8df94a`](data/gen2-baseline-full90f-results.json) và [giao thức đo gốc](gen2-baseline-x265cli-full90f.md). Ghép các đường cong đã lưu theo cùng clip, tile và QP. Đã kiểm tra SHA256 clip, kích thước, FPS, 90 frame, bốn QP và hash cấu hình của L với Gen 2. Dùng `edabk-fast (1T)` cho 1×1 và `edabk-fast-t2x1-lf0 (1T)` cho 2×1 LF0. Tính BD-rate trực tiếp với Gen 2 cho từng clip rồi lấy trung bình đều bốn clip, không cộng các tỷ lệ qua nhiều bước. Full35 ở mã mới cũng dùng LUT H nên không thay thế được anchor lịch sử.

| Tile | T0 so với Gen 2 | B so với Gen 2 | L so với Gen 2 |
|---|---:|---:|---:|
| 1×1 | −0,0752/−0,0615 | +1,0411/+0,9915 | +0,6275/+0,7597 |
| 2×1 LF0 | −0,0891/−0,0769 | +1,0156/+0,9658 | +0,6010/+0,7234 |

Ở 2×1 LF0, L tốn thêm 0,6010% BD-Y so với Gen 2 và 0,6905% so với T0. LUT H thu hồi một phần tổn thất của B. Các kết quả trên dùng lại số đo trước tích hợp. Việc nghiệm thu Gen 2.1 trên toàn ma trận, kể cả tải 2×2 LF0, thuộc #32.

**28.304 mẫu late SATD/CTU là cực đại quan sát của L trong phép đo này.** Với cấu hình mặc định, cận đếm thô là 3 × 5 × 4096 = 61.440 mẫu bổ sung khi mọi PU trên năm mức đều cần ba mode mới. Chưa có bảo đảm timing. Chất lượng ngoài bốn QP và trên nguồn khác còn chưa xác định.

## Hồi quy bản tích hợp

- Cloud Release khớp SHA256 cả bitstream và reconstruction của L thử nghiệm trên 16/16 điểm quick. Release và BenchCounters khớp cả hai SHA256 trên 20/20 điểm quick + screen. Giải mã HM khớp từng byte ảnh tái tạo.
- Kiểm tra 96 giá trị tại các mốc, nội suy và kẹp QP 0–51, giá CBF riêng của RDOQ, bốn PU 4×4, CTU cắt biên, tile không đều, WPP và slice giữa hàng. CLI bắt buộc HM đạt 186/186, gồm Fast QP 21, 23, 29, 36, 38 và hai đầu 0, 51.
- Exact khớp HM 6/6 ca standalone và 234/234 ca hợp lệ trong ma trận. HM từ chối ca P3-EDGE-06 như dự kiến.
- CTest đạt 3/3 trên cả Release, Release với BenchCounters và Debug ASan/UBSan (bật phát hiện leak, dừng khi gặp lỗi). Bản Debug ban đầu phát hiện fixture Stage 1 bật cờ RDOQ của Exact. Đã sửa fixture theo cấu hình Fast và chạy lại cả ba bản.
