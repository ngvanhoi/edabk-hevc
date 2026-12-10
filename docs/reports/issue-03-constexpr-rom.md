# Báo cáo Tổng kết Issue #3 — Chuyển Bảng ROM sang `constexpr` (0 Heap, 0 Lock, HLS-Ready)

- **GitHub Issue:** [#3 — Chuyển bảng ROM (g_aucConvertToBit, g_scanOrder) sang constexpr (0 heap, 0 lock, HLS-ready)](https://github.com/ngvanhoi/edabk-hevc/issues/3)
- **Nhánh phát triển:** `feat/issue-3-constexpr-rom`

---

## 1. Thay đổi thiết kế & mã nguồn

| Tệp | Nội dung chính |
|---|---|
| [Rom.h](../../source/Lib/CommonLib/Rom.h) | Bỏ `initROM()`, `destroyROM()`, mảng `new[]` `g_scanOrder[...]` và `g_aucConvertToBit` biến toàn cục khả biến; định nghĩa `inline constexpr std::array<SChar, MAX_CU_SIZE + 1> g_aucConvertToBit` (kèm `static_assert`) và khai báo `const UInt* getScanOrder(...) noexcept`. |
| [Rom.cpp](../../source/Lib/CommonLib/Rom.cpp) | Bỏ `g_romRefCount`, `new[]`/`delete[]` và `<cstdlib>`/`<cstring>`/`<iostream>`; chuyển `ScanGenerator` sang `constexpr` thuần, dựng toàn bộ bảng quét tại thời điểm biên dịch trong `constexpr ScanOrderTables g_scanOrderTables` (`.rodata` bất biến, kiểm chứng bằng `static_assert`), cài đặt `getScanOrder(...)`. |
| [ContextModelling.cpp](../../source/Lib/CommonLib/ContextModelling.cpp) | Chuyển tra bảng quét sang gọi `getScanOrder(...)`. |
| [EncLib.cpp](../../source/Lib/EncoderLib/EncLib.cpp) | Gỡ bỏ `initROM()`, `destroyROM()` và `#include "CommonLib/Rom.h"`. |
| [ModelTests/CMakeLists.txt](../../source/App/ModelTests/CMakeLists.txt) | Liên kết `Threads::Threads` cho `ModelTests`. |
| [ModelTests.cpp](../../source/App/ModelTests/ModelTests.cpp) | Gỡ `initROM()`/`destroyROM()`, bổ sung `testConcurrentEncLibMultiThread()` khởi chạy đồng thời 4 luồng `std::thread` tạo và mã hóa bằng `EncLib` (2 frame 64×64), xác nhận từng luồng cho bitstream Annex-B và pixel tái tạo khớp 100% bản đơn luồng. |

---

## 2. Kết quả kiểm chứng

| Bộ kiểm | Cấu hình build | Kết quả | Chi tiết |
|---|---|---|---|
| `ctest` (`ModelTests` + `CliIoRegression`) | Release (`-DCMAKE_BUILD_TYPE=Release`) | **2 / 2 Passed** | `ModelTests`: `0.19 sec`; `CliIoRegression`: **132 / 132** (`1.78 sec`) |
| `ctest` (`ModelTests` + `CliIoRegression`) | Debug + ASan/UBSan (`halt_on_error=1:detect_leaks=1`) | **2 / 2 Passed** | `CliIoRegression`: **132 / 132** (`17.10 sec`), tổng `21.51 sec`, `0` lỗi sanitizer/leak |
| `ModelTests` (gồm 4 luồng `EncLib` song song) | Debug + ThreadSanitizer (`-fsanitize=thread`) | **`ModelTests: ALL PASSED`** | `0` data race |
| `test/verify_standalone_all_intra.py` | Release vs HM 20.0 | **6 / 6 PASS** | `str.bin`, `rec.yuv`, `TAppDecoderStatic` khớp từng byte |
| `test/verify_hm_matrix.py` | Release vs HM 20.0 | **218 / 218 HM-accepted PASS** (`0` FAIL) | `QP_SWEEP: 52/52`, `CU_TU_MATRIX: 56/56`, `TOOL_FLAGS_96: 96/96`, `EDGE_STRESS: 14/14` + `1 EXPECTED_HM_REJECT` (`P3-EDGE-06`) |
