# Gen 2.1 — Tách hai tầng Intra của Fast Gradient10

Mốc trước khi tách là [`838abd9`](https://github.com/ngvanhoi/edabk-hevc/commit/838abd922456e4c67f0a4f8ab940e076758c64a9) (B + LUT H, #31). Mục tiêu của #32 là giữ nguyên bitstream và ảnh tái tạo. [Kết quả chọn phương án của #31](issue-31-orig-ref-rmd.md) chỉ dùng để đối chiếu.

## Phân chia trách nhiệm và bàn giao cho #15, #18

| Thành phần | Dữ liệu và trách nhiệm |
|---|---|
| [IntraPreAnalysis](../../source/Lib/EncoderLib/IntraPreAnalysis.cpp#L569-L678) | Luma gốc nội CTU, bốn bản đồ cạnh, cờ cắt nhánh và bảng SATD G7. Khi dùng Full35 chỉ chuẩn bị dữ liệu cạnh. |
| [IntraRdoSearch](../../source/Lib/EncoderLib/IntraRdoSearch.cpp#L341-L445) | MPM thực, SATD bổ sung, xếp hạng ổn định, Full RDO luma/chroma và tái tạo. Dựng [RQT thử](../../source/Lib/EncoderLib/IntraRdoSearch.cpp#L550-L622) tại một nơi. |
| [FlatEncCu](../../source/Lib/EncoderLib/FlatEncCu.cpp#L111-L172) | Duyệt cây CU, so sánh partition, lưu RQT và hệ số thắng trước khi thử tiếp, rollback và commit vào PCS. |

[Giao diện logic](../PROJECT_SPEC.md#L140-L152) giữ 341 vị trí PU, 7 SATD và 5 chỉ số hướng trên mỗi PU, 341 byte cờ PU và 85 byte cờ CU. Tổng cộng 11.679 byte trước padding. Dùng lại scratch dự đoán giữa hai tầng. Chỉ số vector cần phân biệt SATD tính trước với SATD bổ sung. Phần FPGA xuất lại vector sau khi hai bên duyệt mốc. Không thay đổi số học Transform, RDOQ, LUT H, λ, SAO hay Exact.

## Hồi quy

| Kiểm tra | Kết quả |
|---|---|
| Release và Release với `EDABK_ENABLE_BENCH_COUNTERS=ON` | CTest 3/3 trên mỗi bản, gồm CLI 189/189 với HM decoder và kiểm tra không cấp phát trong vòng nóng |
| Exact so với HM 20.0 `ecca89f` | Standalone 6/6, ma trận 234/234 ca hợp lệ. HM từ chối P3-EDGE-06 như dự kiến |
| Fast trước và sau tách | 66/66 ca tổng hợp khớp từng byte cả bitstream và reconstruction giữa bản gốc, Release và bản bật bộ đếm. HM giải mã khớp từng byte |
| [Stage 1 độc lập](../../source/App/ModelTests/ModelTests.cpp#L3359-L3418) | Chạy riêng khi chưa tạo encoder hay PCS. Kiểm tra đổi CTU và stride, đổi dữ liệu ngoài vùng 40×32 và ghi đè scratch trước khi chạy lại |

Để tái lập đối chiếu Fast, dùng `make_yuv_bytes` của [test_cli_io.py](../../test/test_cli_io.py) với seed 17, 30 fps, `cfg/encoder_intra_main.cfg`, `--mode=fast`. So sánh trực tiếp cả hai tệp đầu ra rồi dùng `TAppDecoderStatic` giải mã. Các ca gồm 64×64 một frame ở QP 0–51, 130×98 hai frame có `ConformanceWindowMode=1` ở QP 0/22/27/32/37/51, 512×256 một frame chia tile đều 2×1 và 2×2 LF0 ở QP 22/27/32/37. Ca 130×98 QP 27 lưu hai SHA256 từ bản gốc trong regression test.

## Cận tải và phạm vi nghiệm thu

Với hình học mặc định [#28](issue-28-rmd-tu-counters-orig-view.md#L143-L155), mỗi mức PU phủ tối đa 4.096 mẫu trên CTU 64×64. Năm mức và bảy mode cho cận Stage 1 là 143.360 mẫu. Ba MPM bổ sung cho cận 61.440 mẫu, tổng tối đa 204.800 mẫu SATD, giảm 71,43% so với cận Full35 716.800. Wasted SATD nằm trong Stage 1. Cận lượt thử TU gồm 16 + 112 + 352 + 1.792 = 2.272, đã tính TransformSkip. Đây là cận đếm, chưa chứng minh chu kỳ, diện tích hay 4K60.

[Workflow Cloud trên `f49d198`](https://github.com/ngvanhoi/edabk-hevc/actions/runs/51348838708) dùng QP 22/27/32/37 với 1×1, 2×1 LF0 và 2×2 LF0. Tập nhanh lấy các frame 0, 10, …, 80 của từng clip 90 frame để đo tải. Tập đầy đủ dùng đường cong Exact và x265 từ [baseline Gen 2](data/gen2-baseline-full90f-results.json). Bản Release đo thời gian và RAM, bản bật bộ đếm đo tải riêng. Cần kiểm tra JSON, đối chiếu các ngưỡng [NFR-02](../PROJECT_SPEC.md#L96-L106) và bổ sung Class F trước khi nghiệm thu. Chưa gắn tag `gen2.1-rmd-opt`.
