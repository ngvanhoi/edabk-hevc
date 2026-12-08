# Báo cáo Tổng kết Issue #1 — Bộ hồi quy CLI/I/O & Ma trận HM 20.0

- **GitHub Issue:** [#1 — Đưa bộ hồi quy CLI/I/O và ma trận HM 20.0 vào repo](https://github.com/ngvanhoi/edabk-hevc/issues/1) (`CLOSED`)
- **Commit trên `main`:** `e995160`
- **Chuẩn đối chiếu:** External HM Reference Software **Version [20.0]** (`/home/hoinguyen/Documents/Video_Compression/HM/bin/TAppEncoderStatic` & `TAppDecoderStatic`)

---

## 1. Thành phần đã bổ sung

| Tệp | Vai trò |
|---|---|
| [CMakeLists.txt](../../CMakeLists.txt) | Đăng ký thêm `CliIoRegression` vào `ctest` bên cạnh `ModelTests`. |
| [test_cli_io.py](../../test/test_cli_io.py) | Bộ hồi quy **132 ca** CLI & I/O (`BASE 11`, `CLI 36`, `CFG 20`, `VAL 39`, `IO 15`, `DIM 11`), tự phát hiện `TAppDecoderStatic` để kiểm chứng giải mã byte-exact. |
| [verify_hm_matrix.py](../../test/verify_hm_matrix.py) | Ma trận đối chiếu HM mở rộng **219 ca**: `QP 0..51` (52), tổ hợp cờ rút gọn (96), hình học CU/TU kèm `QuadtreeTUMaxDepthInter` hợp lệ (56), và các ca biên/stress (15). |
| [verify_standalone_all_intra.py](../../test/verify_standalone_all_intra.py) | Cập nhật tự tìm `HM/bin/` trước `HEVC_reference_software/bin/` hoặc qua biến môi trường `HM_ENCODER`/`HM_DECODER`. |

---

## 2. Kết quả kiểm chứng trên HM 20.0

| Bộ kiểm | Kết quả | Thời gian / Ghi chú |
|---|---|---|
| `ctest` — `ModelTests` | **1 / 1 Passed** | `0.10 sec` |
| `ctest` — `CliIoRegression` | **132 / 132 Passed** (`0 failed`) | `1.72 sec`, giải mã kiểm chứng bằng HM 20.0 `TAppDecoderStatic` |
| `verify_standalone_all_intra.py` | **6 / 6 PASS** | `RaceHorses` 416×240 & `screen_mixed` 128×128 tại QP `22, 32, 37` (`str.bin`, `rec.yuv`, HM decode khớp từng byte) |
| `verify_hm_matrix.py` | **218 / 218 ca HM chấp nhận PASS** (`0` FAIL) | `QP_SWEEP`: `52/52`; `CU_TU_MATRIX`: `56/56`; `TOOL_FLAGS_96`: `96/96`; `EDGE_STRESS`: `14/14` + `1 EXPECTED_HM_REJECT` (`P3-EDGE-06` `DecodingRefreshType=2` với `IntraPeriod=1`) |

---

## 3. Lệnh tái lập từ checkout sạch

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build -j6
ctest --test-dir build --output-on-failure -V
python3 test/verify_standalone_all_intra.py
python3 test/verify_hm_matrix.py
```
