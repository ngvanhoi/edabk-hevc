# Quy tắc làm việc và phối hợp cho `edabk-hevc`

Vai trò các tài liệu chính trong kho mã nguồn: [README.md](README.md) giới thiệu và hướng dẫn build; [docs/PROJECT_SPEC.md](docs/PROJECT_SPEC.md) ghi yêu cầu hệ thống (`FR`, `NFR`, `HW`, `VER`); tệp này ghi quy trình làm việc và phân vùng sửa mã; [AGENTS.md](AGENTS.md) tóm tắt ngắn cho AI coding agent.

## 1. Luồng Git, nhánh và tag

Không đẩy trực tiếp code tính năng mới lên `main`. Mọi Issue triển khai trên nhánh riêng và gộp qua Pull Request (PR).

Quy ước đặt tên nhánh:
- Tính năng C++: `feat/issue-<so>-<mo-ta-ngan>` (ví dụ `feat/issue-06-tiles-wpp`)
- Phần cứng RTL/FPGA: `rtl/issue-<so>-<mo-ta-ngan>` (ví dụ `rtl/issue-16-cabac-rtl`)
- Sửa lỗi hoặc tài liệu: `fix/issue-<so>-<mo-ta>`, `docs/<mo-ta>`

Mỗi Issue nên ứng với 1 PR (hoặc chia thành từng phần A/B rõ ràng nếu Issue lớn). Ghi `Closes #<so>` trong mô tả PR, rebase lên `main` và xử lý hết xung đột trước khi merge.

Mỗi thế hệ Golden Model sau khi qua xác nhận `full_90f` được gắn một tag cố định (`gen1-golden-model`, `gen2-all-intra-ip`, `gen2.1-rmd-opt`, `gen2.2-tq-opt`). Nhánh RTL/FPGA đối chiếu theo tag đã chốt để tách biệt với các commit C++ mới trên `main`.

## 2. Phân vùng sửa mã và khu vực cần bảo vệ

Quyền duyệt PR theo thư mục được cấu hình tại [.github/CODEOWNERS](.github/CODEOWNERS).

| Khu vực mã nguồn / Tài liệu | Người phụ trách | Quy tắc sửa và bảo vệ |
|---|---|---|
| `source/Lib/EncoderLib/{EncCu,IntraSearch}.*`, `source/Lib/CommonLib/QuantRDOQ.*` (nhánh `--mode=exact`) | `@ngvanhoi` | Các module giữ bit-exact với HM 20.0. Không sửa nếu PR chỉ phục vụ `--mode=fast` hoặc FPGA. Mọi thay đổi phải qua `verify_standalone_all_intra.py` (6/6) và `verify_hm_matrix.py` (100% ca hợp lệ). |
| `source/Lib/EncoderLib/{FlatEncCu,IntraPreAnalysis,IntraRdoSearch,StaticRateEstimator}.*`, `source/Lib/CommonLib/FixedPointQuant.*`, `RdCost.h` (`FixedPointRdCost`), `EncSampleAdaptiveOffset` (nhánh `Fast`) | `@ngvanhoi` | Các module Golden Model `--mode=fast`. Phải giữ trọn `HW-01` và `HW-02` (không cấp phát động, không đệ quy, không `float`/`double`, không gọi CABAC trong vòng RDO/SAO, tuân thủ giới hạn độ rộng bit). |
| `source/Lib/CommonLib/*` dùng chung (`Transform`, `Quant`, `IntraPrediction`, `DeblockingFilter`, `SampleAdaptiveOffset`, `Rom`, `Picture`, `Unit`), `source/App/`, `test/`, `CMakeLists.txt` | `@ngvanhoi` | Các module dùng chung. Mọi sửa đổi phải qua đồng thời tiêu chí kiểm chứng của cả `--mode=exact` và `--mode=fast`. |
| `rtl/`, `hls/`, `sim/`, `fpga/` | `@nbaduc311` | Khu vực phần cứng FPGA, đối chiếu theo tag Golden Model. Không sửa chéo mã C++ Golden Model trong cùng PR RTL; nếu cần đổi thuật toán hoặc độ rộng bit C++, mở Issue C++ riêng và thống nhất trước với `@ngvanhoi`. |
| `docs/PROJECT_SPEC.md`, `CONTRIBUTING.md`, `AGENTS.md`, `.github/` | `@ngvanhoi`, `@nbaduc311` | Tài liệu quy ước chung. Chỉ sửa khi thay đổi yêu cầu hoặc quy trình (không ghi tiến độ Issue); cả hai bên cùng duyệt trước khi merge. |
| `docs/reports/` | Người làm Issue | Lưu báo cáo benchmark và kiểm chứng theo từng Issue (`issue-XX-*.md`), không chứa đường dẫn tuyệt đối trên máy cá nhân hay tệp tạm. |

## 3. Phối hợp và bàn giao cho nhóm 2 người

1. Thống nhất giao diện trước khi tách nhánh: trước mỗi đợt làm song song, hai thành viên chốt trước giao diện chung (`EncCfg`, `VLCWriter`, bản đồ thanh ghi `ARM-PL/DDR`, định dạng gói `AXI4-Stream`).
2. Không mở 2 PR cùng sửa các giao diện dùng chung: mỗi Issue do 1 người phụ trách chính. Các hạng mục liên quan tới cùng ranh giới dữ liệu (như phân chia Tile/WPP và 1-pass CTU Streaming) phải làm nối tiếp.
3. Giữ phạm vi PR hẹp: không format lại hay tái cấu trúc mã nằm ngoài phạm vi Issue để tránh xung đột merge cho người còn lại.

Quy trình bàn giao theo 3 mốc đồng bộ (áp dụng cho giai đoạn FPGA All-Intra):

| Mốc đồng bộ | Thời điểm | Nội dung bàn giao giữa `@ngvanhoi` và `@nbaduc311` |
|---|---|---|
| Sync 1 | Gắn tag `gen1-golden-model` | `@ngvanhoi` hoàn tất `Gen 1` sau xác nhận `full_90f`; `@nbaduc311` lấy tag này làm chuẩn mô phỏng QuestaSim / Vivado cho các khối RTL độc lập (CABAC, 2D Transform và Quant/Dequant). |
| Sync 2 | Gắn tag `gen2-all-intra-ip` và xong các khối RTL lõi | `@ngvanhoi` bàn giao tag `gen2-all-intra-ip` (hoàn tất `M2`); `@nbaduc311` dùng tag này để hoàn thiện đặc tả `ARM-PL/DDR`, xuất bộ golden test vector 6 khối, và tích hợp cùng CABAC RTL, Transform/Quant RTL thành 1 nhân Tile. |
| Sync 3 | Hoàn thành 1 nhân Tile qua `TAppDecoderStatic` và P&R | Hai bên rà soát chung diện tích/tần số 1 nhân (2 hoặc 4 nhân Tile trên ZCU104) và bản đồ thanh ghi cuối; `@nbaduc311` tiếp tục tích hợp ARM PS Driver, DMA và kiểm thử trên board thật. |

## 4. Tiêu chuẩn commit và quy định PR

Viết commit message bằng tiếng Anh ngắn gọn, nêu rõ hành động và mã Issue (ví dụ `Implement tile partition headers and entry point offsets (#6)`). Mọi PR phải chạy đủ tiêu chí kiểm chứng tương ứng và điền kết quả theo mẫu [.github/pull_request_template.md](.github/pull_request_template.md) trước khi merge:

| Loại PR | Tiêu chí kiểm chứng bắt buộc |
|---|---|
| PR C++ (`VER-01`) | 1. Release `ctest` (`ModelTests`, `CliIoRegression` và `BenchmarkUtilsTest`) PASS 100%.<br>2. Debug ASan/UBSan (`halt_on_error=1:detect_leaks=1`) PASS 100%, gồm ca biên `QP = 0` và `QP = 51`.<br>3. `--mode=exact` qua `verify_standalone_all_intra.py` (6/6) và `verify_hm_matrix.py` (100% ca hợp lệ).<br>4. `--mode=fast` giải mã bằng HM 20.0 `TAppDecoderStatic` khớp 100% từng byte `rec.yuv`; không đưa `float`/`double`, cấp phát động hay CABAC vào vòng RDO/SAO; đo benchmark tách biệt (`EDABK_ENABLE_BENCH_COUNTERS=OFF` cho FPS/RAM, `ON` tách riêng cho tải phần cứng). |
| PR RTL / FPGA (`VER-02`) | 1. Nêu rõ tag Golden Model đang đối chiếu.<br>2. Mô phỏng đối chiếu trên QuestaSim / Vivado khớp 100% từng byte hoặc hệ số với bộ golden test vector (kèm test backpressure `tready = 0/1` cho giao diện streaming).<br>3. Với PR từ mức 1 nhân Tile trở lên: bitstream giải mã qua `TAppDecoderStatic` khớp 100% `rec.yuv` và đính kèm báo cáo tổng hợp/P&R ZCU104 (`Fmax`, `LUT`, `DSP`, `BRAM`, `URAM`, `cycles/CTU`). |
| Mọi PR | Không chứa đường dẫn tuyệt đối trên máy cá nhân (`/home/...`, `/tmp/...`) hay tệp tạm/binary; cập nhật báo cáo vào `docs/reports/` nếu là Issue thuật toán, benchmark hoặc phần cứng. |
