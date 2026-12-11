# Quy tắc Làm việc & Phối hợp — `edabk-hevc`

Tài liệu này quy định **cách làm việc, ranh giới sửa mã, quy tắc bàn giao và tiêu chuẩn PR** trong kho `edabk-hevc` cho cả thành viên phát triển và AI coding agent.

| Tài liệu | Vai trò duy nhất (không ghi chồng chéo) |
| --- | --- |
| [README.md](README.md) | Giới thiệu dự án, cấu trúc thư mục, lệnh build & chạy nhanh. |
| [docs/PROJECT_SPEC.md](docs/PROJECT_SPEC.md) | **Yêu cầu hệ thống** (`FR / NFR / HW / VER`) — không ghi tiến độ Issue. |
| [CONTRIBUTING.md](CONTRIBUTING.md) | **Quy tắc làm việc**, phân vùng sở hữu, quy trình nhánh/PR & bàn giao. |
| [AGENTS.md](AGENTS.md) | Tóm tắt kỹ thuật gọn cho AI agent (trỏ sang Spec & Contributing). |

---

## 1. Luồng Git, Nhánh & Quy ước Tag

- **Bảo vệ nhánh `main`:** Không đẩy trực tiếp code tính năng mới lên `main`. Mọi Issue làm trên một nhánh riêng và gộp qua Pull Request (PR).
- **Quy ước đặt tên nhánh:**
  - Tính năng C++: `feat/issue-<số>-<mô-tả-ngắn>` (ví dụ `feat/issue-06-tiles-wpp`)
  - Phần cứng RTL/FPGA: `rtl/issue-<số>-<mô-tả-ngắn>` (ví dụ `rtl/issue-16-cabac-rtl`)
  - Sửa lỗi / Tài liệu: `fix/issue-<số>-<mô-tả>` · `docs/<mô-tả>`
- **Nguyên tắc PR gọn:** `1 Issue = 1 PR` (hoặc tách Nấc A/B rõ ràng nếu Issue lớn). Gắn `Closes #<số>` trong mô tả PR, luôn `git rebase main` sạch xung đột trước khi merge.
- **Quy ước Git Tag đóng băng (C++ ↔ FPGA):**
  - Mỗi thế hệ Golden Model sau khi qua xác nhận `full_90f` được gắn tag bất biến (`gen1-golden-model`, `gen2-all-intra-ip`, ...).
  - Nhánh RTL/FPGA **chỉ đối chiếu và bám theo tag đã đóng băng**, hoàn toàn cách ly với các commit mở rộng tiếp theo trên `main`.

---

## 2. Ranh giới Vùng được sửa & Vùng bảo vệ (Ownership & Protected Zones)

Ranh giới sở hữu được phản ánh trực tiếp trong [.github/CODEOWNERS](.github/CODEOWNERS):

| Vùng mã nguồn / Tài liệu | Chủ sở hữu chính | Quyền sửa & Quy tắc bảo vệ bắt buộc |
| --- | --- | --- |
| `source/Lib/EncoderLib/{EncCu,IntraSearch}.*`, `source/Lib/CommonLib/QuantRDOQ.*` *(đường `--mode=exact`)* | `@ngvanhoi` | **Vùng bảo vệ bit-exact HM 20.0.** Không sửa nếu PR chỉ phục vụ `--mode=fast` hoặc FPGA. Mọi sửa đổi phải qua 100% `verify_standalone_all_intra.py` (`6/6`) và `verify_hm_matrix.py` (`218/218`). |
| `source/Lib/EncoderLib/{FlatEncCu,StaticRateEstimator}.*`, `source/Lib/CommonLib/FixedPointQuant.*`, `RdCost.h` (`FixedPointRdCost`), `EncSampleAdaptiveOffset` (đường `Fast`) | `@ngvanhoi` | **Vùng Golden Model `--mode=fast`.** Bắt buộc giữ trọn `HW-01` & `HW-02` (`0` heap hot-path, `0` đệ quy, `0` `float`/`double`, `0` CABAC trong RDO/SAO, bất biến dải bit `B ∈ {8, 10}`). |
| `source/Lib/CommonLib/*` dùng chung (`Transform`, `Quant`, `IntraPrediction`, `DeblockingFilter`, `SampleAdaptiveOffset`, `Rom`, `Picture`, `Unit`), `source/App/`, `test/`, `CMakeLists.txt` | `@ngvanhoi` | **Vùng lõi dùng chung.** Mọi sửa đổi phải vượt qua đồng thời cổng kiểm chứng của cả `--mode=exact` và `--mode=fast`. |
| `rtl/`, `hls/`, `sim/`, `fpga/` *(khởi tạo ở M3)* | `@nbaduc311` | **Vùng phần cứng FPGA.** Neo cố định theo tag Golden Model. **Không tự ý sửa ngược mã C++ Golden Model trong cùng PR RTL** — nếu cần đổi thuật toán/bit-width C++, mở Issue C++ riêng và thống nhất trước với `@ngvanhoi`. |
| `docs/PROJECT_SPEC.md`, `CONTRIBUTING.md`, `AGENTS.md`, `.github/` | `@ngvanhoi` & `@nbaduc311` | **Vùng hợp đồng dự án.** Chỉ sửa khi thay đổi yêu cầu hoặc quy trình làm việc (không ghi checklist tiến độ); cần cả hai bên thống nhất trước khi merge. |
| `docs/reports/` | Người thực hiện Issue | Lưu báo cáo benchmark & kiểm chứng theo từng Issue (`issue-XX-*.md`); tuyệt đối không chứa đường dẫn máy cục bộ hay tệp tạm. |

---

## 3. Quy tắc Phối hợp & Bàn giao cho Nhóm 2 người

1. **Chốt hợp đồng trước khi rẽ nhánh (*Contract-First*):** Trước khi bắt đầu đợt làm song song, hai thành viên thống nhất rõ giao diện chung (`EncCfg`, `VLCWriter`, bản đồ thanh ghi `ARM–PL/DDR`, định dạng gói `AXI4-Stream`) rồi mới tách nhánh.
2. **Không mở 2 PR đụng chung ranh giới dữ liệu:** Mỗi Issue chỉ có 1 người phụ trách chính. Các cặp phụ thuộc ranh giới (như `#6` Tiles/WPP và `#14` 1-pass CTU Streaming) **bắt buộc làm nối tiếp**, không chạy song song trên hai nhánh.
3. **Giữ PR phạm vi hẹp (Surgical Changes):** Không tiện tay format lại hay tái cấu trúc mã không liên quan đến Issue đang làm để tránh xung đột merge cho người còn lại.
4. **Quy ước 3 mốc bàn giao (Sync Points) cho mục tiêu FPGA All-Intra:**

| Mốc bàn giao | Thời điểm | Nội dung bàn giao giữa `@ngvanhoi` và `@nbaduc311` |
| --- | --- | --- |
| **Sync 1** | Khóa tag `gen1-golden-model` | `@ngvanhoi` đóng `M1` sau lượt xác nhận `full_90f`; `@nbaduc311` neo tag này làm chuẩn cosim Verilator cho CABAC RTL (`#16`) và Transform/Quant RTL (`#17`). |
| **Sync 2** | Khóa tag `gen2-all-intra-ip` + xong `#15`, `#16`, `#17` | `@ngvanhoi` bàn giao tag `gen2-all-intra-ip`, đặc tả `ARM–PL/DDR` và bộ golden test vector 6 khối; `@nbaduc311` bàn giao CABAC RTL & Transform/Quant RTL đã pass Verilator + timing để ghép 1 nhân Tile (`#18`). |
| **Sync 3** | Xong `#18` (1 nhân Tile pass `TAppDecoderStatic` & P&R) | Hai bên chốt diện tích/tần số 1 nhân (`2` hoặc `4` nhân Tile trên ZCU104) và bản đồ thanh ghi cuối để tích hợp ARM PS Driver + DMA lên board thật (`#19`). |

---

## 4. Tiêu chuẩn Commit & Cổng Nghiệm thu PR

- **Commit message:** Tiếng Anh ngắn gọn, nêu rõ hành động và mã Issue (ví dụ: `Implement tile partition headers and entry point offsets (#6)`).
- **Không merge PR chưa qua cổng kiểm chứng:** Mọi PR phải tự chạy và đính kèm kết quả thực tế (theo mẫu [.github/pull_request_template.md](.github/pull_request_template.md)):

| Loại PR | Cổng kiểm chứng bắt buộc trước khi merge |
| --- | --- |
| **PR C++ (`VER-01`)** | 1. Release `ctest` (`ModelTests` + `CliIoRegression`) PASS 100%.<br>2. Debug **ASan/UBSan** (`halt_on_error=1:detect_leaks=1`) PASS 100% (gồm biên `QP = 0` và `QP = 51`).<br>3. `--mode=exact` qua `verify_standalone_all_intra.py` (`6/6`) và `verify_hm_matrix.py` (`218/218`).<br>4. `--mode=fast` giải mã bằng HM 20.0 `TAppDecoderStatic` khớp **100% từng byte `rec.yuv`**; kiểm `0` `float`/`double`/heap/CABAC-RDO; đo benchmark sạch (`EDABK_ENABLE_BENCH_COUNTERS=OFF` cho FPS/RAM, `ON` tách riêng cho tải phần cứng). |
| **PR RTL / FPGA (`VER-02`)** | 1. Nêu rõ tag Golden Model đang bám.<br>2. Cosim **Verilator / Vivado** khớp **100% từng byte/hệ số** với golden vector dump (kèm test backpressure `tready = 0/1` cho giao diện streaming).<br>3. Với PR ghép nhân Tile trở lên: bitstream giải mã qua `TAppDecoderStatic` khớp 100% `rec.yuv` và đính kèm báo cáo tổng hợp/P&R ZCU104 (`Fmax`, `LUT`, `DSP`, `BRAM`, `URAM`, `cycles/CTU`). |
| **Mọi PR** | `0` đường dẫn máy cục bộ (`/home/...`, `/tmp/...`), `0` tệp tạm/binary lọt vào git; cập nhật báo cáo vào `docs/reports/` nếu là Issue thuật toán, benchmark hoặc phần cứng. |
