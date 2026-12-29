# HEVC All-Intra Gen 2.2 • Chốt thuật toán và phân tích thời gian xử lý

**Nguyễn Bá Đức · 29/12/2026** · Đo CPU và các khối RTL ngày 28/12. Bổ sung đo khối phân chia CU và kiểm tra điều kiện dừng sớm ngày 29/12.

**Đề xuất chốt** [Gen 2.2 `fast` tại 7400f1b](https://github.com/ngvanhoi/edabk-hevc/commit/7400f1b9630764537bb9052fdecd59f617ce21b7) cho một vùng mã hóa độc lập (tile). Giữ Gradient10 để lọc hướng dự đoán, Full RDO để thử kỹ các hướng lọt vào vòng cuối, DirectParallelRdoq để lượng tử hóa và quy hoạch động để chọn cách chia khối.

- **Thời gian tập trung ở đâu?** Trên CPU, riêng việc thử các khối biến đổi chiếm **51,58/88,01 ms mỗi khung (58,61%)** ở RaceHorses 416×240, QP 32. Trong mô phỏng RTL một vùng giữa ảnh, riêng bước ẩn bit dấu chiếm **23,02%** số chu kỳ dự đoán và biến đổi thử. Ưu tiên tối ưu bước này.
- **Quy hoạch động giúp gì?** Mỗi khối cha dùng lại kết quả của bốn khối con để quyết định giữ hay chia. Khối phần cứng tổng hợp kết quả và xuất danh sách khối biến đổi đã khớp C++ trên **896/896 CTU**. Công việc tạo ra các kết quả đầu vào vẫn phải thực hiện.
- **Có thể dừng thử sớm không?** Điều kiện chỉ dựa vào sai số tích lũy chưa loại được lượt nào trong **576 ứng viên** đủ điều kiện. Đề xuất giữ nguyên thuật toán tìm mode trong bản bàn giao. Chưa có số đo tốc độ toàn bộ encoder Gen 2.2 trên FPGA.

## 1. Một khung hình được mã hóa thế nào?

Mỗi khung hình được chia thành các ô lớn **CTU** tối đa 64×64 điểm ảnh. Trong một CTU, bộ mã hóa quyết định **khối nào giữ nguyên hoặc chia nhỏ** (CU), **dự đoán từng vùng theo cách nào** (PU và mode) và **biến đổi phần sai lệch trên khối nào** (TU). Nhiều cách có thể được thử trên cùng một vùng. Vì thế 1.507 lượt thử TU trên một ảnh 64×64 không có nghĩa là ảnh cuối chứa 1.507 TU.

Theo sơ đồ từ trên xuống, vòng quay lại từ bước so sánh chi phí cho biết phần việc phải lặp. Quy hoạch động nằm ở bước quyết định cây CU sau khi đã có chi phí từng phương án.

```mermaid
flowchart TD
    DMA["DDR → AXI DMA<br/>Bộ đệm CTU gốc"] --> PRE["Phân tích Gradient10<br/>Chấm nhanh 7 mode cơ sở"]
    PRE --> CTRL["Xếp hạng mode<br/>Điều phối cây CU/TU"]
    CTRL -->|Ứng viên| TQ["Intra–TQ<br/>Dự đoán và biến đổi<br/>RDOQ và tái tạo thử"]
    DMA -->|Mẫu gốc| TQ
    TQ -->|Hệ số và pixel| RD["So sánh chi phí RDO<br/>Độ méo và bit ước lượng"]
    RD -->|Thử tiếp| CTRL
    RD -->|Chốt phương án| BEST["Quy hoạch động trên cây CU<br/>Chọn TU, hệ số và pixel<br/>Kiểm tra giới hạn bin"]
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


## 2. Profiling • Thời gian tiêu tốn ở đâu?

### 2.1. Thiết lập thí nghiệm và cách đọc số đo

**Mỗi phép đo trả lời một câu hỏi riêng.** CPU đo thời gian thật của chương trình. XSim đếm số nhịp đồng hồ của mạch mô phỏng. Ví dụ, cùng QP 32, phép đo CPU xử lý 8 khung hoàn chỉnh, còn phép đo Intra–TQ chỉ phát lại các lệnh thử cho một ảnh 64×64. Không dùng hai số này để tính hệ số tăng tốc CPU → FPGA.

| Muốn biết điều gì? | Dữ liệu và thiết lập | Bắt đầu và kết thúc đo |
|---|---|---|
| Chương trình C++ chạy nhanh đến đâu? | RaceHorses, 6 cấu hình ở bảng 2.2. Windows, Core i7-14700K, MinGW GCC 13.2, CMake Release `-O3`. | Từ lúc chạy chương trình đến khi thoát, gồm đọc và ghi tệp. Chạy làm nóng 1 lần, lấy trung vị 3 lần tiếp theo. |
| Hàm nào tốn thời gian? | Cùng dữ liệu, thêm đồng hồ vào bản C++ riêng. Dùng một bản khác để đếm lượt gọi. | Chạy mỗi bản 1 lần. Tính từ lúc vào đến lúc ra khỏi `encodeFrame`, chia cho số khung. Tách thời gian hàm con khi cộng các dòng chi tiết. |
| Mạch thử từng phương án tốn bao nhiêu nhịp? | XSim 2024.2, bốn ảnh 64×64 độc lập, QP 32, bộ biến đổi 4 đường. CPU chuẩn bị dữ liệu và lệnh. | Đếm riêng từng khối. Đầu ra ảnh phải chờ 1 trong 5 nhịp, đầu ra hệ số chờ 2 trong 7 nhịp. Có thêm đối chứng luôn sẵn sàng. |
| Mạch chọn cây CU mất bao lâu? | XSim 2024.2, 4 QP × 8 khung 416×240. Nạp sẵn chi phí C++ của từng CTU. RAM đọc sau 1 nhịp. | Từ cạnh nhận `ap_start` đến cạnh báo `ap_done`, gồm xuất danh sách TU. Loại thời gian chuẩn bị chi phí, reset và kiểm tra giới hạn bin. Xem mục 3. |

**Cấu hình chung.** HEVC Main 8-bit 4:2:0, All-Intra (mỗi khung tự mã hóa), `encoder_intra_main.cfg --mode=fast`. Lấy các khung đầu của RaceHorses, nguồn 30 hình/s. QP điều khiển mức lượng tử hóa, QP cao thường giữ ít chi tiết hơn. Mặc định dùng 1 tile. Phép đo 2 tile chia thành hai cột đều theo lưới CTU, mỗi tile một slice và tắt lọc qua biên tile.

**Đơn vị.** Một chu kỳ là một nhịp đồng hồ. Ở xung **giả định 250 MHz**, một nhịp dài 4 ns, nên `ms = chu kỳ / 250.000`. P95 là ngưỡng mà ít nhất 95% số CTU trong phép đo có giá trị nhỏ hơn hoặc bằng. Các tỷ lệ dùng số gốc trước khi làm tròn.

### 2.2. CPU • Mất bao lâu để mã hóa một khung?

Bảng dùng bản Release không gắn đồng hồ bên trong. Đọc theo từng hàng, lấy thời gian cả lượt chia số khung. Ví dụ, 607,63 / 8 = **75,95 ms/khung**, tương đương **13,17 khung/s**. Cột cuối lấy từ bản đếm để giải thích lượng việc.

| Kích thước | QP | Tile | Khung | CTU cả lượt | Cả lượt (ms) | ms/khung | Khung/s | Lượt thử TU/CTU |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| 416×240 | 22 | 1 | 8 | 224 | 840,46 | 105,06 | 9,52 | 1.285 |
| 416×240 | 27 | 1 | 8 | 224 | 806,26 | 100,78 | 9,92 | 1.255 |
| **416×240** | **32** | **1** | **8** | **224** | **607,63** | **75,95** | **13,17** | **1.203** |
| 416×240 | 37 | 1 | 8 | 224 | 501,31 | 62,66 | 15,96 | 1.095 |
| 832×480 | 32 | 1 | 4 | 416 | 1.159,68 | 289,92 | 3,45 | 1.189 |
| 832×480 | 32 | 2 | 4 | 416 | 1.267,39 | 316,85 | 3,16 | 1.190 |

Ở 416×240, QP tăng từ 22 lên 37 đi kèm ít lượt thử TU hơn và thời gian giảm gần 40%. Ở 832×480, chia hai tile chưa giúp bản CPU này chạy nhanh hơn. Phép đo chưa kiểm tra hai nhân FPGA chạy song song.

**Kiểm tra đúng.** Cả 6 cấu hình cho cùng bitstream và ảnh tái tạo giữa bản Release, bản đếm và bản gắn đồng hồ. Ảnh do HM 20.0 giải mã khớp ảnh tái tạo.

### 2.3. CPU • Trong một khung, bước nào tốn nhất?

Cố định dòng in đậm ở bảng trên. Bản gắn đồng hồ đo được 704,0978 ms trong `encodeFrame` cho 8 khung, tức **88,012 ms/khung**. Việc ghi thời gian cho rất nhiều lần gọi hàm có chi phí riêng. Vì vậy 88,012 ms và 75,95 ms thuộc hai lần chạy khác nhau. Dùng **88,012 ms** làm mẫu số chung cho cả hai bảng dưới.

| Công đoạn | Công việc thực hiện | ms/khung | % cả khung |
|---|---|---:|---:|
| **Intra** | **Tìm hướng dự đoán, thử TU, chọn cách chia** | **83,481** | **94,85%** |
| Lọc biên | Giảm vết nối giữa các khối | 0,413 | 0,47% |
| Chọn SAO và chạy CABAC | Chọn cách bù sai số, ghi cú pháp và hệ số | 3,756 | 4,27% |
| Áp dụng SAO | Bù sai số cho ảnh tái tạo | 0,248 | 0,28% |
| Điều phối khác | Phần còn lại của `encodeFrame` | 0,115 | 0,13% |

**Trong 83,481 ms Intra, phần nào có thể tối ưu?** Bảng sau phân rã riêng dòng đầu. Các dòng đã tách thời gian hàm con để mỗi phần chỉ được tính một lần. Ví dụ, 24,488 ms lượng tử hóa đã được trừ khỏi biến đổi thuận.

| Việc trong Intra | Ý nghĩa | ms/khung | % cả khung |
|---|---|---:|---:|
| Phân tích trước | Đo hướng và độ phù hợp trên mẫu gốc | 14,130 | 16,05% |
| Xếp hạng sơ bộ | Lọc các hướng để thử kỹ | 2,875 | 3,27% |
| Thử TU | Dự đoán, tính sai lệch, tái tạo và việc còn lại trong hàm thử | 13,739 | 15,61% |
| Thử TU | Biến đổi sai lệch thành hệ số | 7,656 | 8,70% |
| **Thử TU** | **Quét và chọn mức lượng tử cho hệ số (RDOQ)** | **24,488** | **27,82%** |
| Thử TU | Biến đổi ngược để đánh giá ảnh sau mã hóa | 5,699 | 6,48% |
| Ước lượng bit | Dự tính số bit của từng phương án | 9,107 | 10,35% |
| Điều phối Intra | Tìm mode và các phần còn lại | 5,787 | 6,58% |

**Bốn dòng thử TU chiếm 51,58 ms/khung (58,61%).** Có 269.423 lượt thử trên 224 CTU, trung bình 1.203 lượt/CTU, P95 là 1.525. Sau bước quét, 203.286 lượt cần xử lý RDOQ tiếp. 24,55% còn lại thoát sớm nhưng vẫn tốn công chuẩn bị và quét. Đây là lý do cần xem cả số lượt thử lẫn chi phí mỗi lượt.

### 2.4. Mô phỏng RTL • Khối nào chiếm nhiều chu kỳ?

Bốn ảnh bên dưới đều có kích thước 64×64 và được mã hóa độc lập. Hai ảnh thật cắt từ khung đầu RaceHorses 416×240, tọa độ tính từ góc trên trái. Ảnh tổng hợp có hoa văn dùng để lặp lại phép thử, ảnh phẳng có mọi mẫu bằng 128. **Intra–TQ** gồm dự đoán, biến đổi, lượng tử hóa và tái tạo thử. **CABAC** ghi kết quả đã chọn.

Đọc ngang để so từng khối với cùng đầu vào. Ví dụ, vùng giữa cần 2.020.861 / 721.478 ≈ **2,80 lần** số chu kỳ của phân tích trước. Các khối chạy trong các phép đo riêng, nên không cộng các cột để suy ra tốc độ toàn hệ thống.

| Ảnh đầu vào | Lượt thử TU | Phân tích trước (nhịp) | Intra–TQ tuần tự (nhịp) | Intra–TQ (ms ở 250 MHz) | CABAC cuối (nhịp) |
|---|---:|---:|---:|---:|---:|
| **Vùng giữa (176, 88)** | **1.507** | **721.478** | **2.020.861** | **8,083** | **7.667** |
| Góc trái (0, 0) | 1.493 | 715.766 | 1.896.616 | 7,586 | 7.009 |
| Hoa văn tổng hợp | 1.678 | 698.219 | 2.627.951 | 10,512 | 17.583 |
| Ảnh phẳng | 48 | 126.599 | 109.856 | 0,439 | 249 |

Hai vùng thật cho tỷ lệ Intra–TQ/phân tích trước **2,65–2,80 lần**. Ảnh phẳng chỉ thử 48 TU, khi đó phân tích trước lại tốn nhiều nhịp hơn. Kết quả khớp **4.726/4.726** lượt TU và HM 20.0 giải mã khớp cả 4 ảnh.

**Trong 2.020.861 nhịp của vùng giữa, khâu nào nên sửa trước?** Bảng dưới chia tổng thời gian thành các phần tách rời. RUN là giai đoạn tính chính của RDOQ. Bước ẩn bit dấu (SDH) dùng tính chẵn lẻ của nhóm hệ số để bớt truyền một bit dấu khi đủ điều kiện.

| Phần việc của Intra–TQ | Nhịp | ms ở 250 MHz | % Intra–TQ |
|---|---:|---:|---:|
| **RUN · Ẩn bit dấu (SDH)** | **465.263** | **1,861** | **23,02%** |
| RUN · Quét, chuẩn bị, chọn mức và ghi hệ số | 416.485 | 1,666 | 20,61% |
| RUN · Phần chưa tách chi tiết | 342.629 | 1,371 | 16,95% |
| Ngoài RUN · Các bước còn lại và thời gian chờ ngoài RUN | 796.484 | 3,186 | 39,41% |
| **Tổng** | **2.020.861** | **8,083** | **100%** |

Ba dòng RUN cộng lại bằng 1.224.377 nhịp. Vì vậy SDH chiếm **38,00% của RUN** và **23,02% của Intra–TQ**. Ở góc trái, tỷ lệ sau là 20,10%. Nếu giảm một nửa số nhịp SDH trong vùng giữa, giữ nguyên phần còn lại, sẽ tiết kiệm khoảng 0,931 ms, tức 11,5% Intra–TQ. Đây là ước tính để chọn việc ưu tiên.

**Cỡ TU nào tốn nhiều nhịp?** Vẫn dùng vùng giữa nhưng nhóm theo kích thước. Ví dụ, chỉ có 16 lượt 32×32 mà chiếm 23,35% tổng số nhịp. Mỗi dòng đã bao gồm SDH tương ứng.

| Cỡ TU | Lượt thử | Nhịp xử lý TU | Nhịp/lượt, trung bình | % Intra–TQ |
|---|---:|---:|---:|---:|
| 4×4 | 1.027 | 392.228 | 382 | 19,41% |
| 8×8 | 352 | 487.921 | 1.386 | 24,14% |
| 16×16 | 112 | 667.409 | 5.959 | 33,03% |
| 32×32 | 16 | 471.791 | 29.487 | 23,35% |

Hai cỡ lớn chiếm **128/1.507 lượt (8,5%)** và **1.139.200 nhịp (56,4%)**. Còn 1.512 nhịp ngoài các lượt TU. Tỷ trọng 56,4% cho thấy nơi tiêu tốn thời gian. Mục 3.4 kiểm tra cụ thể có thể bỏ được bao nhiêu việc.

### 2.5. Thay đổi kiến trúc giúp được bao nhiêu?

XSim xử lý cùng 1.678 lượt TU của ảnh hoa văn tổng hợp 64×64, QP 32. Ví dụ, hai bộ độc lập giảm 39,26% chu kỳ so với một bộ tuần tự. Đây là mức giảm riêng của khâu Intra–TQ khi phần mềm đã chuẩn bị lệnh.

| Cấu hình Intra–TQ | Chu kỳ | ms tại 250 MHz | Giảm so với tuần tự |
|---|---:|---:|---:|
| Một bộ tuần tự | 2.627.951 | 10,512 | Mốc so sánh |
| Một bộ xử lý gối đầu các TU (pipeline) | 2.402.946 | 9,612 | 8,56% |
| Hai bộ độc lập | 1.596.248 | 6,385 | 39,26% |

Khi giữ một bộ tuần tự và cho cả hai đầu ra luôn sẵn sàng, số nhịp giảm từ 2.627.951 xuống 2.573.173 (**2,08%**). Trên ảnh này, hai bộ chạy song song đem lại mức giảm lớn hơn. Cần đo lại khi ghép bộ nhớ và điều phối thật.

## 3. Quy hoạch động giúp gì cho thuật toán?

### 3.1. Dùng lại kết quả của bốn khối con

Một vùng phẳng thường có thể giữ thành một CU lớn để tiết kiệm bit mô tả. Vùng nhiều chi tiết có thể lợi hơn khi chia nhỏ để giảm sai số dự đoán. **Quy hoạch động (DP) giải quyết quyết định giữ hay chia ở từng mức kích thước.** Nó cho phép một CU con chọn chia tiếp trong khi ba CU cùng cấp vẫn được giữ nguyên.

Với một CTU đầy đủ và CU nhỏ nhất 8×8, nếu chỉ xét hình dạng cây, mỗi nút có một cách giữ hoặc phối hợp các cách chia của bốn con. Đặt `N(8) = 1` và `N(s) = 1 + N(s/2)⁴`. Bảng minh họa số cây tăng nhanh thế nào, ví dụ một CU 32×32 có 1 + 2⁴ = 17 cách.

| Cỡ CU | Số hình dạng cây có thể có tại một CU | Số vị trí ở cấp này trong CTU 64×64 | Công việc từ dưới lên |
|---|---:|---:|---|
| 8×8 | 1 | 64 | Nhận chi phí của từng khối nhỏ nhất |
| 16×16 | 2 | 16 | So giữ nguyên với bốn kết quả 8×8 |
| 32×32 | 17 | 4 | Dùng lại bốn kết quả 16×16 đã chọn |
| 64×64 | 83.522 | 1 | Dùng lại bốn kết quả 32×32, chốt cây |

**Ý nghĩa cho phần cứng.** Với bảng chi phí đầu vào đã có, [`partition.cpp`](https://github.com/ngvanhoi/edabk-hevc/blob/cdf255db5b2fa29b429b0c7704f9a54d639f7077/hls/encoder/partition.cpp) dùng **85 vị trí** (64 + 16 + 4 + 1) và tối đa **21 quyết định giữ/chia** (16 + 4 + 1). Mỗi vị trí lưu số bit ước lượng, độ méo và quyết định. Sau khi xử lý tới gốc, mạch đi theo các nhánh thắng để xuất danh sách TU. Số 83.522 là số cây lý thuyết trước ràng buộc, chưa kể mode. C++ đã có xử lý theo cây và cắt nhánh. Không thể lấy 83.522 / 85 làm hệ số tăng tốc hay coi 85 vị trí là 85 chu kỳ.

### 3.2. Ví dụ tính quyết định cho một CU 32×32

Điểm `J = D + λ × R` càng nhỏ càng tốt. `D` là tổng bình phương sai số giữa ảnh gốc và ảnh tái tạo, `R` là số bit ước lượng, `λ` là hệ số đổi chi phí bit sang điểm theo QP. Ví dụ dưới dùng **số minh họa** với λ = 2. Khi giữ nguyên, R đã gồm tín hiệu không chia. Khi chia, cộng thêm 10 bit minh họa cho phần báo chia.

| Phương án | D | R (bit) | Điểm J |
|---|---:|---:|---:|
| Giữ CU 32×32 | 800 | 100 | 800 + 2 × 100 = 1.000 |
| Chia, dùng kết quả tốt nhất của bốn con | 150 + 130 + 160 + 140 = 580 | 25 + 25 + 25 + 25 + 10 = 110 | 580 + 2 × 110 = **800** |

**Chọn chia** vì giảm 220 đơn vị sai số, trong khi 10 bit tăng thêm chỉ tốn 20 điểm. Nút cha nhận cặp **(D = 580, R = 110)** cùng quyết định chia. Nếu tổng D của bốn con là 790, chi phí chia sẽ là 1.010 và ta giữ khối lớn.

Trong mã thực, mạch cộng riêng D và R rồi tính chi phí bằng số học cố định Q16 ở nút cha để tránh cộng dồn sai số làm tròn. Khi bằng điểm thì giữ nguyên. Khối vượt biên ảnh phải chia theo quy tắc của model. Nhánh mà C++ đã loại được đánh dấu để bỏ qua.

**Điều kiện dùng lại kết quả.** Các khối sau có thể sử dụng mẫu biên tái tạo và mode lân cận do khối trước tạo ra. Cùng tọa độ và kích thước nhưng biên khác nhau có thể cho chi phí khác nhau. Vì vậy DP ở đây chọn trên các phương án đã được đánh giá đúng ngữ cảnh. Chưa có cơ sở để tuyên bố tối ưu toàn cục mọi mode, hoặc dùng lại một chi phí cho mọi trạng thái biên.

### 3.3. Thời gian thực hiện quy hoạch động trên RTL

Mỗi QP lấy 8 khung đầu RaceHorses 416×240, 1 tile, 7 × 4 CTU/khung kể cả biên. Ghi chi phí từ C++ trước khi áp giới hạn bin. XSim phát lại từng CTU trên RTL do HLS sinh. Bảng đo **tổng hợp cây và xuất danh sách TU**. Ví dụ ở QP 32, trung bình 3.047,40 nhịp tương ứng 12,19 µs nếu đạt 250 MHz, trong khi P95 là 4.440 nhịp.

| QP | CTU khớp | Ít nhất (nhịp) | Trung bình (nhịp/CTU) | P95 (nhịp) | Nhiều nhất (nhịp) | Trung bình (µs ở 250 MHz) |
|---|---:|---:|---:|---:|---:|---:|
| 22 | 224/224 | 601 | 3.183,76 | 4.670 | 4.885 | 12,74 |
| 27 | 224/224 | 601 | 3.127,86 | 4.649 | 4.849 | 12,51 |
| **32** | **224/224** | **620** | **3.047,40** | **4.440** | **4.667** | **12,19** |
| 37 | 224/224 | 701 | 2.809,08 | 4.416 | 4.837 | 11,24 |

**Kiểm tra đúng trên 896 CTU.** So số bit ước lượng, độ méo, số lượng, vị trí, kích thước và thứ tự TU với C++. Cả bốn lần chạy có bộ đếm đều giữ nguyên từng byte của bitstream và ảnh tái tạo so với Release. XSim chỉ kiểm tra khối chọn cây. Chưa có phép đo đối chứng duyệt mọi cây để kết luận DP tăng tốc bao nhiêu lần.

### 3.4. Có thể giảm số lượt thử TU bằng cách dừng sớm không?

**Quy hoạch động dùng lại kết quả đã tính. Nhánh cận tìm cơ hội bỏ phần chưa tính.** [`FlatEncCu.cpp`](https://github.com/ngvanhoi/edabk-hevc/blob/7400f1b9630764537bb9052fdecd59f617ce21b7/source/Lib/EncoderLib/FlatEncCu.cpp#L979-L987) đã dừng nhánh chia CU khi chi phí tích lũy không thể thắng phương án giữ nguyên hợp lệ. Phép thử mới đặt bộ đếm trong [vòng đánh giá mode luma](https://github.com/ngvanhoi/edabk-hevc/blob/7400f1b9630764537bb9052fdecd59f617ce21b7/source/Lib/EncoderLib/IntraRdoSearch.cpp#L688-L735).

1. Chỉ xét ứng viên cho thành phần độ sáng (luma) có nhiều TU và đã có một mode trước đó làm mốc so sánh. Sau TU cuối không còn việc để bỏ.
2. Sau mỗi TU chưa phải cuối, giả sử các TU còn lại hoàn hảo và toàn bộ bit đều miễn phí. Khi đó `J_min = D đã tích lũy` là cận dưới vì sai số và chi phí bit đều không âm. Nếu cận này lớn hơn điểm tốt nhất hiện có, ứng viên chắc chắn thua.
3. Để kiểm chứng, chỉ ghi nhận lần đầu thỏa điều kiện rồi vẫn tính đến hết. Không thay đổi quyết định của C++. Đồng thời đếm toàn bộ TU sau TU đầu để biết trần lý thuyết nếu mọi ứng viên đủ điều kiện đều dừng ngay.

**Đọc bảng theo từng QP trên cùng 8 khung như mục 3.3.** Ví dụ ở QP 32 có 144 ứng viên đủ điều kiện. Tối đa 432 TU nằm sau TU đầu của các ứng viên đó. Cận dưới không vượt điểm tốt nhất kịp lúc ở bất kỳ ứng viên nào.

| QP | Tổng lượt thử TU | Ứng viên đủ điều kiện | Ứng viên thỏa cận | TU có thể bỏ theo cận | Trần số TU sau TU đầu |
|---|---:|---:|---:|---:|---:|
| 22 | 287.925 | 144 | 0 | 0 | 432 |
| 27 | 281.064 | 144 | 0 | 0 | 432 |
| 32 | 269.423 | 144 | 0 | 0 | 432 |
| 37 | 245.217 | 144 | 0 | 0 | 432 |
| **Tổng** | **1.083.629** | **576** | **0** | **0** | **1.728** |

**Kết luận cho #65.** Ngay cả giả định bỏ mọi TU sau TU đầu ở các ứng viên trên cũng chỉ bao phủ 1.728 / 1.083.629 = **0,16% số lượt**, tương ứng 1.769.472 / 59.361.824 = **2,98% số mẫu TU** vì các TU này có kích thước lớn. Với cận đang thử, số mẫu bỏ được bằng **0**. Các tỷ lệ này không đo phần trăm chu kỳ tiết kiệm. Kết quả giới hạn ở clip, QP và vị trí đặt điều kiện trên. Giữ nguyên mã tìm mode, ưu tiên tìm cơ hội giảm việc trước TU đầu và kiểm chứng trên nhiều clip.

## 4. Đề xuất chốt thuật toán để triển khai

### 4.1. Tìm kiếm và quy hoạch động bổ sung cho nhau thế nào?

Mỗi hàng trả lời một quyết định trong encoder. Ví dụ, Gradient10 chọn hướng để thử, sau đó DP dùng kết quả thử để chọn cây. Các số issue trong báo cáo thuộc [ngvanhoi/edabk-hevc](https://github.com/ngvanhoi/edabk-hevc/issues).

| Phương pháp | Áp dụng ở đâu? | Lợi ích và giới hạn | Đề xuất |
|---|---|---|---|
| Tìm kiếm toàn bộ (Full35) | Chấm 35 mode luma ở bước sàng lọc sơ bộ. | Tạo mốc so sánh rõ ràng nhưng cần tính nhiều dự đoán và SATD. Chỉ các mode lọt Top-K mới vào Full RDO. | Giữ làm đối chứng. |
| Tìm kiếm phân cấp (Hierarchical10) | Tìm hướng theo từng mức từ thô đến tinh. | Giảm tải SATD, nhưng nếu bỏ lỡ hướng tốt ở mức thô thì các bước sau khó lấy lại. Thử nghiệm #29 cho thấy chi phí bitrate cao. | Chưa chọn cho RTL. |
| Tìm kiếm theo gradient (Gradient10) | Chấm 7 mode cơ sở, bổ sung tối đa 3 mode từ lân cận, giữ 2 hoặc 3 mode cho Full RDO. | Giới hạn số ứng viên và có thể tính trước phần lớn SATD. Vẫn cần biên tái tạo cho Full RDO. | **Chốt làm chuẩn Gen 2.2.** |
| Quy hoạch động trên cây (Tree DP) | Chọn giữ hoặc chia CU từ 8×8 lên 64×64. | Dùng lại kết quả tại 85 vị trí với đúng ngữ cảnh. RTL khớp C++ trên 896 CTU. | **Giữ bộ chọn cây hiện có.** |
| Nhánh cận (Branch and Bound) | Dừng sớm khi chi phí tối thiểu đã vượt phương án tốt nhất. | C++ đã áp dụng ở cấp CU. Cận chỉ dùng sai số sau từng TU không loại được ứng viên nào trong 576 trường hợp. | Giữ cắt nhánh CU, chưa thêm điều kiện mới ở cấp mode. |

#### Bằng chứng chọn hướng dự đoán

Trong [thử nghiệm #29](https://github.com/ngvanhoi/edabk-hevc/blob/7400f1b9630764537bb9052fdecd59f617ce21b7/docs/reports/issue-29-rmd-search.md), nhóm so sánh các cách sàng lọc trên `quick_9f`, một tile, 4 clip. SATD đo độ lớn sai lệch sau biến đổi để xếp hạng nhanh. Tải SATD là số mẫu xử lý trung bình mỗi CTU ở QP 32. BD-Y là mức tăng bitrate để đạt cùng chất lượng luma so với `exact`, tính trên QP 22/27/32/37. Đây là số đo khi chọn thuật toán cho Gen 2.1, tách riêng với profiling Gen 2.2 ở mục 2.

| Thuật toán sàng lọc | Số mode trung bình/PU | Mẫu SATD/CTU | BD-Y so với `exact` |
|---|---:|---:|---:|
| Full35 | 35,00 | 538.071 | +4,28% |
| Hierarchical10 | 7,54 | 114.639 | +9,65% |
| Gradient12 | 9,80 | 149.424 | +4,12% |
| **Gradient10** | **7,92** | **120.069** | **+4,21%** |

Gradient10 giảm **77,7%** mẫu SATD so với Full35. Hierarchical10 tiết kiệm thêm 5.430 mẫu/CTU so với Gradient10 nhưng BD-Y cao hơn 5,44 điểm phần trăm. Gradient12 cải thiện 0,09 điểm phần trăm so với Gradient10, đổi lại cần thêm 29.355 mẫu/CTU. Tỷ lệ giảm mẫu SATD không thể quy đổi trực tiếp thành tỷ lệ tăng FPS.

### 4.2. Cấu hình bàn giao cho RTL/HLS

RDO là cách chọn phương án cân bằng độ méo ảnh và lượng bit. RDOQ áp dụng nguyên tắc đó khi lượng tử hóa hệ số. Bảng dưới nêu những quyết định RTL cần tái hiện. Ví dụ, ở bước chọn mode luma, khối dự đoán (PU) 8×8 giữ 3 ứng viên cho Full RDO, còn các cỡ khác giữ 2.

| Quyết định | Đề xuất triển khai |
|---|---|
| Phiên bản chuẩn | `gen2.2-tq-opt` tại [7400f1b](https://github.com/ngvanhoi/edabk-hevc/commit/7400f1b9630764537bb9052fdecd59f617ce21b7), All-Intra Main 8-bit 4:2:0, CTU tối đa 64×64, QP 0–51. Đầu tiên tích hợp 1 tile. |
| Dự đoán luma | Gradient10. Phân tích luma gốc trong CTU, lấy Planar, DC và 5 hướng góc. Lưu 7 điểm SATD cho mỗi PU hợp lệ. Thêm tối đa 3 mode dự đoán từ lân cận (MPM) còn thiếu, xếp theo chi phí cố định Q12, giữ thứ tự khi bằng điểm. |
| Chọn mode và chia khối | Dùng biên tái tạo khi thử Full RDO. Giữ 3 mode cho PU 8×8 và 2 mode cho cỡ khác. Giữ nguyên cách so chi phí méo và bit ước lượng, lưu và phục hồi trạng thái khi đổi ứng viên, quyết định cây CU/TU và chroma theo model. |
| Transform và Quant | DCT/DST số nguyên, TU 4×4 đến 32×32. DirectParallelRdoq theo nhóm 16 hệ số, giữ Sign Data Hiding (SDH). Chỉ thử TransformSkip 4×4 cho phương án thắng đủ điều kiện. Bỏ qua nếu CBF bằng 0. Riêng luma cần bước nhảy cực đại giữa các mẫu kề nhau đạt 64. |
| Tái tạo và đầu ra | Ghi đúng mẫu tham chiếu. Giới hạn 24.576 ký hiệu nhị phân (bin) mỗi CTU, trong đó dành 128 bin cho phần SAO và kết thúc. Giữ thứ tự lọc biên, quyết định SAO, CABAC và tái tạo SAO của luồng một lượt. Khi dùng 2 tile độc lập, cấu hình đề xuất là 2x1-lf0-s3. |
| Có thể tối ưu ngay | Chia RAM, pipeline, gộp vòng quét SDH, điều phối các TU độc lập. Đối chiếu từng cấp với model trước khi ghép. |
| Chưa đưa vào bản chuẩn | Sàng mode bằng DZQ, đổi SATD sang SAD, giảm Top-K hoặc tỉa TU làm thay đổi quyết định. Nếu chứng minh được dừng sớm bảo toàn kết quả thì đo lại và kiểm chứng trước khi hợp nhất. |

**Vì sao chọn cấu hình này?** Trong thử nghiệm quick_9f của #46, dò mode bằng lượng tử vùng chết (DZQ) giảm 94,2% số lượt RDOQ nhưng làm tăng số lượt TU và tăng BD-Y 4,20–4,69% so với FullRdoq. BD-Y là thay đổi bitrate tại cùng chất lượng luma. Bản trực tiếp đầu tiên chỉ tăng 0,3441% trên cùng phép thử.

Trong benchmark full_90f tại `ce8047a`, cấu hình Gen 2.2 hai tile, tắt lọc qua biên, giảm 21,3% lượt TU và 17,8% lượt RDOQ trung bình trên CTU so với Gen 2.1. BD-Y tăng 0,1411% so với Gen 2.1 và tăng 5,5219% so với HM 20.0, trong ngưỡng dự án 5,6%. Đây là kết quả CI có trước mốc bàn giao 7400f1b. Cần chạy lại nếu nghiệm thu chất lượng trên đúng SHA cuối hoặc cấu hình mỗi tile một slice.

## 5. Khoảng cách đến mục tiêu 4K60 và việc cần chốt

Nhóm có thể bắt đầu triển khai từng khối theo cùng một chuẩn. Để xác nhận 4K60, cần đo thông lượng khi chạy liên tục. Với 2.040 CTU/frame, 60 frame/s và hai nhân 250 MHz cân bằng, mỗi nhân phải nhận một CTU mới sau trung bình **4.085 chu kỳ**, xấp xỉ **16,34 µs**. Đặc tả HW-03 còn nêu mốc thiết kế tham khảo 2.500 chu kỳ/CTU. Cần thống nhất mức dự phòng khi nghiệm thu.

Ở QP 22, bộ đếm trên 4 frame 4K ghép cho 76.790 mẫu TU/CTU. Giả sử mỗi mẫu chỉ qua một lần, 16 mẫu/chu kỳ cần 4.799 chu kỳ ngay cả khi không chờ RAM. Để vừa ngân sách cần tối thiểu 18,80 mẫu/chu kỳ hoặc giảm 14,9% tải nếu giữ 16 mẫu/chu kỳ. Trần 2,98% ở mục 3.4 đo trên tập nhỏ khác. Cần đo lại trên 4K trước khi đánh giá mức đóng góp cho mục tiêu 14,9%.

CABAC trên hai frame nhỏ dùng trung bình 5.839–6.006 chu kỳ/CTU có chặn dữ liệu. Cần đo lại khi luôn sẵn sàng và kiểm tra tải 4K. Bài tự kiểm tra 200 MHz trên ZCU104 thuộc Gen 2. Ở Gen 2.2, 250 MHz là mục tiêu. Một số cổng chưa đạt yêu cầu giữ tín hiệu sau cạnh xung (hold). Chưa có kết quả toàn tile.

Riêng mạch chọn cây ở mục 3.3 có thời gian trung bình dưới 4.085 nhịp nhưng P95 vượt mốc này ở cả bốn QP. Thời gian xử lý một CTU riêng lẻ và khoảng cách giữa hai CTU được nhận liên tiếp là hai đại lượng khác nhau. Cần đo hàng đợi và mức chờ khi chạy liên tục.

**Ba quyết định đề xuất với mentor**

1. **Chuẩn đối chiếu** — Chốt `7400f1b`, một tile và cấu hình mục 4.2. Nghiệm thu theo mode, cây CU/TU, hệ số, mẫu tham chiếu, bitstream và ảnh giải mã.
2. **Phần cứng** — Gộp các lượt tìm hệ số khác 0 đầu, cuối và tính chẵn lẻ trong nhóm 16 hệ số của SDH. Đo lại chu kỳ trên cùng lệnh, sau đó đo hai bộ Intra–TQ dùng chung RAM, tài nguyên và timing sau định tuyến.
3. **Mô hình C++** — Tạm dừng hướng chỉ xét sai số sau TU đầu. Thống kê lượt thử theo cỡ và mode trên nhiều clip, tìm phần có thể loại trước khi biến đổi. Nếu thay đổi kết quả chọn mode, đo lại BD-rate trước khi cập nhật chuẩn.

## 6. Nguồn số liệu và cách kiểm tra lại

- **CPU** — [Chương trình đo](https://github.com/ngvanhoi/edabk-hevc/blob/cdf255db5b2fa29b429b0c7704f9a54d639f7077/hls/encoder/system_cpu.py) · [Thời gian từng lượt](https://github.com/ngvanhoi/edabk-hevc/blob/cdf255db5b2fa29b429b0c7704f9a54d639f7077/docs/reports/data/issue-18-system/runtime.csv) · [Thời gian từng hàm](https://github.com/ngvanhoi/edabk-hevc/blob/cdf255db5b2fa29b429b0c7704f9a54d639f7077/docs/reports/data/issue-18-system/stages.csv) · [Lượt thử và số mẫu](https://github.com/ngvanhoi/edabk-hevc/blob/cdf255db5b2fa29b429b0c7704f9a54d639f7077/docs/reports/data/issue-18-system/workload.csv).
- **RTL** — [Thiết lập XSim](https://github.com/ngvanhoi/edabk-hevc/blob/cdf255db5b2fa29b429b0c7704f9a54d639f7077/hls/encoder/system_rtl.py) · [Phân tích trước](https://github.com/ngvanhoi/edabk-hevc/blob/cdf255db5b2fa29b429b0c7704f9a54d639f7077/docs/reports/data/issue-18-system/pre.csv) · [Intra–TQ và CABAC](https://github.com/ngvanhoi/edabk-hevc/blob/cdf255db5b2fa29b429b0c7704f9a54d639f7077/docs/reports/data/issue-18-system/trace.csv) · [Từng cỡ TU](https://github.com/ngvanhoi/edabk-hevc/blob/cdf255db5b2fa29b429b0c7704f9a54d639f7077/docs/reports/data/issue-18-system/sizes.csv) · [CABAC theo khung](https://github.com/ngvanhoi/edabk-hevc/blob/cdf255db5b2fa29b429b0c7704f9a54d639f7077/docs/reports/data/issue-18-system/entropy.csv) · [Đối chứng kiến trúc](https://github.com/ngvanhoi/edabk-hevc/blob/cdf255db5b2fa29b429b0c7704f9a54d639f7077/docs/reports/issue-18-p0.md).
- **DP và nhánh cận** — [Bộ ghi chi phí và đếm cơ hội dừng](https://github.com/ngvanhoi/edabk-hevc/blob/cdf255db5b2fa29b429b0c7704f9a54d639f7077/hls/encoder/partition_profile.py) · [Testbench XSim](https://github.com/ngvanhoi/edabk-hevc/blob/cdf255db5b2fa29b429b0c7704f9a54d639f7077/hls/encoder/partition_profile_tb.sv) · [Số liệu 4 QP](https://github.com/ngvanhoi/edabk-hevc/blob/cdf255db5b2fa29b429b0c7704f9a54d639f7077/docs/reports/data/issue-18-system/partition.csv). Sau khi chuẩn bị bản Release, RTL của `hls_partition` và kết quả `system_cpu.py`, chạy `python partition_profile.py` trong `hls/encoder` với `HEVC_RACE` trỏ đến cùng tệp 416×240. Kết quả nằm ở `build/system/partition.csv`.

**Tài liệu đối chiếu** · [Đặc tả Gen 2.2](https://github.com/ngvanhoi/edabk-hevc/blob/7400f1b9630764537bb9052fdecd59f617ce21b7/docs/PROJECT_SPEC.md) · [A/B và chất lượng #46](https://github.com/ngvanhoi/edabk-hevc/blob/7400f1b9630764537bb9052fdecd59f617ce21b7/docs/reports/issue-46-parallel-rdoq-ts-lut.md) · [Tải 4K #47](https://github.com/ngvanhoi/edabk-hevc/blob/7400f1b9630764537bb9052fdecd59f617ce21b7/docs/reports/issue-47-worst-case-bin-budget-signoff.md) · [Số đo gốc](https://github.com/ngvanhoi/edabk-hevc/blob/379a4d16adcec6d07a1c8d51f79efb8143cc59ea/docs/reports/issue-18-system.md) · [Thử nghiệm SDH](https://github.com/ngvanhoi/edabk-hevc/issues/64) · [Đề xuất với Hội](https://github.com/ngvanhoi/edabk-hevc/issues/65#issuecomment-8144558023) · [Ghép hai bộ](https://github.com/ngvanhoi/edabk-hevc/issues/66).
