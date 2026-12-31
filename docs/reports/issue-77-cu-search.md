# M2.2 • Chọn mode và cây CU cho HEVC All-Intra

**Nguyễn Bá Đức · 31/12/2026 · [Tiến độ #77](https://github.com/ngvanhoi/edabk-hevc/issues/77)**

Đã nối PreAnalysis với khối chọn mode và nối khối chọn cây CU với RAM tham chiếu giữa các CTU. XSim khớp model khi kiểm tra hai đường này. **M2.2 còn mở** vì host vẫn điều khiển việc thử TU giữa hai đường, cấp dữ liệu ứng viên và sửa CTU vượt giới hạn bin. Chưa chạy phần mới trên ZCU104.

## 1. Phạm vi kiểm chứng

```mermaid
flowchart LR
  Y[Ảnh gốc Y] --> P[PreAnalysis]
  P --> M[RAM bảng và xếp hạng mode]
  H[Host Gen 2.2] -->|Láng giềng, SATD bổ sung và giá bit| M
  M -->|Phát lại mode| T[Host thử Intra và TQ]
  T -->|Ứng viên, giá bit và cờ dừng| S[HLS tính sai số và chọn cây]
  O[Ảnh gốc Y Cb Cr] --> S
  S -->|Trong giới hạn bin| C[RTL xuất CTU trước lọc]
  S -->|Vượt giới hạn| R[Host sửa hệ số và tái tạo]
  R --> C
  C --> B[RAM biên CTU]
  B -->|Phát lại biên| T
```

- Chạy Golden Model [7400f1b](https://github.com/ngvanhoi/edabk-hevc/commit/7400f1b9630764537bb9052fdecd59f617ce21b7) ở chế độ fast, một Tile, 4:2:0 8 bit, một khung mỗi ca. RaceHorses lấy khung đầu ở độ phân giải tương ứng. 64×64 và 128×128 QP 32 lấy góc trên trái từ 416×240. Ảnh phẳng có mọi mẫu bằng 128. Ảnh nhiễu dùng Python 3.10 và hạt giống 311.
- Riêng 64×64 QP 32, RTL PreAnalysis đọc ảnh gốc, mất **716.799 chu kỳ**, ghi đúng 4.774 từ và chuyển trực tiếp sang khối xếp hạng cho 337 PU. Trên toàn bộ 149 CTU, nạp bảng do C++ HLS tạo, so từng bộ ba MPM và thứ tự mode của **37.927 PU**. Mỗi yêu cầu thứ 13 giữ đầu ra thêm 7 nhịp để kiểm tra dữ liệu ổn định.
- RTL chọn cây đọc pixel của các phương án đã thử, tự tính sai số có trọng số, so chi phí giữ/chia và lấy lại vùng thắng khi hủy nhánh. So cả 85 vị trí cây mỗi CTU, số bit Q15, sai số, 259 từ biên và từng từ pixel. Khi bằng điểm, giữ phương án thử trước. Có 1.032 lần dừng xét nhánh theo cận chi phí của model.
- **144 CTU** xuất trực tiếp từ cây thắng. **5 CTU nhiễu** vượt giới hạn bin ở QP 0 và 22. RTL chặn bản chưa sửa, chờ host trả pixel đã sửa. Phát lại mode, biên và pixel hợp lệ vào model. Cả 8 bitstream và ảnh tái tạo khớp bản Release từng byte, HM giải mã khớp 8 ảnh. HM kiểm tra luồng do encoder kết hợp tạo ra.

## 2. Thời gian đo bằng XSim

Đơn vị là **chu kỳ trên một CTU**. Cột xếp hạng cộng thời gian phục vụ PU sau khi đã có bảng, bỏ thời gian cố ý giữ kết quả. Cột chọn cây tính từ nhận việc tới khi có chi phí và quyết định. Cột cả đường tính từ từ biên đầu tiên tới khi chấp nhận CTU, **đã gồm chọn cây**. P95 lấy mẫu hạng ⌈0,95 × số CTU⌉ sau khi sắp tăng dần. Với một CTU, P95 chỉ là giá trị duy nhất.

| Đầu vào | QP | CTU | Xếp hạng TB | Chọn cây TB | Cả đường TB | P95 | P95 có chặn |
|---|---:|---:|---:|---:|---:|---:|---:|
| 64×64 RaceHorses | 32 | 1 | 46.203 | 19.231 | 21.156 | 21.156 | 22.225 |
| 128×128 RaceHorses | 32 | 4 | 43.888 | 18.808 | 20.733 | 21.156 | 22.225 |
| 416×240 RaceHorses | 32 | 28 | 36.990 | 15.708 | 17.434 | 21.205 | 22.261 |
| 72×136 nhiễu | 51 | 6 | 18.337 | 7.528 | 8.529 | 21.306 | 22.372 |
| 64×64 nhiễu | 0 | 1 | 47.083 | 17.698 | 19.622 | 19.622 | 20.670 |
| 64×64 phẳng | 27 | 1 | 125 | 3.416 | 5.341 | 5.341 | 6.391 |
| 128×128 nhiễu | 22 | 4 | 47.039 | 17.777 | 19.701 | 19.730 | 20.771 |
| 832×480 RaceHorses | 32 | 104 | 35.169 | 16.352 | 18.181 | 21.193 | 22.237 |

Khi thử nghẽn, phía nhận biên tạm dừng với xác suất 1/8. Đầu ra pixel bị giữ 512 nhịp đầu, sau đó tạm dừng với xác suất 1/4. Không sai pixel, không đổi quyết định hoặc số nhịp tính cây. **Không cộng các cột để suy ra FPS.** Chi phí tạo ứng viên, chuyển dữ liệu, sửa bin, lọc và CABAC nằm ngoài phép đo này. RAM thử nghiệm trả dữ liệu sau một nhịp và host cấp bản đã sửa ngay khi được yêu cầu.

## 3. Công việc cần giảm trước khi ghép hai bộ Intra–TQ

Mỗi lượt là một lần gọi hàm xử lý TU trong quá trình tìm phương án, gồm cả thử TransformSkip. Bốn cột cuối phân loại các lượt theo cây trước khi sửa bin. Nếu một nút cha không chia, mọi lượt bên dưới được xếp vào nhánh con bị bỏ. Trong phần còn lại, phân biệt thử giữ cha rồi quyết định chia, thử kiểu PU thua trên CU 8×8 và các lượt thuộc phương án CU được chọn. Nhóm được chọn vẫn gồm những mode thử rồi loại.

| RaceHorses QP 32 | Tổng lượt TU | Thuộc CU thắng | Thử giữ cha rồi chia | Nhánh con bị bỏ | Kiểu PU thua |
|---|---:|---:|---:|---:|---:|
| 416×240 | 34.219 | 10.506 | 4.824 | 9.587 | 9.302 |
| 832×480 | 125.072 | 31.743 | 16.224 | 51.582 | 25.523 |

Ở 416×240 có 22.993 lượt TU 4×4, chiếm 67,2%. Các nhánh con bị bỏ chiếm 28,0% tổng lượt ở 416×240 và 41,2% ở 832×480. **Chỉ biết các tỷ lệ này sau khi tìm xong cây.** Muốn tránh thử nhánh, cần đánh giá dự đoán từ ảnh gốc trước khi phát lệnh, đo số TU thực sự giảm cùng sai lệch cây, số bit và PSNR ở nhiều QP. Giữ luồng chuẩn để so sánh với [thử nghiệm #71](https://github.com/ngvanhoi/edabk-hevc/issues/71).

## 4. Tài nguyên và timing

Vivado 2024.2, XCZU7EV-FFVC1156-2-E, đo riêng từng khối.

| Khối | Bước đo | LUT | FF | BRAM36 tương đương | DSP |
|---|---|---:|---:|---:|---:|
| RAM bảng và xếp hạng mode | Tổng hợp, chưa gồm PreAnalysis | 1.395 | 1.541 | 7 | 1 |
| Chọn cây, xuất pixel và RAM biên | Sau định tuyến, chưa gồm RAM nguồn ứng viên | 7.460 | 7.070 | 4,5 | 16 |

Khối thứ hai định tuyến đủ 12.973 đường ở ràng buộc 4 ns. Setup dư 0,207 ns. Giữa các thanh ghi nội bộ, hold dư ít nhất 0,019 ns. **Tính cả cổng, hold thiếu 0,080 ns ở đường xấu nhất, 269 điểm vi phạm và tổng thiếu 15,698 ns.** Đường xấu nhất đi từ bit 10 của số bin vào thanh ghi nhận. Độ trễ vào và ra đặt 0 ns, Vivado cảnh báo cổng chưa có vị trí vật lý trong phép đo riêng. Cần ghép với thanh ghi nguồn và RAM thật rồi chạy lại timing. Chưa xác nhận toàn mạch đạt 250 MHz.

## 5. Bước tiếp theo và dữ liệu

Ưu tiên vùng lưu pixel đang thử bên trong CTU. Cần đọc đúng mẫu trái và trên trước mỗi TU, khôi phục sau khi hủy một phần nhánh, sau đó nối bộ phát lệnh vào hai Intra–TQ. Kiểm tra mode, DST, TransformSkip, QP và hệ số từng lượt trước khi bỏ nguồn ứng viên từ host. Khối sửa bin và phát luồng HEVC độc lập còn ở phía sau.

[Mã và cách chạy](https://github.com/ngvanhoi/edabk-hevc/tree/c488a9c0e8e780e4415150a4ce9c00aba9f1ff2b/hls/encoder) · [Từng CTU](data/issue-77-search/cu_search.csv) · [Tổng hợp](data/issue-77-search/cu_search_summary.csv) · [Đối chiếu HM](data/issue-77-search/cu_search_replay.csv) · [PreAnalysis và chọn mode](data/issue-77-search/cu_search_frontend.csv) · [Định tuyến](data/issue-77-search/cu_search_route.csv)
