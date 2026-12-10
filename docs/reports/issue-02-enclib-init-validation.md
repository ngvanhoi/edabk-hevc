# Báo cáo Tổng kết Issue #2 — Kiểm tra Cấu hình Dùng chung tại API `EncLib::init` (Release)

- **GitHub Issue:** [#2 — Kiểm tra cấu hình dùng chung tại API EncLib::init trong bản Release](https://github.com/ngvanhoi/edabk-hevc/issues/2)
- **Nhánh phát triển:** `feat/issue-2-enclib-init-validation`

---

## 1. Thay đổi thiết kế & mã nguồn

| Tệp | Nội dung chính |
|---|---|
| [EncLib.h](../../source/Lib/EncoderLib/EncLib.h) | Khai báo `bool validateEncCfg(const EncCfg& cfg, std::string& errMsg);` và đổi chữ ký `bool init(const EncCfg& cfg, std::string* errMsg = nullptr);`. |
| [EncLib.cpp](../../source/Lib/EncoderLib/EncLib.cpp) | Cài đặt hàm kiểm tra dùng chung `validateEncCfg(...)` chạy ở cả Debug lẫn Release (`-DNDEBUG`); kiểm tra trước khi chạm trạng thái bên trong `EncLib::init` (bỏ 3 `assert(...)` cũ chỉ có tác dụng ở Debug); kiểm tra đầy đủ kích thước, conformance window, bit depth, GOP/IntraPeriod, CTU, hình học CU/TU, QP, `FrameRate`, `DecodingRefreshType`, offset deblocking `[-6, 6]`, và `saoEncodingRate` hữu hạn `[0, 1]`. |
| [EncAppCfg.cpp](../../source/App/EncApp/EncAppCfg.cpp) | Gỡ toàn bộ phần kiểm tra `EncCfg` bị trùng lặp trong `validateAndFinalize(...)`, chỉ giữ phần kiểm tra & padding thuộc lớp CLI/I/O rồi gọi thẳng `validateEncCfg(opts.enc, errMsg)`. |
| [main.cpp](../../source/App/EncApp/main.cpp) | Kiểm tra giá trị trả về của `encoder.init(opts.enc, &errMsg)` và trả mã lỗi `1` kèm thông báo nếu khởi tạo thất bại. |
| [ModelTests.cpp](../../source/App/ModelTests/ModelTests.cpp) | Bổ sung `testEncLibInitReleaseValidation()` kiểm chứng `validateEncCfg` và gọi trực tiếp `EncLib::init` từ chối mọi ca cấu hình sai ngay trong bản Release, đồng thời xác nhận khởi tạo lại với cấu hình hợp lệ sau khi bị từ chối vẫn cho bitstream deterministic. |

---

## 2. Kết quả kiểm chứng

| Bộ kiểm | Cấu hình build | Kết quả | Thời gian / Chi tiết |
|---|---|---|---|
| `ctest` (`ModelTests` + `CliIoRegression`) | Release (`-DCMAKE_BUILD_TYPE=Release`) | **2 / 2 Passed** | `ModelTests`: `0.15 sec`; `CliIoRegression`: **132 / 132** (`1.92 sec`) |
| `ctest` (`ModelTests` + `CliIoRegression`) | Debug + ASan/UBSan (`halt_on_error=1:detect_leaks=1`) | **2 / 2 Passed** | `ModelTests`: `3.01 sec`; `CliIoRegression`: **132 / 132** (`17.36 sec`), `0` sanitizer/leak |
| `test/verify_standalone_all_intra.py` | Release vs HM 20.0 | **6 / 6 PASS** | `str.bin`, `rec.yuv`, `TAppDecoderStatic` khớp từng byte |
| `test/verify_hm_matrix.py` | Release vs HM 20.0 | **218 / 218 HM-accepted PASS** (`0` FAIL) | `QP_SWEEP: 52/52`, `CU_TU_MATRIX: 56/56`, `TOOL_FLAGS_96: 96/96`, `EDGE_STRESS: 14/14` + `1 EXPECTED_HM_REJECT` (`P3-EDGE-06`) |
