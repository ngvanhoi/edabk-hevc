# HEVC All-Intra Gen 2.2 • Đề xuất chốt thuật toán và phân tích thời gian xử lý

**Nguyễn Bá Đức** · Báo cáo ngày 29/12/2026 · Số liệu đến 28/12/2026

Các số issue trong báo cáo thuộc [ngvanhoi/edabk-hevc](https://github.com/ngvanhoi/edabk-hevc/issues). Phần đo CPU dùng Core i7-14700K, GCC 13.2.0 và CMake Release. Phần mô phỏng phần cứng dùng XSim 2024.2.

**Đề xuất chốt Gen 2.2 `fast` tại `7400f1b` làm chuẩn đối chiếu cho một tile.** Giữ Gradient10, Full RDO và DirectParallelRdoq. Nhóm có thể triển khai RTL/HLS ngay theo các quyết định của mô hình C++. Tách thử nghiệm dừng sớm có thể làm đổi bitstream khỏi phiên bản chuẩn.

- **Trên CPU**, khâu thử khối biến đổi chiếm 51,58 trong 88,01 ms mã hóa một khung RaceHorses 416×240 ở QP 32.
- **Trong mô phỏng RTL**, trên hai vùng 64×64 của RaceHorses, Intra–TQ tốn gấp 2,65–2,80 lần khâu phân tích trước. Riêng bước ẩn bit dấu chiếm 20,10–23,02% chu kỳ Intra–TQ.
- **Trên ZCU104**, hai khối Transform/Quant và CABAC của Gen 2 đã qua bài tự kiểm tra ở 200 MHz với dữ liệu cố định trong ROM. Với Gen 2.2, 250 MHz là mục tiêu thiết kế. Chưa đo tốc độ toàn encoder trên bo.

## 1. Kiến trúc hệ thống và vòng lặp tìm mode

Sơ đồ thể hiện luồng dữ liệu logic của **một tile**. Mỗi khối mã hóa (CTU) có kích thước tối đa 64×64. Bộ mã hóa thử nhiều cách dự đoán và chia khối trước khi phát cú pháp thắng. Ví dụ, trên vùng giữa RaceHorses, một ảnh 64×64 cần 1.507 lượt thử khối biến đổi (TU), nhưng CABAC chỉ mã hóa kết quả cuối.

```mermaid
flowchart TD
    DMA["DDR → AXI DMA<br/>Bộ đệm CTU gốc"] --> PRE["Phân tích Gradient10<br/>7 mode cơ sở và SATD"]
    PRE --> CTRL["Xếp hạng mode<br/>Điều phối cây CU/TU"]
    CTRL -->|Ứng viên| TQ["Intra–TQ<br/>Dự đoán và biến đổi<br/>RDOQ và tái tạo thử"]
    DMA -->|Mẫu gốc| TQ
    TQ -->|Hệ số và pixel| RD["So sánh chi phí RDO<br/>Độ méo và bit ước lượng"]
    RD -->|Thử tiếp| CTRL
    RD -->|Chốt phương án| BEST["Cây CU/TU, hệ số và pixel<br/>Kiểm tra giới hạn bin"]
    BEST --> REF["Bộ đệm tham chiếu<br/>trước lọc"]
    REF -->|Biên khối kế tiếp| TQ
    BEST -->|Ảnh tái tạo| DBF["Lọc biên DBF"]
    DBF --> SAO["Quyết định SAO"]
    SAO --> OUT["Lọc SAO<br/>Ảnh tái tạo cuối"]
    BEST -->|Cú pháp và hệ số| CAB["Mã hóa CABAC"]
    SAO -->|Tham số SAO| CAB
    CAB --> PACK["Đóng gói NAL<br/>Bitstream HEVC"]
    classDef trial fill:#fff0df,stroke:#a64b16,color:#642a0b
    classDef host fill:#e9effb,stroke:#405f91,color:#15325f
    class TQ trial
    class CTRL,RD,BEST,REF,SAO,PACK host
```

**Cách đọc sơ đồ.** Màu cam đánh dấu đường Intra–TQ chạy lại cho từng ứng viên. Màu xanh đánh dấu các bước hiện còn cần phần mềm điều phối hoặc giữ trạng thái. Bộ đệm trả mẫu **trước lọc** cho dự đoán khối kế tiếp. Vòng tìm mode dùng ước lượng bit tĩnh nên không phải chạy CABAC cho từng lần thử.

**Phạm vi kiểm chứng.** Hiện CPU ghi lệnh thử, XSim trả hệ số và pixel, CPU chọn phương án rồi XSim phát lại CABAC. DMA, lọc và các khối khác có phép thử riêng. Sơ đồ mô tả cả các kết nối cần tích hợp, chưa chứng minh toàn tuyến DDR → bitstream chạy liên tục trên FPGA.

## 2. Thuật toán đề xuất chốt

### 2.1. So sánh quy hoạch động và các phương pháp tìm kiếm

**Đề xuất kết hợp ba phương pháp ở ba bước khác nhau.** Dùng Gradient10 để chọn hướng dự đoán, thử nhánh cận để tránh tính nốt ứng viên chắc chắn thua, và dùng quy hoạch động trên cây để tổng hợp chi phí chia khối đã có. Bảng này phân biệt phần đã triển khai với giả thuyết cần đo.

| Phương pháp | Áp dụng ở đâu? | Lợi ích và giới hạn | Đề xuất |
|---|---|---|---|
| Tìm kiếm toàn bộ (Full35) | Chấm 35 mode luma ở bước sàng lọc sơ bộ. | Tạo mốc so sánh rõ ràng nhưng cần tính nhiều dự đoán và SATD. Chỉ các mode lọt Top-K mới vào Full RDO. | Giữ làm đối chứng. |
| Tìm kiếm phân cấp (Hierarchical10) | Tìm hướng theo từng mức từ thô đến tinh. | Giảm tải SATD, nhưng nếu bỏ lỡ hướng tốt ở mức thô thì các bước sau khó lấy lại. Thử nghiệm #29 cho thấy chi phí bitrate cao. | Chưa chọn cho RTL. |
| Tìm kiếm theo gradient (Gradient10) | Chấm 7 mode cơ sở, bổ sung tối đa 3 mode từ lân cận, giữ 2 hoặc 3 mode cho Full RDO. | Giới hạn số ứng viên và có thể tính trước phần lớn SATD. Vẫn cần biên tái tạo cho Full RDO. | **Chốt làm chuẩn Gen 2.2.** |
| Quy hoạch động trên cây (Tree DP) | Từ CU 8×8 lên 64×64, so phương án giữ một khối với phương án chia bốn khối con. | HLS đã có bước tổng hợp trên 85 vị trí CU. Chỉ dùng lại kết quả khi trạng thái đầu vào tương ứng khớp. Riêng bước này chưa loại được lượt TU đã tính. | **Giữ bộ tổng hợp hiện có**, kiểm tra khớp cây C++. |
| Tìm kiếm nhánh cận (Branch and Bound) | Dừng sớm nhánh chia CU hoặc dừng một mode khi còn TU chưa xử lý. | C++ đã cắt nhánh ở cấp CU. Mở rộng sang vòng thử mode có thể giảm lượt TU nhưng cần cận dưới hợp lệ và phục hồi đúng trạng thái. | **Ưu tiên thử nghiệm ở cấp mode** trong #65. |

#### Bằng chứng chọn hướng dự đoán

Trong [thử nghiệm #29](https://github.com/ngvanhoi/edabk-hevc/blob/7400f1b9630764537bb9052fdecd59f617ce21b7/docs/reports/issue-29-rmd-search.md), nhóm so sánh các cách sàng lọc trên `quick_9f`, một tile, 4 clip. Tải SATD là số mẫu xử lý trung bình mỗi CTU ở QP 32. BD-Y là mức tăng bitrate để đạt cùng chất lượng luma so với `exact`, tính trên QP 22/27/32/37. Đây là số đo khi chọn thuật toán cho Gen 2.1, tách riêng với profiling Gen 2.2 ở mục 3.

| Thuật toán sàng lọc | Số mode trung bình/PU | Mẫu SATD/CTU | BD-Y so với `exact` |
|---|---:|---:|---:|
| Full35 | 35,00 | 538.071 | +4,28% |
| Hierarchical10 | 7,54 | 114.639 | +9,65% |
| Gradient12 | 9,80 | 149.424 | +4,12% |
| **Gradient10** | **7,92** | **120.069** | **+4,21%** |

Gradient10 giảm **77,7%** mẫu SATD so với Full35. Hierarchical10 tiết kiệm thêm 5.430 mẫu/CTU so với Gradient10 nhưng BD-Y cao hơn 5,44 điểm phần trăm. Gradient12 cải thiện 0,09 điểm phần trăm so với Gradient10, đổi lại cần thêm 29.355 mẫu/CTU. Tỷ lệ giảm mẫu SATD không thể quy đổi trực tiếp thành tỷ lệ tăng FPS.

#### Quy hoạch động giúp gì ở cây CU?

Xét một CU 32×32 có thể giữ nguyên hoặc chia thành bốn CU 16×16. Với các chi phí đã tính trong đúng ngữ cảnh, [`partition.cpp`](https://github.com/ngvanhoi/edabk-hevc/blob/379a4d16adcec6d07a1c8d51f79efb8143cc59ea/hls/encoder/partition.cpp) lưu số bit ước lượng `R`, độ méo `D` và quyết định chia của từng nút. Gọi `J(R,D)` là chi phí RD theo đúng số học cố định của model.

1. Tính `J_giữ = J(R_lá, D_lá)`.
2. Tính `J_chia = J(R_cờ_chia + Σ R_con, Σ D_con)`. Cộng bit và độ méo trước, rồi tính chi phí ở nút cha để tránh cộng dồn sai số làm tròn.
3. Khi cả hai phương án hợp lệ, chỉ chia nếu `J_chia < J_giữ`. Khi bằng điểm, giữ phương án không chia. Tôn trọng quy tắc bắt buộc chia ở biên ảnh.

**Giới hạn quan trọng.** Hai lần xét cùng một vị trí CU có thể nhận biên tái tạo và mode lân cận khác nhau. Vì vậy, lưu duy nhất một chi phí theo tọa độ và kích thước có thể làm sai quyết định. Bộ tổng hợp trên chỉ chọn giữa các phương án đã đánh giá theo đúng thứ tự phụ thuộc. Muốn giảm số lần chạy Intra–TQ phải tránh tính ứng viên thua **trước khi** hoàn tất chúng.

#### Thử nghiệm ưu tiên cho #65

[`FlatEncCu.cpp`](https://github.com/ngvanhoi/edabk-hevc/blob/7400f1b9630764537bb9052fdecd59f617ce21b7/source/Lib/EncoderLib/FlatEncCu.cpp#L979-L987) đã dừng nhánh chia CU khi chi phí tích lũy không thể thắng phương án giữ nguyên hợp lệ. Điểm cần thử tiếp là [vòng đánh giá mode luma](https://github.com/ngvanhoi/edabk-hevc/blob/7400f1b9630764537bb9052fdecd59f617ce21b7/source/Lib/EncoderLib/IntraRdoSearch.cpp#L688-L735).

- **Cận dưới đề xuất.** Sau mỗi TU, tính `J(0, D_đã_tích_lũy)` bằng cùng hàm Q16 của model. Nếu đã có mode thắng hợp lệ và cận này lớn hơn chi phí tốt nhất, thử bỏ các TU còn lại của mode đang xét. Điều kiện dựa trên phần méo và chi phí bit còn lại không âm. Không dùng SATD sơ bộ làm cận dưới khi chưa chứng minh.
- **Đo trước khi bật cắt.** Giữ nguyên kết quả C++, ghi số trường hợp đủ điều kiện và số mẫu TU còn lại theo cỡ. Với mode chỉ có một TU, kiểm tra sau TU đó không tiết kiệm được phép biến đổi nào. Ví dụ đáng đo là PU 64×64 có bốn TU 32×32.
- **Tiêu chí đưa vào chuẩn.** So với `7400f1b` trên cùng clip và QP 22/27/32/37, đo mẫu TU/CTU, chu kỳ Intra–TQ và P95 sau khi tính cả chi phí kiểm tra. Chỉ chấp nhận tối ưu bảo toàn kết quả khi mode, cây CU/TU, mẫu tham chiếu sau phục hồi, bitstream và ảnh giải mã đều khớp. Chưa có số đo mức tăng tốc của đề xuất này.

### 2.2. Cấu hình bàn giao cho RTL/HLS

Bảng dưới nêu những quyết định RTL cần tái hiện. Ví dụ, ở bước chọn mode luma, khối dự đoán (PU) 8×8 giữ 3 ứng viên cho Full RDO, còn các cỡ khác giữ 2. RDO chọn phương án cân bằng độ méo ảnh và lượng bit. RDOQ áp dụng nguyên tắc đó khi lượng tử hóa hệ số. QP là tham số lượng tử.

| Quyết định | Đề xuất triển khai |
|---|---|
| Phiên bản chuẩn | `gen2.2-tq-opt` tại [7400f1b](https://github.com/ngvanhoi/edabk-hevc/commit/7400f1b9630764537bb9052fdecd59f617ce21b7), All-Intra Main 8-bit 4:2:0, CTU tối đa 64×64, QP 0–51. Đầu tiên tích hợp 1 tile. |
| Dự đoán luma | Gradient10. Phân tích luma gốc trong CTU, lấy Planar, DC và 5 hướng góc. Lưu 7 điểm SATD cho mỗi PU hợp lệ. Thêm tối đa 3 MPM còn thiếu, xếp theo chi phí cố định Q12, giữ thứ tự khi bằng điểm. |
| Chọn mode và chia khối | Dùng biên tái tạo khi thử Full RDO. Giữ 3 mode cho PU 8×8 và 2 mode cho cỡ khác. Giữ nguyên cách so chi phí méo và bit ước lượng, lưu và phục hồi trạng thái khi đổi ứng viên, quyết định cây CU/TU và chroma theo model. |
| Transform và Quant | DCT/DST số nguyên, TU 4×4 đến 32×32. DirectParallelRdoq theo nhóm 16 hệ số, giữ Sign Data Hiding (SDH). Chỉ thử TransformSkip 4×4 cho phương án thắng đủ điều kiện. Bỏ qua nếu CBF bằng 0. Riêng luma cần bước nhảy cực đại giữa các mẫu kề nhau đạt 64. |
| Tái tạo và đầu ra | Ghi đúng mẫu tham chiếu. Giới hạn 24.576 bin/CTU, trong đó dành 128 bin cho phần SAO và kết thúc. Giữ thứ tự lọc biên, quyết định SAO, CABAC và tái tạo SAO của luồng một lượt. Khi dùng 2 tile độc lập, cấu hình đề xuất là 2x1-lf0-s3. |
| Có thể tối ưu ngay | Chia RAM, pipeline, gộp vòng quét SDH, điều phối các TU độc lập. Đối chiếu từng cấp với model trước khi ghép. |
| Chưa đưa vào bản chuẩn | Sàng mode bằng DZQ, đổi SATD sang SAD, giảm Top-K hoặc tỉa TU làm thay đổi quyết định. Nếu chứng minh được dừng sớm bảo toàn kết quả thì đo lại và kiểm chứng trước khi hợp nhất. |

**Vì sao chọn cấu hình này?** Trong thử nghiệm quick_9f của #46, dò mode bằng lượng tử vùng chết (DZQ) giảm 94,2% số lượt RDOQ nhưng làm tăng số lượt TU và tăng BD-Y 4,20–4,69% so với FullRdoq. BD-Y là thay đổi bitrate tại cùng chất lượng luma. Bản trực tiếp đầu tiên chỉ tăng 0,3441% trên cùng phép thử.

Trong benchmark full_90f tại `ce8047a`, cấu hình Gen 2.2 hai tile, tắt lọc qua biên, giảm 21,3% lượt TU và 17,8% lượt RDOQ trung bình trên CTU so với Gen 2.1. BD-Y tăng 0,1411% so với Gen 2.1 và tăng 5,5219% so với HM 20.0, trong ngưỡng dự án 5,6%. Đây là kết quả CI có trước mốc bàn giao 7400f1b. Cần chạy lại nếu nghiệm thu chất lượng trên đúng SHA cuối hoặc cấu hình mỗi tile một slice.

## 3. Profiling và nút thắt hiện tại

### CPU — RaceHorses 416×240, QP 32, 8 frame, 224 CTU

Bản Release chạy 607,63 ms cho 8 frame, trung vị ba lượt sau khi làm nóng, tương đương **75,95 ms/frame** gồm khởi động và I/O. Bản gắn đồng hồ có chi phí đo riêng. Bên trong `encodeFrame`, bản này dùng 704,10 ms cho 8 frame, tương đương **88,01 ms/frame**. Dùng 88,01 làm mẫu số cho bảng sau.

| Công đoạn | ms/frame | Tỷ trọng |
|---|---:|---:|
| Intra, gồm phân tích trước và tìm mode | 83,481 | 94,85% |
| Deblocking | 0,413 | 0,47% |
| Quyết định SAO và CABAC cuối | 3,756 | 4,27% |
| Tái tạo SAO | 0,248 | 0,28% |
| Điều phối còn lại | 0,115 | 0,13% |

**Trong 83,481 ms Intra, phần nào đáng tối ưu nhất?** Bảng dưới đã trừ thời gian chạy hàm con để tránh tính hai lần. Ví dụ, 24,488 ms RDOQ đã được tách khỏi thời gian biến đổi thuận. Tỷ trọng vẫn tính trên toàn bộ 88,01 ms của `encodeFrame`.

| Công việc trong Intra | ms/frame | % thời gian mã hóa |
|---|---:|---:|
| **Thử TU · Lượng tử RDOQ và quét ban đầu** | **24,488** | **27,82%** |
| Phân tích trước | 14,130 | 16,05% |
| Thử TU · Dự đoán, sai lệch, tái tạo và phần còn lại | 13,739 | 15,61% |
| Ước lượng bit tĩnh | 9,107 | 10,35% |
| Thử TU · Biến đổi thuận ngoài RDOQ | 7,656 | 8,70% |
| Điều phối Intra và tìm mode còn lại | 5,787 | 6,58% |
| Thử TU · Biến đổi ngược | 5,699 | 6,48% |
| Xếp hạng mode sơ bộ | 2,875 | 3,27% |

Bốn dòng **Thử TU** cộng lại chiếm **58,61%** thời gian mã hóa. Số liệu từng dòng đã làm tròn.

**Vì sao khâu thử TU đắt?** Có 269.423 lượt trong 224 CTU, trung bình 1.203 lượt/CTU, P95 là 1.525. Chỉ 203.286 lượt đi tiếp sau quét ban đầu, 24,55% thoát sớm. Các lượt thoát sớm vẫn tốn thời gian chuẩn bị và quét. Đây là tải ở RaceHorses, khác tập video full_90f.

### RTL — một vùng 64×64 ở giữa RaceHorses, QP 32

XSim đo chu kỳ. Thời gian sau đây quy đổi ở 250 MHz, tức 4 ns/chu kỳ. Ảnh được cắt và mã hóa độc lập. Phần mềm đã chuẩn bị dữ liệu và danh sách lệnh. Ví dụ, 2.020.861 chu kỳ Intra–TQ tương ứng 8,083 ms ở xung mục tiêu. Không cộng các phép đo riêng để suy ra FPS toàn encoder.

| Phạm vi đo | Chu kỳ | ms quy đổi |
|---|---:|---:|
| Phân tích trước | 721.478 | 2,886 |
| Intra–TQ tuần tự, 1.507 lượt TU | 2.020.861 | 8,083 |
| Trong Intra–TQ, riêng RDOQ RUN | 1.224.377 | 4,898 |
| Trong RUN, riêng SDH | 465.263 | 1,861 |
| Trong RUN, phần chưa tách chi tiết | 342.629 | 1,371 |
| CABAC cuối cho ảnh này | 7.667 | 0,031 |

Ba mốc 8,083 → 4,898 → 1,861 ms là các cấp lồng nhau. **SDH chiếm 38,00% RUN và 23,02% toàn Intra–TQ.** Ưu tiên gom bước tìm hệ số khác 0 đầu, cuối và tính chẵn lẻ trong từng nhóm 16 hệ số. Nếu giảm một nửa SDH, lợi ích lý tưởng ở vùng giữa là 0,931 ms, khoảng 11,5% Intra–TQ. Đây là giả thiết.

**Phân theo cỡ TU.** 4×4 tốn 1,569 ms, 8×8 tốn 1,952 ms, 16×16 tốn 2,670 ms và 32×32 tốn 1,887 ms. Hai cỡ lớn dùng 56,4% tổng chu kỳ với 8,5% lượt thử. Con số này gồm cả SDH, không thể cộng hai tỷ lệ hoặc giả định loại được mọi TU lớn.

### So sánh kiến trúc trên cùng dữ liệu

XSim xử lý cùng 1.678 lượt TU của một ảnh tổng hợp 64×64, QP 32. Ví dụ, hai bộ độc lập giảm 39,26% chu kỳ so với một bộ tuần tự. Đây là mức giảm riêng của khâu Intra–TQ khi phần mềm đã chuẩn bị lệnh.

| Cấu hình Intra–TQ | Chu kỳ | ms tại 250 MHz | Giảm so với tuần tự |
|---|---:|---:|---:|
| Một bộ tuần tự | 2.627.951 | 10,512 | Mốc so sánh |
| Một bộ có pipeline | 2.402.946 | 9,612 | 8,56% |
| Hai bộ độc lập | 1.596.248 | 6,385 | 39,26% |

## 4. Khoảng cách đến mục tiêu 4K60

Nhóm có thể bắt đầu triển khai từng khối theo cùng một chuẩn. Để xác nhận 4K60, cần đo thông lượng khi chạy liên tục. Với 2.040 CTU/frame, 60 frame/s và hai nhân 250 MHz cân bằng, mỗi nhân phải nhận một CTU mới sau trung bình **4.085 chu kỳ**, xấp xỉ **16,34 µs**. Đặc tả HW-03 còn nêu mốc thiết kế tham khảo 2.500 chu kỳ/CTU. Cần thống nhất mức dự phòng khi nghiệm thu.

Ở QP 22, bộ đếm trên 4 frame 4K ghép cho 76.790 mẫu TU/CTU. Giả sử mỗi mẫu chỉ qua một lần, 16 mẫu/chu kỳ cần 4.799 chu kỳ ngay cả khi không chờ RAM. Để vừa ngân sách cần tối thiểu 18,80 mẫu/chu kỳ hoặc giảm 14,9% tải nếu giữ 16 mẫu/chu kỳ. Đề xuất đo phương án hai đường song song và thử dừng sớm riêng. Đây là ước tính theo tải mẫu, chưa phải số đo hai engine.

CABAC trên hai frame nhỏ dùng trung bình 5.839–6.006 chu kỳ/CTU có chặn dữ liệu. Cần đo lại khi luôn sẵn sàng và kiểm tra tải 4K. Bài tự kiểm tra 200 MHz trên ZCU104 thuộc Gen 2. Ở Gen 2.2, 250 MHz là mục tiêu. Hold tại cổng vẫn âm và chưa có kết quả toàn tile.

## 5. Quyết định cần thống nhất

1. **Chuẩn thuật toán.** Phê duyệt Gen 2.2 `fast` tại `7400f1b` cho một tile. Đối chiếu mode, cây phân hoạch, hệ số, pixel tái tạo và bitstream với mô hình C++. Trên bốn ảnh thử, XSim đã khớp 4.726/4.726 lượt TU và HM 20.0 giải mã khớp cả bốn ảnh.
2. **Phía RTL/HLS.** Tối ưu SDH trước, sau đó đo hai bộ Intra–TQ dùng chung RAM và bộ điều phối. Điều kiện nghiệm thu gồm kết quả đúng từng byte, khoảng nhận CTU khi chạy liên tục, tài nguyên và timing sau định tuyến.
3. **Phía model.** Đã đề nghị Hội cùng đo số lượt TU lớn có thể dừng sớm. Đề xuất kiểm tra nhánh cận ở cấp mode trước khi thay đổi thuật toán tìm kiếm. Nếu kết quả chọn mode thay đổi, cần đánh giá lại BD-rate và tải xử lý trước khi cập nhật chuẩn.

## Nguồn số liệu

Mã RTL và bộ đo tại [379a4d1](https://github.com/ngvanhoi/edabk-hevc/commit/379a4d16adcec6d07a1c8d51f79efb8143cc59ea). Các bảng dùng số liệu ngày 28/12/2026 từ [thời gian CPU](https://github.com/ngvanhoi/edabk-hevc/blob/379a4d16adcec6d07a1c8d51f79efb8143cc59ea/docs/reports/data/issue-18-system/stages.csv), [chu kỳ RTL](https://github.com/ngvanhoi/edabk-hevc/blob/379a4d16adcec6d07a1c8d51f79efb8143cc59ea/docs/reports/data/issue-18-system/trace.csv) và [so sánh P0](https://github.com/ngvanhoi/edabk-hevc/blob/379a4d16adcec6d07a1c8d51f79efb8143cc59ea/docs/reports/issue-18-p0.md).

**Tài liệu đối chiếu** · [Đặc tả Gen 2.2](https://github.com/ngvanhoi/edabk-hevc/blob/7400f1b9630764537bb9052fdecd59f617ce21b7/docs/PROJECT_SPEC.md) · [A/B và chất lượng #46](https://github.com/ngvanhoi/edabk-hevc/blob/7400f1b9630764537bb9052fdecd59f617ce21b7/docs/reports/issue-46-parallel-rdoq-ts-lut.md) · [Tải 4K #47](https://github.com/ngvanhoi/edabk-hevc/blob/7400f1b9630764537bb9052fdecd59f617ce21b7/docs/reports/issue-47-worst-case-bin-budget-signoff.md) · [Số đo gốc](https://github.com/ngvanhoi/edabk-hevc/blob/379a4d16adcec6d07a1c8d51f79efb8143cc59ea/docs/reports/issue-18-system.md) · [Thử nghiệm SDH](https://github.com/ngvanhoi/edabk-hevc/issues/64) · [Đề xuất với Hội](https://github.com/ngvanhoi/edabk-hevc/issues/65#issuecomment-8144558023) · [Ghép hai bộ](https://github.com/ngvanhoi/edabk-hevc/issues/66).
