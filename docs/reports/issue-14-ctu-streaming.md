# Báo cáo Issue #14: Chuyển `--mode=fast` sang xử lý 1-pass theo từng CTU (CTU Streaming)

- GitHub Issue: [#14 - Chuyển --mode=fast sang xử lý 1-pass theo từng CTU (CTU streaming)](https://github.com/ngvanhoi/edabk-hevc/issues/14)
- Nhánh phát triển: `feat/issue-14-ctu-streaming` (tách từ `main` `7216772`)

## 1. Kiến trúc pipeline 4 tầng và quản lý bộ nhớ 1-pass

Issue #14 chuyển toàn bộ nhánh `--mode=fast` từ xử lý 3 pass toàn khung hình sang kiến trúc 1-pass CTU Streaming trong [CtuStreamPipeline.h](../../source/Lib/EncoderLib/CtuStreamPipeline.h) và [CtuStreamPipeline.cpp](../../source/Lib/EncoderLib/CtuStreamPipeline.cpp), đồng thời giữ nguyên 100% nhánh `--mode=exact` cho đối chiếu từng byte với HM 20.0:

1. Tầng 1 (Intra RDO pre-DBF với Line Buffer): [FlatEncCu.cpp](../../source/Lib/EncoderLib/FlatEncCu.cpp) đọc trực tiếp mẫu ảnh gốc từng CTU từ `orgFrame` (có lặp pixel biên khi có conformance window), dùng canvas tái tạo 1 CTU kèm halo 1 pixel nạp từ `m_intraAboveRow`, `m_intraLeftCol` và thanh ghi góc `m_intraAboveLeft` (lưu trước khi ghi đè hàng đáy CTU), bỏ hoàn toàn cấp phát `pic.orgPlanes` và `pcs.m_preFilterRec` toàn ảnh ở `--mode=fast`.
2. Tầng 2 (Deblocking Filter trễ nhân quả `(-4, -4)` Luma / `(-2, -2)` Chroma): Thực thi `EDGE_VER` tức thì cho CTU hiện tại, chạy các đoạn `EDGE_HOR` đã hoãn từ CTU trái, chạy `EDGE_HOR` tức thì và hoãn 4 cột phải sang `m_deferredHorSegs` hoặc `m_dbfTileSeamDeferredHor` (khi `numTileCols > 1 && LFCrossTileBoundaryFlag == 1`). Khi tắt lọc xuyên Tile (`LFCrossTileBoundaryFlag == 0`), bộ đệm seam dọc giữa các cột Tile không được cấp phát (`0 B`).
3. Tầng 3 (SAO cố định điểm tại chỗ và mã hóa CABAC CTU tức thì): Tính thống kê SAO trên cửa sổ hậu-DBF kết hợp phần pre-DBF được kẹp chặt 4 phía bên trong biên CTU hiện tại ở [EncSampleAdaptiveOffset.cpp](../../source/Lib/EncoderLib/EncSampleAdaptiveOffset.cpp) (`collectCtuStatsStreaming`, không đọc vượt ra ngoài buffer không halo của CTU khi `SAOLcuBoundary=1`), chốt `curReconSao` bằng số học cố định điểm `decideSingleCtuFixedPoint`, và gọi ngay `EncSlice::encodeSingleCtu` xuất bitstream CTU với `slice_sao_luma_flag`/`slice_sao_chroma_flag` cố định theo `useSAO` (gỡ bỏ toàn bộ nhánh 2-pass Picture SAO cố định điểm cũ).
4. Tầng 4 (Tái tạo SAO trễ nhân quả `(-5, -5)` Luma / `(-3, -3)` Chroma): Xuất trực tiếp ra `outRecPic` qua [SampleAdaptiveOffset::offsetSubBlock](../../source/Lib/CommonLib/SampleAdaptiveOffset.cpp). Tại các góc lõm phát sinh do cắt slice giữa hàng (`SliceMode=1`, `LFCrossSliceBoundaryFlag=0`), Tầng 2/Tầng 4 xả dải cột trái xuống `m_dbfAboveRows` / `m_saoAboveRows`, giới hạn vùng xuất `lSub`, giữ 2 cột biên `m_saoAboveRightCol`, và phát lại dải `1 x saoD` góc dưới-trái (`m_deferredBlCorner`) khi CTU hàng dưới hoàn tất DBF. Ngoài ra `outRecPic` được cấp phát bằng `Picture::createReconOnly` (chỉ giữ `recPlanes`), giúp giảm thêm đỉnh RAM ở cả `--mode=fast` lẫn `--mode=exact`.

| Tệp | Thay đổi chính |
|---|---|
| [PictureCodingStructure.h](../../source/Lib/CommonLib/PictureCodingStructure.h), [PictureCodingStructure.cpp](../../source/Lib/CommonLib/PictureCodingStructure.cpp) | Thêm `initStreaming(...)`: ring 2 hàng CTU cho `m_cuSlots`, `m_slotActive`, `m_activeCuGrid`, `m_coeffArena` 1 CTU và không cấp phát `m_preFilterRec`. |
| [Picture.h](../../source/Lib/CommonLib/Picture.h), [Picture.cpp](../../source/Lib/CommonLib/Picture.cpp) | Rút phần dựng lưới Tile và ánh xạ `ctuTsToRsAddrMap`/`tileIdxMap` thành helper dùng chung `initTileLayoutAndMetadata`; gọi chung cho `create`, `createReconOnly` và `createStreaming`; thêm `prepareReconOutputFrom` đồng bộ lại bố cục Tile/CTU khi tái sử dụng `outRecPic` qua cấu hình khác nhau (như `2x1` sang `1x2` hay đổi `TileColumnWidthArray`) mà không sao chép thừa giữa các frame cùng cấu hình. |
| [SampleAdaptiveOffset.h](../../source/Lib/CommonLib/SampleAdaptiveOffset.h), [SampleAdaptiveOffset.cpp](../../source/Lib/CommonLib/SampleAdaptiveOffset.cpp) | Thêm `offsetSubBlock(...)` (kèm `assert` biên trái/trên) hỗ trợ áp SAO theo hình chữ nhật con nhân quả (`-5,-5` Y / `-3,-3` C) khớp 100% logic `offsetBlock` trên cả 5 kiểu `BO`/`EO`. |
| [EncSampleAdaptiveOffset.h](../../source/Lib/EncoderLib/EncSampleAdaptiveOffset.h), [EncSampleAdaptiveOffset.cpp](../../source/Lib/EncoderLib/EncSampleAdaptiveOffset.cpp), [EncGOP.h](../../source/Lib/EncoderLib/EncGOP.h), [EncGOP.cpp](../../source/Lib/EncoderLib/EncGOP.cpp) | Thêm `collectCtuStatsStreaming(...)` (kẹp 4 phía trong `accumulatePreDbfStripCtu`) và `decideSingleCtuFixedPoint(...)` cho 1-pass streaming (0 `float`), đồng thời gỡ bỏ nhánh SAO cố định điểm cấp khung hình cũ không còn sử dụng (`processPictureFixedPoint`, `runInLoopFiltersFixedPoint`). |
| [EncSlice.h](../../source/Lib/EncoderLib/EncSlice.h), [EncSlice.cpp](../../source/Lib/EncoderLib/EncSlice.cpp) | Tách `beginSliceEncode`, `encodeSingleCtu` (nhận optional `curSaoParam`) và `finishSliceEncode`. |
| [FlatEncCu.h](../../source/Lib/EncoderLib/FlatEncCu.h), [FlatEncCu.cpp](../../source/Lib/EncoderLib/FlatEncCu.cpp) | Thêm `compressCtuStreaming(...)`, nạp trực tiếp CTU từ `orgFrame`, dùng `IntraStreamRefs` và canvas 1 CTU + halo 1 pixel `m_ctuRecCanvasY/Cb/Cr`. |
| [CtuStreamPipeline.h](../../source/Lib/EncoderLib/CtuStreamPipeline.h), [CtuStreamPipeline.cpp](../../source/Lib/EncoderLib/CtuStreamPipeline.cpp), [CMakeLists.txt](../../source/Lib/EncoderLib/CMakeLists.txt), [EncLib.cpp](../../source/Lib/EncoderLib/EncLib.cpp) | Dựng và nối pipeline 4 tầng cho `EncMode::Fast`; `resetFrameLineBuffers()` đặt lại toàn bộ bộ đệm seam dọc giữa các frame; dùng `prepareReconOutputFrom` ở cả `copyRecPlanesToOutput` và `encodeFrame()`; dời `outRecPic.slices = pic.slices` và sao chép `ctuSliceIdx` xuống cuối `encodeFrame()` để giữ đủ `substreamSizes`, `sliceForCtu` và `substreamForCtuAddr`; `validateEncCfg()` từ chối rõ `--mode=fast` khi bật đồng thời `SAO=1` và `TestSAODisableAtPictureLevel=1`; `EncLib::init` bỏ `sao.create` / `sao.createEncData` trên fast; đồng bộ tài liệu [AGENTS.md](../../AGENTS.md). |
| [ModelTests.cpp](../../source/App/ModelTests/ModelTests.cpp), [test_cli_io.py](../../test/test_cli_io.py) | Bổ sung `testSaoOffsetSubBlockEquivalence()` (256 mask x 5 loại SAO), `testCtuStreamingAllConfigs()` (16 cấu hình + 3-frame reuse, kiểm tra `substreamSizes`, `sliceForCtu`, `substreamForCtuAddr` và tái sử dụng `Picture` qua `2x1 -> 1x2` / bố cục tile không đều ở cả `exact` và `fast`, ca `SAOLcuBoundary=1` với padded stride `orgFrame`, kiểm tra từ chối/giữ `TestSAODisableAtPictureLevel=1` giữa `fast` và `exact`) cùng 5 ca CLI streaming góc biên (`TILE-21`..`TILE-25`, cập nhật `FAST-12` kiểm tra từ chối rõ tổ hợp SAO 2-pass trên `fast`, tổng 174 ca CLI). |

## 2. Kết quả kiểm chứng tính đúng đắn, an toàn bộ nhớ và phần cứng (`VER-01`, `HW-01`)

| Bộ kiểm | Cấu hình build / Phạm vi | Kết quả | Chi tiết |
|---|---|---|---|
| Cảnh báo trình biên dịch `-Wall -Wextra -Werror` | Clean `Release` (`build-werror/`) | Đạt (`WERROR_OK`) | Biên dịch sạch 39 / 39 đơn vị dịch không có bất kỳ cảnh báo nào |
| Ràng buộc `0 float/double` trên fast-path | `grep` trên `FlatEncCu.{h,cpp}`, `StaticRateEstimator.{h,cpp}`, `FixedPointQuant.{h,cpp}`, `CtuStreamPipeline.{h,cpp}` | Đạt (`ZERO_FLOAT_OK`) | Không dùng `float`/`double`/`std::pow`/`std::sqrt`/`std::log`/`std::exp` trên toàn bộ nhánh fast streaming |
| Bộ đếm tải phần cứng (`HW-01`) | `Release` + `-DEDABK_ENABLE_BENCH_COUNTERS=ON` (`build-stats/`) | Đạt (`CABAC_est = 0.0`, `CABAC_estBit = 0.0`) | `TU/CTU = 789.8..1592.0`, `maxTU/CTU <= 2164`, `CABAC_est/CTU = 0.0`, `CABAC_estBit/CTU = 0.0` trên mọi clip thử |
| `ctest` (`ModelTests` và `CliIoRegression`) | `Release` (`-DCMAKE_BUILD_TYPE=Release`) | 2 / 2 Passed | `ModelTests`: PASSED (`9.68s`); `CliIoRegression`: PASSED (`8.26s`, 174 / 174 ca gồm `TILE: 25/25`, `FAST: 16/16`, mọi ca hợp lệ khớp từng byte `TAppDecoderStatic`) |
| `ctest` (`ModelTests` và `CliIoRegression`) | `Debug` + ASan/UBSan/LSan (`-fsanitize=address,undefined`) | 2 / 2 Passed (`ASAN_OK`) | `ModelTests`: PASSED (`240.22s`); `CliIoRegression`: PASSED (`136.30s`, 174 / 174 ca), 0 lỗi sanitizer/UB/leak |
| [verify_standalone_all_intra.py](../../test/verify_standalone_all_intra.py) | `Release` (`--mode=exact` vs HM 20.0) | 6 / 6 PASS | `str.bin`, `rec.yuv` và `TAppDecoderStatic` khớp từng byte |
| [verify_hm_matrix.py](../../test/verify_hm_matrix.py) | `Release` (`--mode=exact` vs HM 20.0) | 234 / 234 PASS (+ 1 `EXPECTED_HM_REJECT`) | `CU_TU_MATRIX: 56`, `EDGE_STRESS: 14 (+1 P3-EDGE-06)`, `QP_SWEEP: 52`, `TILES_WPP_SLICE: 16`, `TOOL_FLAGS_96: 96` |

## 3. So sánh RAM đỉnh, FPS CPU, BD-rate và tải phần cứng (`quick_9f` và `screen_content_9f`)

Toàn bộ các lượt đo hiệu năng chạy bằng [benchmark_edabk.py](../../test/benchmark_edabk.py) trên bản `Release` chuẩn qua 4 QP `{22, 27, 32, 37}` và bắt buộc kiểm tra giải mã `TAppDecoderStatic` khớp từng byte `rec.yuv` trên từng lượt (20 / 20 lượt `1x1 fast` và 80 / 80 lượt Tiles `fast`). Mốc so sánh (`Δ RAM`, `Δ FPS`, `Δ BD-rate`) được tính trực tiếp so với kết quả báo cáo [Issue #6](issue-06-tiles-wpp-slices.md).

### 3.1. Trung bình BD-rate so với `edabk-exact` (1 Tile)

| Tập kiểm | Cấu hình `--mode=fast` | BD-Y vs `exact` | ΔBD-Y vs Issue #6 | BD-YUV vs `exact` | ΔBD-YUV vs Issue #6 | Trạng thái `TAppDecoderStatic` |
|---|---|---:|---:|---:|---:|---|
| `quick_9f` (4 clip, 1T) | `1x1` Tile | `+4.28%` | `0.00%` | `+3.32%` | `0.00%` | 16 / 16 EXACT |
| `quick_9f` (4 clip, 1T) | `2x1` Tiles (`LFCrossTile=1`) | `+4.71%` | `0.00%` | `+3.76%` | `0.00%` | 16 / 16 EXACT |
| `quick_9f` (4 clip, 1T) | `2x1` Tiles (`LFCrossTile=0`) | `+4.75%` | `0.00%` | `+3.81%` | `0.00%` | 16 / 16 EXACT |
| `quick_9f` (4 clip, 1T) | `2x2` Tiles (`LFCrossTile=1`) | `+5.38%` | `0.00%` | `+4.40%` | `0.00%` | 16 / 16 EXACT |
| `quick_9f` (4 clip, 1T) | `2x2` Tiles (`LFCrossTile=0`) | `+5.50%` | `0.00%` | `+4.55%` | `0.00%` | 16 / 16 EXACT |
| `screen_content_9f` (Class F, 1T) | `1x1` Tile | `+4.67%` | `0.00%` | `+4.82%` | `0.00%` | 4 / 4 EXACT |
| `screen_content_9f` (Class F, 1T) | `2x1` Tiles (`LFCrossTile=1`) | `+5.14%` | `0.00%` | `+5.30%` | `0.00%` | 4 / 4 EXACT |
| `screen_content_9f` (Class F, 1T) | `2x1` Tiles (`LFCrossTile=0`) | `+5.19%` | `0.00%` | `+5.35%` | `0.00%` | 4 / 4 EXACT |
| `screen_content_9f` (Class F, 1T) | `2x2` Tiles (`LFCrossTile=1`) | `+5.94%` | `0.00%` | `+6.12%` | `0.00%` | 4 / 4 EXACT |
| `screen_content_9f` (Class F, 1T) | `2x2` Tiles (`LFCrossTile=0`) | `+6.06%` | `0.00%` | `+6.26%` | `0.00%` | 4 / 4 EXACT |

### 3.2. Số đo tại QP 32 và chênh lệch RAM / FPS so với Issue #6 (`1x1 fast` và Tiles)

| Clip | Cấu hình | QP32 FPS (1T) | ΔFPS vs #6 | QP32 Peak RAM | ΔRAM vs #6 | QP32 Bitrate | QP32 Y-PSNR |
|---|---|---:|---:|---:|---:|---:|---:|
| `FourPeople_720p60` | `exact` (`1x1`) | 0.45 | `-0.02` | 37.8 MiB | `-13.1 MiB (-25.7%)` | 11375.7 kbps | 38.409 dB |
| `FourPeople_720p60` | `fast` (`1x1`) | 1.57 | `-0.08` | 14.9 MiB | `-34.3 MiB (-69.7%)` | 11690.7 kbps | 38.272 dB |
| `FourPeople_720p60` | `fast-t2x1-lf1` / `lf0` | 1.60 / 1.52 | `-0.06` / `-0.14` | 14.9 / 15.0 MiB | `-34.1` / `-34.1 MiB` | 11733.7 / 11733.6 kbps | 38.278 / 38.275 dB |
| `FourPeople_720p60` | `fast-t2x2-lf1` / `lf0` | 1.53 / 1.46 | `-0.13` / `-0.21` | 14.9 / 15.0 MiB | `-34.0` / `-34.2 MiB` | 11825.9 / 11825.3 kbps | 38.274 / 38.263 dB |
| `KristenAndSara_720p60` | `exact` (`1x1`) | 0.50 | `-0.01` | 37.0 MiB | `-13.3 MiB (-26.4%)` | 8095.6 kbps | 39.424 dB |
| `KristenAndSara_720p60` | `fast` (`1x1`) | 1.98 | `-0.04` | 14.4 MiB | `-34.2 MiB (-70.4%)` | 8371.7 kbps | 39.342 dB |
| `KristenAndSara_720p60` | `fast-t2x1-lf1` / `lf0` | 1.91 / 1.84 | `-0.11` / `-0.17` | 14.7 / 14.7 MiB | `-34.2` / `-34.2 MiB` | 8459.1 / 8458.7 kbps | 39.350 / 39.347 dB |
| `KristenAndSara_720p60` | `fast-t2x2-lf1` / `lf0` | 1.80 / 1.70 | `-0.20` / `-0.31` | 14.7 / 14.8 MiB | `-34.2` / `-33.9 MiB` | 8541.4 / 8540.7 kbps | 39.343 / 39.337 dB |
| `PedestrianArea_1080p25` | `exact` (`1x1`) | 0.23 | `-0.01` | 75.7 MiB | `-29.2 MiB (-27.8%)` | 5092.2 kbps | 39.359 dB |
| `PedestrianArea_1080p25` | `fast` (`1x1`) | 0.86 | `-0.03` | 23.9 MiB | `-75.0 MiB (-75.8%)` | 5219.7 kbps | 39.266 dB |
| `PedestrianArea_1080p25` | `fast-t2x1-lf1` / `lf0` | 0.83 / 0.82 | `-0.06` / `-0.05` | 23.9 / 23.7 MiB | `-74.9` / `-75.1 MiB` | 5240.6 / 5240.0 kbps | 39.269 / 39.268 dB |
| `PedestrianArea_1080p25` | `fast-t2x2-lf1` / `lf0` | 0.77 / 0.80 | `-0.12` / `-0.09` | 23.8 / 23.6 MiB | `-75.2` / `-75.4 MiB` | 5275.8 / 5275.4 kbps | 39.268 / 39.263 dB |
| `Tractor_1080p25` | `exact` (`1x1`) | 0.20 | `-0.01` | 79.8 MiB | `-29.7 MiB (-27.1%)` | 12671.0 kbps | 37.804 dB |
| `Tractor_1080p25` | `fast` (`1x1`) | 0.54 | `-0.04` | 24.3 MiB | `-76.0 MiB (-75.8%)` | 12778.1 kbps | 37.757 dB |
| `Tractor_1080p25` | `fast-t2x1-lf1` / `lf0` | 0.52 / 0.54 | `-0.05` / `-0.03` | 24.4 / 24.3 MiB | `-75.8` / `-76.1 MiB` | 12823.5 / 12823.5 kbps | 37.756 / 37.753 dB |
| `Tractor_1080p25` | `fast-t2x2-lf1` / `lf0` | 0.50 / 0.53 | `-0.08` / `-0.04` | 24.7 / 24.8 MiB | `-75.7` / `-75.5 MiB` | 12872.6 / 12872.6 kbps | 37.759 / 37.754 dB |
| `BasketballDrillText_832x480_50` | `exact` (`1x1`) | 0.91 | `-0.05` | 20.3 MiB | `-6.0 MiB (-22.8%)` | 7311.2 kbps | 35.479 dB |
| `BasketballDrillText_832x480_50` | `fast` (`1x1`) | 2.71 | `-0.13` | 10.6 MiB | `-15.0 MiB (-58.6%)` | 7453.2 kbps | 35.364 dB |
| `BasketballDrillText_832x480_50` | `fast-t2x1-lf1` / `lf0` | 2.62 / 2.46 | `-0.21` / `-0.38` | 10.7 / 10.6 MiB | `-14.9` / `-14.9 MiB` | 7493.7 / 7494.7 kbps | 35.362 / 35.360 dB |
| `BasketballDrillText_832x480_50` | `fast-t2x2-lf1` / `lf0` | 2.62 / 2.69 | `-0.20` / `-0.15` | 10.8 / 10.8 MiB | `-14.9` / `-14.9 MiB` | 7557.4 / 7557.7 kbps | 35.362 / 35.356 dB |

### 3.3. Số đo tải phần cứng `build-stats` (`1x1` Tile `--mode=fast`, QP 32)

| Clip | TU/CTU | maxTU/CTU | RDOQ/CTU | CABAC_est/CTU | CABAC_estBit/CTU |
|---|---:|---:|---:|---:|---:|
| `FourPeople_720p60` | 1027.9 | 2032 | 493.2 | 0.0 | 0.0 |
| `KristenAndSara_720p60` | 789.8 | 2028 | 370.6 | 0.0 | 0.0 |
| `PedestrianArea_1080p25` | 944.9 | 2000 | 361.9 | 0.0 | 0.0 |
| `Tractor_1080p25` | 1592.0 | 2028 | 905.2 | 0.0 | 0.0 |
| `BasketballDrillText_832x480_50` | 1338.1 | 2088 | 755.8 | 0.0 | 0.0 |

### Nhận xét rút ra
- Giảm RAM đỉnh rất mạnh và ổn định theo độ phân giải: 1080p trên `--mode=fast` giảm từ ~99-100 MiB xuống còn ~23.6-24.8 MiB (giảm 75-76%); 720p giảm từ ~49 MiB xuống ~14.4-15.0 MiB (giảm ~70%); phần bộ nhớ còn lại chủ yếu là `orgFrame` đầu vào + `outRecPic` `recPlanes` và nhị phân tiến trình.
- Giữ nguyên 100% đường cong BD-rate (`ΔBD = 0.00%`) dưới trần `NFR-02`: Tất cả 10 tổ hợp (`1x1`, `2x1-lf1/0`, `2x2-lf1/0` trên `quick_9f` và `screen_content_9f`) giữ nguyên từng thập phân BD-rate (`+4.28%` -> `+5.50%` trên `quick_9f` dưới trần `+8.0%..+8.5%`; `+4.67%` -> `+6.06%` trên `screen_content_9f` dưới trần `+9.0%`) và giải mã khớp từng byte với `TAppDecoderStatic`.
- Sẵn sàng kiến trúc 1-pass cho FPGA ZCU104: Dữ liệu RDO, Deblocking, quyết định SAO cố định điểm và ghi bitstream CABAC đều hoàn tất trong đúng 1 lượt quét CTU bằng các line buffer có cận trên cố định.
