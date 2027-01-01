# Gen 2.3 — HEVC All-Intra 4K60 trên ZCU104

| Mốc phát triển | Phương pháp | Trạng thái |
|---|---|---|
| Gen 2.2 | Xếp hạng mode bằng biên ảnh gốc, tính trước SATD | Đối chứng [`7400f1b`](https://github.com/ngvanhoi/edabk-hevc/tree/gen2.2-tq-opt) |
| **Gen 2.3** | Xếp hạng mode bằng biên ảnh đã tái tạo, bỏ bảng SATD tính trước | **Bản nền [`3d381b6`](https://github.com/ngvanhoi/edabk-hevc/commit/3d381b6)** |
| Gen 2.3.1 | Dùng hướng gradient để dự đoán khi nào có thể bỏ thử bốn PU 4×4 (NxN) trong CU 8×8. | Chỉ thu thập số liệu |
| Gen 2.3.2 | Điều chỉnh số mode luma/chroma theo độ tin cậy. Giữ đủ mode ở vùng chữ và cạnh sắc. | Sau Gen 2.3.1 |
| Gen 2.3.3 | Dự đoán sớm nên chia hay dừng ở khối 64×64, 32×32 và 16×16 | Chờ [Bá Đức xác nhận](https://github.com/ngvanhoi/edabk-hevc/issues/18#issuecomment-8276852677) |
| Gen 2.3.4 | Hiệu chỉnh bảng ước tính số bit header trên tập clip độc lập | Dự kiến |

## 1. Mục tiêu và kết quả

| Bản nền `3d381b6` | Kết quả |
|---|---|
| Cách chọn | Nhánh `gen2.3` · Fast · `EDABK_RMD_RECON_REF` mặc định OFF (biên gốc), ON (biên tái tạo) |
| UVG 4K · QP32 | **4/4 điểm** · ReadySetGo và YachtRide × OFF/ON, 9 frame/clip, 2 tile, mỗi tile 1 slice |
| Kiểm chứng | [CI 4/4](https://github.com/ngvanhoi/edabk-hevc/actions/runs/53119504534) · Khớp 16/16 SHA-256 và 168/168 giá trị bộ đếm với `5141e51` và dữ liệu gốc. HM khớp 4/4. Release khớp Stats. |
| Chưa xác nhận | BD-rate toàn bộ trên `3d381b6` và 4K60 trên ZCU104 |

| Số liệu trước tích hợp · 2 tile, mỗi tile 1 slice | Gen 2.2 | Biên tái tạo | Mục tiêu |
|---|---:|---:|---:|
| UVG · Đỉnh chu kỳ/CTU trên tile chậm nhất (mô hình cũ) | 4.891 | 5.814 | **≤ 3.472** |
| UVG · Số frame vượt ngưỡng qua 4 QP | 144/144 | 110/144 | **0/144** |
| UVG · Mẫu biến đổi và lượng tử hóa (TQ) trung bình/CTU | 67.160 | 66.406 | ≤ 45.000 |
| UVG · BD-Y so với Exact | +3,948% | +3,223% | ≤ +4,05% |
| UVG · BD-Y so với x265-medium 1 luồng | −3,877% | −4,549% | ≤ 0% |
| `quick_9f` · BD-Y so với Exact | +5,541% | +4,457% | ≤ +4,05% |
| Class F · BD-Y so với Exact | +7,474% | +5,588% | **≤ +5,0%** |
| Class F · BD-Y so với x265-medium 1 luồng | +1,952% | +0,172% | **≤ 0%** |

## 2. Thứ tự thử nghiệm trên Cloud

| Bước | Việc cần làm |
|---|---|
| 1. Gen 2.3.1 → 2.3.2 | Ưu tiên Beauty QP22 và Class F. So từng quy tắc với `3d381b6` ON và OFF cùng clip, QP và tile. Chưa cắt cóthật. |
| Gen 2.3.1 · Phân hoạch | Đo riêng hai quy tắc trước khi ghép. Bốn ô 4×4 cùng hướng trội với khối 8×8 hoặc cả bốn đều không có hướng trội. Không tính thêm SATD. |
| Gen 2.3.1 · Bảo vệ cạnh | Giữ cả hai phương án nếu có cạnh sắc trong ô 4×4 (`allowTs4x4`) hoặc trên 16 cặp pixel qua hai đường chia giữa khối 8×8. |
| Gen 2.3.1 · Đánh giá | Đo tỷ lệ có thể bỏ NxN, tỷ lệ bỏ nhầm ở CU8 và cây cuối, chênh lệch RD. Ước tính mức giảm mẫu TQ và chu kỳ/CTU. SHA-256 bitstream và ảnh tái tạo phải khớp bản nền. |
| Gen 2.3.2 · Chọn mode | Giảm số mode khi chênh lệch chi phí RMD đủ lớn theo cỡ khối và QP, đồng thời mode đầu thuộc MPM hoặc trùng hướng gradient chính. |
| Gen 2.3.2 · Thứ tự | Thử luma 8×8 từ 3 → 2 mode trước. Đo riêng 2 → 1 theo cỡ PU khi độ tin cậy cao. Đánh giá chroma riêng. |
| 2. Gen 2.3.3 | Chờ Bá Đức chốt 3 thông số ở mục 3B rồi thử chia/dừng CU sớm. Nếu dự đoán thiếu tin cậy, giữ cách tìm kiếm cũ. |
| 3. Tích hợp | Đo lại các phương pháp khi ghép. Ưu tiên thông lượng, sau đó x265 và Class F, rồi BD-Y. |
| 4. Thử Gen 2.3.4 | Hiệu chỉnh `StaticRateTable` trên clip khác tập đánh giá. Đo lại chất lượng và chu kỳ. |
| 5. Nghiệm thu | Đạt mục 3A → cập nhật `PROJECT_SPEC.md` → gắn tag → bàn giao RTL. |

## 3. Nghiệm thu và bàn giao

### A. Điều kiện gộp mã C++

| Hạng mục | Yêu cầu |
|---|---|
| [Tìm kiếm cây khối #71](https://github.com/ngvanhoi/edabk-hevc/issues/71) · đề xuất | RaceHorses giảm ≥ 20% lượt TU từ 1.199,75/CTU. Phân vị 95 của mẫu TQ ≤ 84.512/CTU. Thời gian CPU không tăng. |
| Cắt sớm | BD-Y trung bình tăng ≤ 0,5% so với Fast gốc trên `full_90f`. Khi chỉ thu thập số liệu, giữ nguyên bitstream và ảnh tái tạo. |
| Chất lượng | Đo BD-Y, BD-YUV, BD-SSIM trên `quick_9f`, `full_90f`, Class F, UVG 4×9. So với Exact và x265-medium 1 luồng. Kiểm chứng HM 20.0 độc lập. |
| BD-Y bắt buộc | Trung bình so với x265 ≤ 0% trên `full_90f`. Class F ≤ +8,0% từng cấu hình. Báo riêng từng clip. |
| BD-YUV và BD-SSIM | Trên từng tập cùng cấu hình, BD-YUV ≤ BD-Y + 0,20 điểm phần trăm. BD-SSIM ≤ bản biên tái tạo + 0,10 điểm phần trăm. |
| Tải cực đại | UVG QP 0/51, nhiễu trắng QP 0–51. Mỗi CTU ≤ 24.576 bin và ≤ 16 KiB. Kiểm tra cắt hệ số ở QP0, số lần bỏ toàn bộ hệ số và thời gian chờ FIFO. |
| Bộ nhớ | `FlatEncCu` ≤ 440.000 B, ghi riêng bảng và bộ nhớ tạm ngoài. Vòng CTU Fast không dùng số thực, chia động hay cấp phát động. |
| Hồi quy | OFF/ON × Release, Stats, Debug ASan/UBSan. CTest đạt 100%. Release khớp Stats, HM khớp `rec.yuv`. |
| Git | Nhánh từ `main`, 1 issue/PR. CI và `full_90f` đạt. Giữ tag `gen2.2-tq-opt`, tạo tag `gen2.3-*` khi nghiệm thu. |

### B. Phối hợp RTL với Bá Đức

| Hạng mục | Cần xác nhận |
|---|---|
| [Biến đổi và lượng tử hóa #66](https://github.com/ngvanhoi/edabk-hevc/issues/66#issuecomment-8276845770) | Tổng mẫu/chu kỳ của hai bộ, gồm chờ RAM và đầu ra |
| [Xếp hạng mode #67](https://github.com/ngvanhoi/edabk-hevc/issues/67#issuecomment-8276846003) | Mẫu SATD/chu kỳ và chi phí tiền phân tích. Tách phần tính trước và phần chờ tái tạo. |
| [Chọn cây và xuất pixel #77](https://github.com/ngvanhoi/edabk-hevc/issues/77#issuecomment-8276846254) | Số lượt truyền, mẫu/chu kỳ và mức song song. Xét tính sai số khi tái tạo và xuất trực tiếp vùng thắng. |
| Ngân sách 4K60 | 2 nhân × 250 MHz, dự phòng 15%. **Mỗi frame** phải đạt trung bình ≤ 3.472 chu kỳ/CTU trên tile chậm nhất. Tính thời gian chờ, không cộng trùng các khâu song song. |
| Bàn giao #15–#19 | Sau khi gắn tag, gửi cùng commit, vector, số luồng xử lý, cổng SRAM, FIFO và lịch pipeline. |
| Nghiệm thu trên ZCU104 | 4K60 liên tục. Từ mẫu đầu vào đến byte CTU đầu sau slice header < 1 ms. Đạt setup/hold, LUT/DSP/BRAM mỗi loại ≤ 75% sau đặt và định tuyến. |

### C. Thử nghiệm cũ và số liệu tham khảo

| Phương pháp đã thử | Kết luận |
|---|---|
| Dựa vào số bit ước tính khi giữ nguyên khối. Với 8×8 ≤ 12 bit, bỏ thử 4×4. Với 16×16 ≤ 16 bit, dừng chia. | **Không tích hợp.** Đỉnh UVG còn 5.812 chu kỳ/CTU, 77/144 ca vượt ngưỡng. BD-SSIM Class F tăng 0,191 điểm phần trăm. |
| Dừng khi cận dưới chi phí vượt phương án tốt nhất | [RaceHorses](https://github.com/ngvanhoi/edabk-hevc/issues/71#issuecomment-8173129630) giảm tối đa 1,526% lượt TU với Gen 2.2 và 1,345% với biên tái tạo. Dừng các cận đã thử. |
| Chỉ giữ 1–2 mode khi hai ứng viên đầu chênh lệch lớn | Loại quy tắc đã thử. BD-Y trên `quick_9f` tăng 0,272 điểm phần trăm. |
| Giả sử chọn đúng cây khối, phân hoạch và mode | Ước tính giảm khoảng 78% mẫu TQ. Riêng đường chọn cây và xuất pixel vẫn vượt ngân sách ở cả 18/18 ca Beauty QP22/27, đỉnh ≥ 4.966 chu kỳ/CTU. |

| Tham chiếu | Chi tiết |
|---|---|
| Cấu hình | `1x1` một tile. `2x1-lf0` hai tile, tắt lọc qua biên. `2x1-lf0-s3` thêm một slice riêng mỗi tile, ưu tiên cho RTL. |
| Mục tiêu phụ | BD-Y `quick_9f` so với Exact ≤ +3,5% cho `1x1`, ≤ +4,0% cho `2x1-lf0`. Đỉnh trung bình lượt thử PU 4×4 và 8×8 ≤ 180/CTU. |
| Tải trên mỗi CTU | Giữ đỉnh lượt TU ≤ Gen 2.2, giảm lượt PU 4×4. Báo riêng trung bình và cực đại TQ cho từng cấu hình hai tile. |
| Class F | Mới đo `BasketballDrillText` (9 frame). BD-YUV của bản biên tái tạo cao hơn BD-Y 0,240 điểm phần trăm, vượt ngưỡng 0,20. |
| Giữ nguyên | `--mode=exact`, CABAC #16, `quantIntParallelRdoq` #17 v2, `quantIntRdoq`, `quantCbpBits`, giới hạn bin #47 |
| Ngoài phạm vi | Cắt thêm cây biến đổi ở độ sâu 1, `sigCost0`, trộn biên gốc và tái tạo theo cỡ khối, tăng số mode toàn cục, đổi QP màu, SATD 256 mẫu/chu kỳ, tối ưu riêng biên tile |
| Nguồn | `Gen23-results.zip` · `R0/aggregate.csv`, `R1/R1.4.md`, `R1/mixsafenxsplit.patch` · QP 22/27/32/37, 9 frame/clip. Mô hình RTL trong `Cycle77.zip`. |
