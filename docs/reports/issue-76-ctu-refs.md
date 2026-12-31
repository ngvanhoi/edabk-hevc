# M2.1 · Điều khiển CTU và lưu biên tham chiếu trước lọc

**Nguyễn Bá Đức · 31/12/2026 · HEVC All-Intra Gen 2.2**

Đã hoàn thành phần điều phối **giữa các CTU** của [#76](https://github.com/ngvanhoi/edabk-hevc/issues/76) ở mức RTL, mô phỏng và định tuyến riêng. Mạch tự tính vị trí CTU, xuất biên cho dự đoán và chỉ cập nhật RAM khi kết quả được chấp nhận. Cả 8 cấu hình phát lại đều khớp từng byte với model và ảnh giải mã HM 20.0. Mạch mới chưa nạp lên ZCU104. [Năm phép thử trên bo ngày 29/12](https://github.com/ngvanhoi/edabk-hevc/blob/b1948f843f1a299d398715841f0d4f95dbdad734/docs/reports/issue-72-fpga-roadmap.md) dùng các cấu hình khác.

**Việc còn chặn một Tile tự mã hóa** là tạo phương án, so chi phí và giữ đúng tham chiếu cho từng nhánh bên trong CTU. Ở mốc này, host vẫn tạo ảnh tái tạo trước lọc. Lệnh chấp nhận hoặc thử lại do bộ kiểm thử cấp. Chưa có số đo FPS toàn encoder.

## Vị trí trong hệ thống

```mermaid
flowchart LR
    A[Kích thước ảnh] --> B[RTL điều khiển CTU]
    B --> C[RAM hàng trên và cột trái]
    C --> D[Biên Y Cb Cr của CTU]
    D --> E[Host phát lại tìm kiếm RDO]
    E --> F[Ảnh tái tạo trước DBF]
    F --> G[RTL giữ tạm biên mới]
    G --> H{Chấp nhận CTU}
    H -->|Có| C
    H -->|Không, thử lại| B
```

Kiểm tra theo hai lượt. Lượt đầu ghi ảnh tái tạo trước DBF và biên dự kiến từ model, chạy XSim rồi so từng mẫu RTL. Lượt sau nạp kết quả biên của RTL vào vùng tham chiếu của model trước khi tìm mode và kiểm tra lại luồng HEVC. Hai lượt này kiểm chứng giao diện qua tệp, chưa ghép phần tìm kiếm bằng RTL.

- Với CTU 64×64, bộ điều khiển xuất 129 từ cho Y và 65 từ cho mỗi mặt phẳng Cb, Cr. Mỗi từ chứa mẫu trên và trái cùng vị trí. Cờ khả dụng phân biệt mẫu bị thiếu với mẫu thật bằng 0.
- RAM giữ hàng dưới cùng của CTU đã chốt và cột phải. Mạch lưu góc trên trái của CTU kế trước khi ghi đè hàng cũ. Biên dùng cho Intra lấy trước DBF để tránh phụ thuộc vào thời điểm bộ lọc chạy.
- Khi hủy, dữ liệu tạm bị loại. Mạch phát lại đúng biên tại tọa độ cũ. Khi nhận, mạch công bố biên mới và chuyển sang CTU tiếp theo. [Giao thức và định dạng dữ liệu](https://github.com/ngvanhoi/edabk-hevc/blob/b5223646d7a39e80ad2e23643169e773fbbd87cc/hls/encoder/INTERFACE.md).

## Kiểm chứng và số chu kỳ

Dùng [Golden Model 7400f1b](https://github.com/ngvanhoi/edabk-hevc/tree/7400f1b9630764537bb9052fdecd59f617ce21b7), Release, `--mode=fast`, một Tile, Main 8-bit 4:2:0. Bản ghi vết được biên dịch từ bản sao hai tệp C++, giữ nguyên mã nguồn của Hội. Dữ liệu thật là các khung đầu RaceHorses. Ảnh tổng hợp dùng Python Random seed 311. Hai chế độ XSim đều chạy liên tiếp 14 khung thử, có thay đổi kích thước.

| Tập kiểm tra | Khung | CTU mỗi khung | QP | Chu kỳ mỗi khung khi không chặn |
|---|---:|---:|---|---:|
| Tổng hợp 64×64 | 1 | 1 | 0 | 1.925 |
| Tổng hợp 128×128 | 2 | 4 | 32 | 7.706 |
| Tổng hợp 72×136 | 1 | 6 | 51 | 6.016 |
| RaceHorses 416×240 | 4 | 28 | 22, 32, 32, 37 | 48.386 |
| RaceHorses 832×480 | 1 | 104 | 32 | 190.422 |
| Tổng hợp 1920×1080 | 1 | 510 | 32 | 977.008 |

Bảng trên gồm 10 khung qua encoder, 741 CTU. Thêm 197 CTU từ bốn kích thước 66×70, 4096×66, 2×4096 và 2×2 để kiểm tra giới hạn RAM và phần dư ở cuối hàng. Bốn ca này dùng bộ đối chiếu Python đọc trực tiếp từ ảnh, chỉ kiểm tra bộ nhớ.

| Chế độ | CTU đã nhận | Lần hủy rồi thử lại | Từ biên so khớp | Từ ảnh tái tạo 32 bit | Nhịp chờ đầu ra biên |
|---|---:|---:|---:|---:|---:|
| Liên tục | 938 | 0 | 242.942 | 1.206.008 | 0 |
| Chặn và hủy | 938 | 319 | 325.563 | 1.617.844 | 105.421 |

Kiểm tra chặn với seed `0x3115ab1e`, ngắt ngẫu nhiên, giữ đầu ra 512 nhịp, đảo dữ liệu tái tạo của lượt bị hủy và trì hoãn quyết định. Đã thử reset trong khi chờ, nạp và ghi biên. Mạch phát hiện kích thước sai, mặt nạ byte sai và TLAST sớm hoặc thiếu. Cả hai chế độ cho cùng biên ở các lượt được nhận. Chạy lại cho kết quả trùng cả sáu bảng CSV.

### Chi phí của một CTU đủ cỡ

| Công việc | Chu kỳ khi không chặn | Tỷ trọng |
|---|---:|---:|
| Phát biên | 259 | 13,46% |
| Nhận 6.144 mẫu tái tạo, 4 mẫu mỗi nhịp | 1.536 | 79,83% |
| Chốt quyết định và cập nhật RAM | 129 | 6,70% |
| **Tổng đến tín hiệu hoàn thành CTU** | **1.924** | **100%** |

Khoảng từ lần đầu biên hợp lệ của một CTU đến lần đầu của CTU sau là **1.927 chu kỳ** nếu CTU trước đủ cỡ và không bị chặn. Số chu kỳ khung tính từ khi biên đầu tiên hợp lệ tới tín hiệu hoàn thành khung. Bộ kiểm thử cấp ngay dữ liệu đã dựng sẵn. Các số này chưa gồm tìm mode, tính biến đổi hay lọc. M2.2 cần thử thu hàng cuối và cột phải ngay lúc ghi nghiệm thắng để tránh phải đọc lại toàn CTU. Chỉ giảm được chi phí này nếu phần lưu ảnh cho DBF và khôi phục nhánh vẫn nhận đủ dữ liệu.

## Mạch tự kiểm tra và timing

XSim dùng ROM của khung đầu 128×128 ở QP 32. Mạch cố ý bỏ một lượt có dữ liệu sai ở CTU thứ ba. Ca đúng qua sau 9.593 nhịp. Khi đảo bit thấp của mẫu góc đầu tiên thuộc CTU cuối, mạch bắt đúng chỉ số 777 tính từ 0 ở nhịp 7.651.

Vivado 2024.2, ZCU104 xczu7ev-ffvc1156-2-e, định tuyến riêng từng thiết kế, clock 4 ns, delay cổng 0 ns. WNS và WHS lần lượt là dư setup và hold xấu nhất. Cả hai thiết kế đều có TNS bằng 0, không dùng DSP hoặc URAM, không có điểm cuối nội bộ thiếu ràng buộc.

| Thiết kế | LUT | FF | BRAM36 | WNS (ns) | WHS (ns) | Hold nội bộ (ns) | Điểm lỗi hold |
|---|---:|---:|---:|---:|---:|---:|---:|
| Bộ điều khiển và RAM biên | 320 | 109 | 2 | +1,169 | −0,135 | +0,046 | 60 |
| Bộ điều khiển với ROM và bộ so sánh | 401 | 160 | 11 | +0,663 | 0,000 | +0,033 | 0 |

Ở bản riêng, đường hold xấu nhất từ `rec_data[2]` vào RAM tạm, THS −6,048 ns. Ở bản có ROM, hold tại reset vừa chạm ngưỡng. Vivado cảnh báo Route 35-197/198 về clock và vị trí cổng trong phép đo riêng. Cần kiểm tra lại với nguồn pixel thực, reset và clock của thiết kế ghép ở [#70](https://github.com/ngvanhoi/edabk-hevc/issues/70). Chưa xác nhận 250 MHz trên bo.

## Phối hợp thuật toán và RTL

[Hội đo ở #71](https://github.com/ngvanhoi/edabk-hevc/issues/71#issuecomment-8173129630) rằng cận chi phí RD chỉ có thể bỏ khoảng 1,345–1,526% lượt TU trên các cấu hình đã thử. Vì vậy đường đối chiếu giữ nguyên quyết định Gen 2.2. [Đề nghị phối hợp](https://github.com/edabk-hust/edabk-video-compression/issues/36#issuecomment-8252657691) là đo trần tiết kiệm khi biết trước cây thắng và ghi dự đoán chia CU từ ảnh gốc trong lúc vẫn chạy tìm kiếm đầy đủ. Đang chờ phản hồi của Hội.

[Đầu việc M2.2 #77](https://github.com/ngvanhoi/edabk-hevc/issues/77) gồm ghép PreAnalysis, lựa chọn mode, chi phí giữ/chia, khôi phục từng nhánh và ghép pixel từ hai bộ Intra–TQ thành các hàng trước DBF. Ưu tiên chạy 64×64 rồi 128×128 với QP 32, so cây, hệ số và ảnh trước khi bỏ cấp lệnh từ host.

## Tái lập

[Mã kiểm tra](https://github.com/ngvanhoi/edabk-hevc/tree/b5223646d7a39e80ad2e23643169e773fbbd87cc/hls/encoder) · [Sáu bảng số liệu, gồm kiểm tra từng CTU và SHA-256 của đầu ra](https://github.com/ngvanhoi/edabk-hevc/tree/e1a8c15be87d1176659c73eb410e6161b8fa7f7f/docs/reports/data/issue-76-ctu).

Chạy từ `hls/encoder` trên Windows với Vivado 2024.2, Python, CMake, Ninja, MinGW g++ và HM 20.0. Giữ checkout `model-gen2.2` cùng cấp với repo RTL. Đặt HEVC_RACE trỏ tới RaceHorses_416x240_30.yuv, đặt bản 832×480 cạnh đó và HEVC_HM trỏ tới decoder HM. Không dùng lại bản ghi cũ khi đổi model.

```powershell
python ctu_refs.py
python ctu_refs_bist.py
vivado -mode batch -nojournal -nolog -source ctu_refs.tcl
vivado -mode batch -nojournal -nolog -source ctu_refs.tcl -tclargs bist
python ctu_refs_results.py
python -m unittest test_fpga_check
```
