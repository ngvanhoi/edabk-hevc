# Báo cáo Issue #6: Bật hỗ trợ Tiles, WPP và Multi-Slice (All-Intra)

- GitHub Issue: [#6 - Bật hỗ trợ Tiles, WPP và Multi-Slice (All-Intra)](https://github.com/ngvanhoi/edabk-hevc/issues/6)
- Nhánh phát triển: `feat/issue-06-tiles-wpp-slices` (tách từ `main` `ac94daf`)

## 1. Thiết kế và thay đổi kiến trúc

Issue #6 kích hoạt hỗ trợ Tiles (uniform và non-uniform), WPP (`WaveFrontSynchro=1`) và Multi-Slice (`SliceMode=1` theo số CTU và `SliceMode=3` theo số Tile) cùng điều khiển lọc xuyên biên (`LFCrossTileBoundaryFlag`, `LFCrossSliceBoundaryFlag`) cho cả `--mode=exact` (khớp từng byte HM 20.0) và `--mode=fast` (giữ nguyên chuẩn phần cứng `HW-01`/`HW-02`).

| Tệp | Thay đổi chính |
|---|---|
| [ParameterSets.h](../../source/Lib/CommonLib/ParameterSets.h), [Slice.h](../../source/Lib/CommonLib/Slice.h) | Bổ sung `tileUniformSpacing`, `tileColumnWidths`, `tileRowHeights` vào `PictureParams`; bổ sung `sliceSegmentCurStartCtuRsAddr` vào `Slice`. |
| [Picture.h](../../source/Lib/CommonLib/Picture.h), [Picture.cpp](../../source/Lib/CommonLib/Picture.cpp) | Cập nhật `Picture::create` dựng danh sách `tiles[]` (uniform và non-uniform) cùng các bảng ánh xạ `ctuTsToRsAddrMap`, `ctuRsToTsAddrMap` và `tileIdxMap`. |
| [VLCWriter.cpp](../../source/Lib/EncoderLib/VLCWriter.cpp) | Cập nhật `codePPS` ghi `uniform_spacing_flag` và `column_width_minus1` / `row_height_minus1` khi non-uniform; cập nhật `codeSliceHeader` ghi `slice_segment_address` theo `sliceSegmentCurStartCtuRsAddr`. |
| [EncSlice.cpp](../../source/Lib/EncoderLib/EncSlice.cpp) | Gọi `slice.substreamSizes.clear()` đầu `compressSlice` và `encodeSlice` để không tích lũy độ dài substream giữa các slice hoặc frame. |
| [EncLib.h](../../source/Lib/EncoderLib/EncLib.h), [EncLib.cpp](../../source/Lib/EncoderLib/EncLib.cpp) | Thêm `sliceMode`, `sliceArgument`, `tileUniformSpacing`, `numTileColumnsMinus1`, `numTileRowsMinus1`, `tileColumnWidthArray`, `tileRowHeightArray`, `waveFrontSynchro`; kiểm tra ràng buộc Profile Main (cấm Tiles + WPP đồng thời, `colW >= 4` CTU, `rowH >= 1` CTU, chặn trên `numTileColumnsMinus1 < widthInCtus`, `numTileRowsMinus1 < heightInCtus`, cộng dồn `UInt64` tránh tràn `uint32_t`, `SliceMode` hợp lệ); cài `calculateSliceEndCtuTsAddr` (giới hạn vòng lặp `SliceMode=3` theo số Tile còn lại), phân đoạn đa slice, cấp phát mảng `substreams`, xuất lần lượt từng slice NALU và chạy `applyCabacZeroWordPadding` đúng 1 lần ở cuối AU lên slice NALU cuối. |
| [EncAppCfg.cpp](../../source/App/EncApp/EncAppCfg.cpp) | Bổ sung `parseUIntList` / `setEncUIntList` và mở 8 tham số CLI/`.cfg` cho Tiles, WPP và Multi-Slice trong `kOptionTable[]`. |
| [ModelTests.cpp](../../source/App/ModelTests/ModelTests.cpp), [test_cli_io.py](../../test/test_cli_io.py), [verify_hm_matrix.py](../../test/verify_hm_matrix.py), [benchmark_edabk.py](../../test/benchmark_edabk.py) | Thêm `testTilesWppAndMultiSlice()`, 20 ca hồi quy CLI/HM-decode nhóm `TILE` (tổng 153 ca CLI, gồm các ca chặn tràn số nguyên và `SliceArgument=INT_MAX`), 16 ca đối chiếu từng byte HM 20.0 nhóm `TILES_WPP_SLICE` (`P4-TWS-01`..`P4-TWS-16`), và tùy chọn `--extra-args` / `--config-suffix` cho `benchmark_edabk.py`. |

## 2. Kết quả kiểm chứng tính đúng đắn, an toàn bộ nhớ và đối chiếu HM 20.0

| Bộ kiểm | Cấu hình build | Kết quả | Chi tiết |
|---|---|---|---|
| Ràng buộc `0 float/double` trên fast-path | `grep` trên `FlatEncCu.{h,cpp}`, `StaticRateEstimator.{h,cpp}`, `FixedPointQuant.{h,cpp}` | Đạt (`ZERO_FLOAT_OK`) | Không phát sinh `float`/`double`/`std::pow`/`std::sqrt`/`std::log`/`std::exp` trên đường fast-path |
| `ctest` (`ModelTests` và `CliIoRegression`) | Release (`-DCMAKE_BUILD_TYPE=Release`) | 2 / 2 Passed | `ModelTests`: PASSED (`5.56s`, gồm `testTilesWppAndMultiSlice`); `CliIoRegression`: PASSED (`6.63s`, 153 / 153 ca, gồm `TILE: 20/20`, toàn bộ ca encode hợp lệ xác minh bằng `TAppDecoderStatic`) |
| `ctest` (`ModelTests` và `CliIoRegression`) | Debug + ASan/UBSan/LSan (`-fsanitize=address,undefined`) | 2 / 2 Passed | `ModelTests`: PASSED (`132.39s`); `CliIoRegression`: PASSED (`108.29s`, 153 / 153 ca), 0 lỗi sanitizer/UB/leak |
| [verify_standalone_all_intra.py](../../test/verify_standalone_all_intra.py) | Release (`--mode=exact` vs HM 20.0) | 6 / 6 PASS | `str.bin`, `rec.yuv` và `TAppDecoderStatic` khớp từng byte |
| [verify_hm_matrix.py](../../test/verify_hm_matrix.py) | Release (`--mode=exact` vs HM 20.0) | 234 / 234 PASS (+ 1 `EXPECTED_HM_REJECT`) | `CU_TU_MATRIX: 56`, `EDGE_STRESS: 14 (+1 EXPECTED_HM_REJECT P3-EDGE-06)`, `QP_SWEEP: 52`, `TILES_WPP_SLICE: 16`, `TOOL_FLAGS_96: 96` - toàn bộ ca Tiles/WPP/Multi-Slice (uniform, non-uniform, SAO, `SliceMode=1/3`, nhiều frame, kích thước không chia hết 64) khớp từng byte `str.bin`, `rec.yuv` và `TAppDecoderStatic` với HM 20.0 |

Ghi chú kỹ thuật trong quá trình rà soát:
- Khắc phục lỗi đọc `pic.slice(0).pps` sau `pic.slices.clear()` ở `calculateSliceEndCtuTsAddr` (phát hiện qua Debug `_GLIBCXX_ASSERTIONS` + ASan/UBSan) bằng cách truyền trực tiếp `const PictureParams& pps`.
- Khắc phục 3 lỗi biên ở `EncLib.cpp`: chặn tràn vòng `uint32_t` trong `validateEncCfg` khi cộng `TileColumnWidthArray`/`TileRowHeightArray`, chặn `numTileColumnsMinus1` / `numTileRowsMinus1` theo kích thước CTU trước khi cộng 1 để tránh tràn `Int`, và giới hạn vòng lặp `SliceMode=3` theo số Tile còn lại.
- Với Issue #14 (1-pass CTU Streaming đa nhân Tile độc lập): `EncSampleAdaptiveOffset::getStatistics` hiện giữ nguyên hành vi kẹp biên khung hình của HM 20.0 ở cả `exact` và `fast`; sang Issue #14 nhánh `fast` sẽ cần tôn trọng cờ `avail.right` / `avail.below` tại biên Tile khi tắt lọc xuyên Tile.

## 3. Đánh giá BD-rate và giải mã `TAppDecoderStatic` trên cấu hình Tiles (`--mode=fast`)

Mọi lượt đo chạy trên bản Release chuẩn bằng [benchmark_edabk.py](../../test/benchmark_edabk.py) trên 4 QP `{22, 27, 32, 37}`, có bật kiểm tra `TAppDecoderStatic` khớp 100% `rec.yuv` ở từng lượt chạy. Mục tiêu trần `NFR-02` Gen 2 trong [PROJECT_SPEC.md](../PROJECT_SPEC.md): `<= +8.0%..+8.5%` BD-Y trên video tự nhiên (`quick_9f`) và `<= +9.0%` BD-Y trên Screen Content (`screen_content_9f`).

### 3.1. Trung bình BD-rate so với `edabk-exact` (1 Tile)

| Tập kiểm | Cấu hình `--mode=fast` | BD-Y vs `exact` | ΔBD-Y vs `1x1 fast` | BD-YUV vs `exact` | ΔBD-YUV vs `1x1 fast` | Trạng thái `TAppDecoderStatic` |
|---|---|---:|---:|---:|---:|---|
| `quick_9f` (4 clip, 1T) | `1x1` Tile (mốc fast) | `+4.28%` | `0.00%` | `+3.32%` | `0.00%` | 16 / 16 EXACT |
| `quick_9f` (4 clip, 1T) | `2x1` Tiles (`LFCrossTile=1`) | `+4.71%` | `+0.43%` | `+3.76%` | `+0.44%` | 16 / 16 EXACT |
| `quick_9f` (4 clip, 1T) | `2x1` Tiles (`LFCrossTile=0`) | `+4.75%` | `+0.47%` | `+3.81%` | `+0.49%` | 16 / 16 EXACT |
| `quick_9f` (4 clip, 1T) | `2x2` Tiles (`LFCrossTile=1`) | `+5.38%` | `+1.10%` | `+4.40%` | `+1.08%` | 16 / 16 EXACT |
| `quick_9f` (4 clip, 1T) | `2x2` Tiles (`LFCrossTile=0`) | `+5.50%` | `+1.22%` | `+4.55%` | `+1.23%` | 16 / 16 EXACT |
| `screen_content_9f` (Class F, 1T) | `1x1` Tile (mốc fast) | `+4.67%` | `0.00%` | `+4.82%` | `0.00%` | 4 / 4 EXACT |
| `screen_content_9f` (Class F, 1T) | `2x1` Tiles (`LFCrossTile=1`) | `+5.14%` | `+0.47%` | `+5.30%` | `+0.48%` | 4 / 4 EXACT |
| `screen_content_9f` (Class F, 1T) | `2x1` Tiles (`LFCrossTile=0`) | `+5.19%` | `+0.52%` | `+5.35%` | `+0.53%` | 4 / 4 EXACT |
| `screen_content_9f` (Class F, 1T) | `2x2` Tiles (`LFCrossTile=1`) | `+5.94%` | `+1.27%` | `+6.12%` | `+1.30%` | 4 / 4 EXACT |
| `screen_content_9f` (Class F, 1T) | `2x2` Tiles (`LFCrossTile=0`) | `+6.06%` | `+1.39%` | `+6.26%` | `+1.44%` | 4 / 4 EXACT |

### 3.2. Số đo chi tiết tại QP 32 (tốc độ 1 luồng CPU, RAM đỉnh, bitrate, Y-PSNR)

| Clip | Cấu hình | QP32 FPS (1T) | QP32 Peak RAM | QP32 Bitrate | QP32 Y-PSNR |
|---|---|---:|---:|---:|---:|
| `FourPeople_720p60` | `exact` (`1x1`) | 0.47 | 50.9 MiB | 11375.7 kbps | 38.409 dB |
| `FourPeople_720p60` | `fast` (`1x1`) | 1.65 | 49.2 MiB | 11690.7 kbps | 38.272 dB |
| `FourPeople_720p60` | `fast-t2x1-lf1` / `lf0` | 1.66 / 1.66 | 49.0 / 49.1 MiB | 11733.7 / 11733.6 kbps | 38.278 / 38.275 dB |
| `FourPeople_720p60` | `fast-t2x2-lf1` / `lf0` | 1.66 / 1.67 | 48.9 / 49.2 MiB | 11825.9 / 11825.3 kbps | 38.274 / 38.263 dB |
| `KristenAndSara_720p60` | `exact` (`1x1`) | 0.51 | 50.3 MiB | 8095.6 kbps | 39.424 dB |
| `KristenAndSara_720p60` | `fast` (`1x1`) | 2.02 | 48.6 MiB | 8371.7 kbps | 39.342 dB |
| `KristenAndSara_720p60` | `fast-t2x1-lf1` / `lf0` | 2.02 / 2.01 | 48.9 / 48.9 MiB | 8459.1 / 8458.7 kbps | 39.350 / 39.347 dB |
| `KristenAndSara_720p60` | `fast-t2x2-lf1` / `lf0` | 2.00 / 2.01 | 48.9 / 48.7 MiB | 8541.4 / 8540.7 kbps | 39.343 / 39.337 dB |
| `PedestrianArea_1080p25` | `exact` (`1x1`) | 0.24 | 104.9 MiB | 5092.2 kbps | 39.359 dB |
| `PedestrianArea_1080p25` | `fast` (`1x1`) | 0.89 | 98.9 MiB | 5219.7 kbps | 39.266 dB |
| `PedestrianArea_1080p25` | `fast-t2x1-lf1` / `lf0` | 0.89 / 0.87 | 98.8 / 98.8 MiB | 5240.6 / 5240.0 kbps | 39.269 / 39.268 dB |
| `PedestrianArea_1080p25` | `fast-t2x2-lf1` / `lf0` | 0.89 / 0.89 | 99.0 / 99.0 MiB | 5275.8 / 5275.4 kbps | 39.268 / 39.263 dB |
| `Tractor_1080p25` | `exact` (`1x1`) | 0.21 | 109.5 MiB | 12671.0 kbps | 37.804 dB |
| `Tractor_1080p25` | `fast` (`1x1`) | 0.58 | 100.3 MiB | 12778.1 kbps | 37.757 dB |
| `Tractor_1080p25` | `fast-t2x1-lf1` / `lf0` | 0.57 / 0.57 | 100.2 / 100.4 MiB | 12823.5 / 12823.5 kbps | 37.756 / 37.753 dB |
| `Tractor_1080p25` | `fast-t2x2-lf1` / `lf0` | 0.58 / 0.57 | 100.4 / 100.3 MiB | 12872.6 / 12872.6 kbps | 37.759 / 37.754 dB |
| `BasketballDrillText_832x480_50` | `exact` (`1x1`) | 0.96 | 26.3 MiB | 7311.2 kbps | 35.479 dB |
| `BasketballDrillText_832x480_50` | `fast` (`1x1`) | 2.84 | 25.6 MiB | 7453.2 kbps | 35.364 dB |
| `BasketballDrillText_832x480_50` | `fast-t2x1-lf1` / `lf0` | 2.83 / 2.84 | 25.6 / 25.5 MiB | 7493.7 / 7494.7 kbps | 35.362 / 35.360 dB |
| `BasketballDrillText_832x480_50` | `fast-t2x2-lf1` / `lf0` | 2.82 / 2.84 | 25.7 / 25.7 MiB | 7557.4 / 7557.7 kbps | 35.362 / 35.356 dB |

### Nhận xét rút ra
- Tổn hao chia Tile nhỏ và nằm gọn dưới trần `NFR-02`: chia `2x2` Tile kèm tắt lọc xuyên biên (`LFCrossTileBoundaryFlag=0`) chỉ tăng BD-Y thêm `+1.22%` trên `quick_9f` (tổng `+5.50%`, dư `2.50%..3.00%` dưới trần `+8.0%..+8.5%`) và `+1.39%` trên `screen_content_9f` (tổng `+6.06%`, dư `2.94%` dưới trần `+9.0%`).
- Tắt `LFCrossTileBoundaryFlag` hầu như không ảnh hưởng chất lượng (`+0.12%` BD-Y giữa `lf1` và `lf0` ở `2x2` Tiles) nhưng giúp 4 nhân Tile hoạt động độc lập hoàn toàn ở bước Deblocking trên FPGA.
