# Quy tắc làm việc và phối hợp cho `edabk-hevc`

Các tài liệu chính trong repo chia tách vai trò như sau: [README.md](README.md) giới thiệu và hướng dẫn build, [docs/PROJECT_SPEC.md](docs/PROJECT_SPEC.md) ghi yêu cầu hệ thống (`FR`, `NFR`, `HW`, `VER`), tệp này ghi quy trình làm việc và phân quyền sửa mã, còn [AGENTS.md](AGENTS.md) tóm tắt ngắn cho AI coding agent.

## 1. Luồng Git, nhánh và tag

Không đẩy trực tiếp code tính năng mới lên `main`. Mọi Issue triển khai trên nhánh riêng và gộp qua Pull Request (PR).

Quy ước đặt tên nhánh:
- Tính năng C++: `feat/issue-<so>-<mo-ta-ngan>` (ví dụ `feat/issue-06-tiles-wpp`)
- Phần cứng RTL/FPGA: `rtl/issue-<so>-<mo-ta-ngan>` (ví dụ `rtl/issue-16-cabac-rtl`)
- Sửa lỗi hoặc tài liệu: `fix/issue-<so>-<mo-ta>`, `docs/<mo-ta>`

Mỗi Issue nên ứng với 1 PR (hoặc tách Nấc A/B rõ ràng nếu Issue lớn). Ghi `Closes #<so>` trong mô tả PR và chạy `git rebase main` sạch xung đột trước khi merge.

Mỗi thế hệ Golden Model sau khi qua xác nhận `full_90f` được gắn một tag bất biến (`gen1-golden-model`, `gen2-all-intra-ip`). Nhánh RTL/FPGA đối chiếu và bám theo tag đã đóng băng để tách biệt với các commit C++ mới trên `main`.

## 2. Vùng được sửa và vùng bảo vệ

Quyền duyệt PR theo thư mục được cấu hình tại [.github/CODEOWNERS](.github/CODEOWNERS).

| Vùng mã nguồn / Tài liệu | Chủ sở hữu | Quy tắc sửa và bảo vệ |
|---|---|---|
| `source/Lib/EncoderLib/{EncCu,IntraSearch}.*`, `source/Lib/CommonLib/QuantRDOQ.*` (đường `--mode=exact`) | `@ngvanhoi` | Vùng bảo vệ bit-exact HM 20.0. Không sửa nếu PR chỉ phục vụ `--mode=fast` hoặc FPGA. Mọi thay đổi phải qua `verify_standalone_all_intra.py` (6/6) và `verify_hm_matrix.py` (218/218). |
| `source/Lib/EncoderLib/{FlatEncCu,StaticRateEstimator}.*`, `source/Lib/CommonLib/FixedPointQuant.*`, `RdCost.h` (`FixedPointRdCost`), `EncSampleAdaptiveOffset` (đường `Fast`) | `@ngvanhoi` | Vùng Golden Model `--mode=fast`. Phải giữ trọn `HW-01` và `HW-02` (0 heap hot-path, 0 đệ quy, 0 `float`/`double`, 0 CABAC trong RDO/SAO, dải bit `B` thuộc `{8, 10}`). |
| `source/Lib/CommonLib/*` dùng chung (`Transform`, `Quant`, `IntraPrediction`, `DeblockingFilter`, `SampleAdaptiveOffset`, `Rom`, `Picture`, `Unit`), `source/App/`, `test/`, `CMakeLists.txt` | `@ngvanhoi` | Vùng lõi dùng chung. Mọi sửa đổi phải qua đồng thời cổng kiểm chứng của cả `--mode=exact` và `--mode=fast`. |
| `rtl/`, `hls/`, `sim/`, `fpga/` (khởi tạo từ M3) | `@nbaduc311` | Vùng phần cứng FPGA, neo cố định theo tag Golden Model. Không sửa ngược mã C++ Golden Model trong cùng PR RTL; nếu cần đổi thuật toán hoặc bit-width C++, mở Issue C++ riêng và thống nhất trước với `@ngvanhoi`. |
| `docs/PROJECT_SPEC.md`, `CONTRIBUTING.md`, `AGENTS.md`, `.github/` | `@ngvanhoi`, `@nbaduc311` | Vùng hợp đồng dự án. Chỉ sửa khi thay đổi yêu cầu hoặc quy trình (không ghi tiến độ Issue); cả hai bên cùng duyệt trước khi merge. |
| `docs/reports/` | Người làm Issue | Lưu báo cáo benchmark và kiểm chứng theo từng Issue (`issue-XX-*.md`), không chứa đường dẫn máy cục bộ hay tệp tạm. |

## 3. Phối hợp và bàn giao cho nhóm 2 người

1. Chốt hợp đồng trước khi tách nhánh: trước mỗi đợt làm song song, hai thành viên thống nhất giao diện chung (`EncCfg`, `VLCWriter`, bản đồ thanh ghi `ARM-PL/DDR`, gói `AXI4-Stream`).
2. Không mở 2 PR đụng chung ranh giới dữ liệu: mỗi Issue có 1 người phụ trách chính. Các cặp phụ thuộc ranh giới như `#6` (Tiles/WPP) và `#14` (1-pass CTU Streaming) phải làm nối tiếp.
3. Giữ phạm vi PR hẹp: không format lại hay tái cấu trúc mã nằm ngoài phạm vi Issue để tránh xung đột merge.

Các mốc bàn giao (Sync Points) cho mục tiêu FPGA All-Intra:

| Mốc bàn giao | Thời điểm | Nội dung bàn giao giữa `@ngvanhoi` và `@nbaduc311` |
|---|---|---|
| Sync 1 | Khóa tag `gen1-golden-model` | `@ngvanhoi` đóng `M1` sau xác nhận `full_90f`; `@nbaduc311` neo tag này làm chuẩn cosim Verilator cho CABAC RTL (`#16`) và Transform/Quant RTL (`#17`). |
| Sync 2 | Khóa tag `gen2-all-intra-ip` và xong `#15`, `#16`, `#17` | `@ngvanhoi` bàn giao tag `gen2-all-intra-ip`, đặc tả `ARM-PL/DDR` và bộ golden test vector 6 khối; `@nbaduc311` bàn giao CABAC RTL và Transform/Quant RTL đã qua Verilator và timing để ghép 1 nhân Tile (`#18`). |
| Sync 3 | Xong `#18` (1 nhân Tile qua `TAppDecoderStatic` và P&R) | Hai bên chốt diện tích/tần số 1 nhân (2 hoặc 4 nhân Tile trên ZCU104) và bản đồ thanh ghi cuối để ghép ARM PS Driver và DMA lên board thật (`#19`). |

## 4. Tiêu chuẩn commit và cổng nghiệm thu PR

Viết commit message bằng tiếng Anh ngắn gọn, nêu rõ hành động và mã Issue (ví dụ `Implement tile partition headers and entry point offsets (#6)`). Mọi PR phải chạy đủ cổng kiểm chứng tương ứng và điền kết quả theo mẫu [.github/pull_request_template.md](.github/pull_request_template.md) trước khi merge:

| Loại PR | Cổng kiểm chứng bắt buộc |
|---|---|
| PR C++ (`VER-01`) | 1. Release `ctest` (`ModelTests` và `CliIoRegression`) PASS 100%.<br>2. Debug ASan/UBSan (`halt_on_error=1:detect_leaks=1`) PASS 100%, gồm ca biên `QP = 0` và `QP = 51`.<br>3. `--mode=exact` qua `verify_standalone_all_intra.py` (6/6) và `verify_hm_matrix.py` (218/218).<br>4. `--mode=fast` giải mã bằng HM 20.0 `TAppDecoderStatic` khớp 100% từng byte `rec.yuv`; giữ 0 `float`/`double`/heap/CABAC-RDO; đo benchmark sạch (`EDABK_ENABLE_BENCH_COUNTERS=OFF` cho FPS/RAM, `ON` tách riêng cho tải phần cứng). |
| PR RTL / FPGA (`VER-02`) | 1. Nêu rõ tag Golden Model đang bám.<br>2. Cosim Verilator/Vivado khớp 100% từng byte hoặc hệ số với golden vector dump (kèm test backpressure `tready = 0/1` cho giao diện streaming).<br>3. Với PR từ mức 1 nhân Tile trở lên: bitstream giải mã qua `TAppDecoderStatic` khớp 100% `rec.yuv` và đính kèm báo cáo tổng hợp/P&R ZCU104 (`Fmax`, `LUT`, `DSP`, `BRAM`, `URAM`, `cycles/CTU`). |
| Mọi PR | Không chứa đường dẫn máy cục bộ (`/home/...`, `/tmp/...`) hay tệp tạm/binary; cập nhật báo cáo vào `docs/reports/` nếu là Issue thuật toán, benchmark hoặc phần cứng. |
