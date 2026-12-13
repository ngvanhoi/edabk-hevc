# Mục tiêu thiết kế EDABK HEVC trên ZCU104

Tài liệu này tóm tắt bảng đối chiếu tham chiếu và cụ thể hóa các chỉ tiêu kỹ thuật cho giai đoạn Gen 2.1 sang `M3` của bộ mã hóa **HEVC All-Intra** (Main 8-bit, YUV 4:2:0, CTU `64×64`) trên bo mạch ZCU104 (ZU7EV). Mọi yêu cầu cấp hệ thống (`DG`, `NFR`, `HW`, `VER`) tiếp tục lấy [docs/PROJECT_SPEC.md](PROJECT_SPEC.md) làm nguồn chuẩn duy nhất: mốc vận hành tối thiểu là `4K60` với 2 nhân và mục tiêu mở rộng là `4K @ 100–200 FPS` với 2–4 nhân theo `NFR-03`.

## 1. Đối chiếu bốn bộ mã hóa

| Bộ mã hóa | Nền tảng & Chế độ | CTU / LCU | Thông lượng tham chiếu | Hiệu quả nén / Tài nguyên / Công suất |
|---|---|---|---|---|
| [XK Silicon xkHEVC-Lite K2.ie](http://xklogic.com/product/2) | Soft-IP RTL trên ZCU102, All-Intra | `16×16` | `1080p50` tại `135 MHz` (quy đổi theo số pixel tương đương ~`12,5 FPS` ở 4K) | `85.810 LUT` và `439 DSP`; chưa có số BD-rate đối chứng trực tiếp |
| [AMD VCU](https://www.amd.com/en/products/adaptive-socs-and-fpgas/evaluation-boards/zcu104.html) | Khối ASIC cứng tích hợp trong ZU7EV (ZCU104), không nêu rõ All-Intra | Chưa xác minh | `H.265` đến `4K60` | `0 LUT` FPGA; tài liệu bo mạch chưa công bố BD-rate All-Intra |
| [NVIDIA NVENC](https://docs.nvidia.com/video-technologies/video-codec-sdk/13.1/nvenc-application-note/) | ASIC 4nm trên GeForce RTX 4090, `P5 CBR Low-Latency` | Chưa xác minh | `343 FPS` ở `1080p` mỗi bộ NVENC | Tài liệu SDK 13.1 chưa xác nhận cấu trúc GOP, BD-rate All-Intra hay độ trễ/công suất cùng điều kiện |
| [x265 CLI (`medium` / `slow`)](reports/gen2-baseline-x265cli-full90f.md) | Phần mềm CPU (`AMD EPYC 9V74`, 1T, AVX2), All-Intra `--tune psnr --no-info --recon` | `64×64` | `medium`: `1,61–1,78 FPS`; `slow`: `1,18–1,19 FPS` ở `1080p`, `QP = 32` | `medium`: `+5,63%` BD-Y / `+5,58%` BD-YUV (`42,6–79,2 MiB`); `slow`: `+0,41%` BD-Y / `+1,41%` BD-YUV (`42,6–79,3 MiB`) |

Lý do phát triển soft-IP FPGA bên cạnh khối cứng AMD VCU và GPU NVENC:
- Hỗ trợ đầy đủ cây phân hoạch CTU `64×64` (vượt giới hạn kích thước khối của các soft-IP gọn dùng LCU `16×16`) để đạt hiệu quả nén cạnh tranh ở độ phân giải 4K.
- Kiến trúc 1-pass CTU streaming không đệm khung DDR hướng tới độ trễ dưới `1 ms` khi kết hợp cấu trúc slice độc lập, mở rộng đa nhân Tile từ mốc `4K60` lên `4K @ 100–200 FPS`, triển khai được trên các dòng FPGA UltraScale+ không có VCU cứng và dễ mở rộng sang `Main10`, `4:2:2` ở các thế hệ sau.

## 2. Kết luận thiết kế từ mốc chuẩn Gen 2 (`x265` CLI)

Trên [tệp kết quả `full_90f` chuẩn](reports/data/gen2-baseline-full90f-results.json) (4 chuỗi 90 frame, QP `{22, 27, 32, 37}`, đo mới 100% trên cùng runner, mốc `exact = 0,00%`):
- **Hiệu quả nén của Gen 2 `edabk-fast`:** `+4,27%` BD-Y (`+3,33%` BD-YUV) với 1 tile (`1×1`), `+4,75%` (`+3,83%`) với 2 tile độc lập (`2×1-lf0`), và `+5,47%` (`+4,55%`) với 4 tile độc lập (`2×2-lf0`). Cả 3 cấu hình đều vượt `x265-medium` (`+5,63%` BD-Y / `+5,58%` BD-YUV); riêng `2×2-lf0` còn dư `0,16` điểm phần trăm BD-Y (`1,03` điểm phần trăm BD-YUV) trước pha cắt tỉa RMD ở Gen 2.1.
- **Bộ nhớ đỉnh thực tế:** `14,8–15,2 MiB` ở `720p` và `24,5–25,1 MiB` ở `1080p`, gọn hơn `x265` CLI (`41,3–43,1 MiB` và `77,6–79,3 MiB`, 1T) khoảng `2,8×` ở `720p` và `3,1–3,2×` ở `1080p`.
- **Tải phần cứng nền (`#28`, `QP = 32`):** `edabk-fast` giảm lượng TU xuống còn `791–1.595` khối/CTU (`max = 2.040`, `TU_pels/CTU = 59,4K–82,1K`), nhưng `max SATD_pels/CTU` vẫn chạm trần `716.800` bằng `edabk-exact`. Vì vậy trọng tâm của Gen 2.1 (`#29 -> #31 -> #32`) là cắt số mode Intra đánh giá ở RMD và tách tầng `IntraPreAnalysis` khỏi dữ liệu tái tạo/MPM của `IntraRdoSearch` (giữ mặc định 1-pass `SATD`), đồng thời dùng số phân bố kích thước TU (`4×4 / 8×8 / 16×16 / 32×32`) cho `#17` (Transform/Quant) và `#16` (CABAC).

## 3. Mục tiêu đề xuất và cách kiểm chứng

Các chỉ tiêu dưới đây cụ thể hóa `NFR-02`, `NFR-03` và `HW-03` trong [docs/PROJECT_SPEC.md](PROJECT_SPEC.md) cho giai đoạn Gen 2.1 và `M3` (các thông số phần cứng phải được xác nhận lại sau tổng hợp và Place & Route trên Vivado):

- **Hiệu quả nén (3 tầng mục tiêu):**
  1. **Ngưỡng bắt buộc (`NFR-02`):** `<= +8,0%..+8,5%` BD-Y trên 4 chuỗi tự nhiên (2–4 tiles) và `<= +9,0%` trên Screen Content Class F (`BasketballDrillText`), với 100% bitstream giải mã qua HM 20.0 `TAppDecoderStatic` khớp từng byte `rec.yuv`.
  2. **Mục tiêu cạnh tranh ngắn hạn (Gen 2.1):** giữ `2×1-lf0` ở mức `<= +6%` BD-Y so với `exact` trên `full_90f` và giữ mức ngang hoặc tốt hơn `x265-medium` (`+5,63%` BD-Y / `+5,58%` BD-YUV).
  3. **Mục tiêu nghiên cứu dài hạn:** thu hẹp dần khoảng cách BD-rate tiến tới `x265-slow` (`+0,41%` BD-Y / `+1,41%` BD-YUV).

- **Thông lượng và ngân sách chu kỳ:**
  - Ảnh `3840×2160` (`CTU 64×64`) có `60 × 34 = 2.040 CTU/khung hình` (`1.020 CTU/nhân` với 2 tile, `510 CTU/nhân` với 4 tile). Kiểm chứng tuần tự từ `1080p60` (1 nhân) lên `4K` ở `250 MHz`.
  - Mốc tối thiểu `4K60` với 2 nhân tại `250 MHz`: thông lượng lý thuyết tối đa `4.085 chu kỳ/CTU`, tương đương thông lượng duy trì thực tế ~`3.470 chu kỳ/CTU` nếu tính `15%` lệch tải giữa hai tile.
  - Mục tiêu `HW-03` (`<= 2.500 chu kỳ/CTU`) tại `250 MHz` với 2 nhân tương ứng thông lượng duy trì thực tế ~`83–98 FPS` ở 4K (tùy mức lệch tải tile `0–15%`), làm nền tảng mở rộng lên `4K @ 100–200 FPS` khi dùng 2–4 nhân ở `250–300 MHz` theo `NFR-03`.

- **Tài nguyên trên ZCU104 (ZU7EV: `230.400 LUT`, mức dự kiến trước tổng hợp `M3`):**
  - Khống chế tổng tài nguyên toàn hệ thống sau Place & Route ở mức `<= 75%` cho từng loại (`LUT`, `DSP`, `BRAM`), chừa biên cho hạ tầng PS, DMA và AXI interconnect.
  - Phân tách rõ ngân sách tạm tính theo cấu hình đa nhân:
    - **Cấu hình 2 nhân:** dự kiến ~`65.000 LUT` và `~300 DSP` mỗi nhân (tổng lõi nén ~`130.000 LUT`, khả thi trong trần `75%` của ZU7EV).
    - **Cấu hình 4 nhân:** mức `65.000 LUT/nhân` vượt quá giới hạn `75%` của ZU7EV (~`172.800 LUT` toàn hệ thống), nên khi nhân rộng lên 4 nhân bắt buộc phải tối ưu kiến trúc RTL để đưa diện tích mỗi nhân về khoảng `35.000–38.000 LUT` (xác nhận sau tổng hợp và Place & Route ở `M3`).

- **Độ trễ dưới `1 ms` và phụ thuộc Slice Header:**
  - **Ràng buộc hiện tại của `CtuStreamPipeline` và `VLCWriter`:** Khi nhiều Tile nằm chung một Slice, `VLCWriter::codeSliceHeader` cần trước trường `substreamSizes` để ghi `entry_point_offset_minus1`, nên phải xử lý xong gần như cả khung hình trước khi phát được header slice (độ trễ đầu ra tiệm cận 1 chu kỳ khung hình, tức `16,67 ms` ở `4K60`).
  - **Cách đo và đường đạt `< 1 ms`:** Độ trễ được đo từ **mẫu đầu tiên của hàng CTU 0 đến byte đầu tiên của dữ liệu CTU thực sự** trong gói NAL slice đầu tiên (tính đủ phần header đầu khung, không chỉ đo tới header NAL). Để loại bỏ phụ thuộc `entry_point_offset_minus1`, đường phần cứng độ trễ thấp cần đặt **1 Slice độc lập cho mỗi Tile** (`--SliceMode=3 --SliceArgument=1`, `num_entry_point_offsets=0`) hoặc nghiên cứu chia Slice theo hàng CTU / Tile ngang (đánh giá thêm chi phí header và tác động BD-rate ở `M3`).
  - Phân biệt rõ hai kịch bản nạp đầu vào: nạp burst qua DDR DMA và streaming trực tiếp theo dòng quét video (riêng thời gian thu đủ 64 hàng pixel đầu tiên ở `4K60` đã mất ~`0,494 ms`). Mục tiêu công suất toàn bo mạch là `10–15 W` khi chạy `4K60`.
