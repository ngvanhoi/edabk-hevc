# Báo cáo Issue #44: Mở rộng `BenchCounters` (CABAC bins/bytes, lệch tải Tile), `SSIM` và `4k_evaluation`

## 1. Mục tiêu và phạm vi thay đổi

- Nhánh: `feat/issue-44-bench-cabac-tile-ssim` (tách từ `main` `3790532`, đối chiếu byte-exact với `docs/reports/data/issue-32-results.json` của `gen2.1-rmd-opt`).
- Tính chất: **0% thay đổi bitstream/recon**, giữ nguyên toàn bộ hợp đồng bit-exact với RTL `#16`/`#17` (`--mode=exact`, `Transform.cpp`, `Quant::dequant`, `quantIntRdoq`/`quantCbpBits`, logic `CABACWriter`/`BinEncoder`).
- Tuân thủ `HW-01`: không cấp phát động, không `float`/`double` trong hot-path CTU; mảng đếm theo Tile dùng kích thước cố định `kMaxTrackedTiles = 64u`.

| Nhóm tệp | Thay đổi chính |
|---|---|
| [BenchCounters.h](../../source/Lib/CommonLib/BenchCounters.h) | Bổ sung bộ đếm `CABAC` thực theo CTU/toàn lượt chạy (`cabacCtxBins`, `cabacEpBins`, `cabacTrmBins`, `maxCabacBinsPerCtu`, `cabacBytes`, `maxCabacBytesPerCtu`) và mảng tải theo Tile (`tileCtuCount`, `tileTuCalls`, `tileSatdSamples`, `tileCabacBins`); thêm `beginFrame`, `beginCtu(tileIdx)`, `beginCabacCtu`, `incCabacCtxBin`, `addCabacEpBins`, `incCabacTrmBin`, `endCabacCtu`. Khi `EDABK_ENABLE_BENCH_COUNTERS=OFF`, mọi macro thu gọn thành no-op. |
| [EncLib.cpp](../../source/Lib/EncoderLib/EncLib.cpp), [FlatEncCu.cpp](../../source/Lib/EncoderLib/FlatEncCu.cpp), [EncCu.cpp](../../source/Lib/EncoderLib/EncCu.cpp) | Gọi `EDABK_BENCH_BEGIN_FRAME(numTiles)` trong `encodePicture` và chuyển sang `EDABK_BENCH_BEGIN_CTU_TILE(pic.tileIdxMap[ctuRsAddr])` để ghi nhận tải theo đúng chỉ số Tile. |
| [BinEncoder.cpp](../../source/Lib/EncoderLib/BinEncoder.cpp) | Gắn hook đếm bin thực trong `encodeBin` (`CTX`), `encodeBinEP`/`encodeBinsEP` (`EP`), `encodeBinTrm` (`TRM`); không gắn vào `BitEstimator` và không gắn vào `encodeAlignedBinsEP`. |
| [EncSlice.cpp](../../source/Lib/EncoderLib/EncSlice.cpp) | Gắn `EDABK_BENCH_BEGIN_CABAC_CTU` / `EDABK_BENCH_END_CABAC_CTU` trong `encodeSingleCtu`. Với CTU kết thúc substream dùng `substreams[uiSubStrm].getNumberOfWrittenBits()` (tránh đếm kép sau `BinEncoder::finish()`), với CTU giữa substream dùng `binEncoder.getNumWrittenBits()`. |
| [main.cpp](../../source/App/EncApp/main.cpp) | Xuất bổ sung cuối dòng `BenchStats:`: `CABAC_ctx_bins/CTU`, `max_CABAC_ctx_bins/CTU`, `CABAC_ep_bins/CTU`, `max_CABAC_ep_bins/CTU`, `CABAC_trm_bins/CTU`, `CABAC_bins/CTU`, `max_CABAC_bins/CTU`, `CABAC_bytes/CTU`, `max_CABAC_bytes/CTU`, `Tiles`, `Tile_TU_imbalance`, `Tile_SATD_imbalance`, `Tile_bins_imbalance`. |
| [benchmark_edabk.py](../../test/benchmark_edabk.py) | Thêm `compute_ssim` (`ffmpeg -lavfi ssim=shortest=1`), `ssim_to_db` (`-10*log10(1 - ssim)`), `bd_rate_ssim_pct` tùy chọn trong `compute_bdrate_vs_anchor` (chỉ xuất khi đủ 4 điểm QP có `ssim` ở cả anchor và target), hỗ trợ `--set 4k_evaluation` và mở rộng `parse_bench_stats` tương thích ngược cho các trường CABAC/Tile. |
| [ModelTests.cpp](../../source/App/ModelTests/ModelTests.cpp), [test_benchmark_edabk.py](../../test/test_benchmark_edabk.py) | Thêm `testBenchCountersCabacAndTileImbalance()` (phủ `Fast` `1x1`, `2x1-lf0`, `2x1-lf0-s3`, `Exact` `1x1`, lệch tải Tile bất đối xứng, nhiễu trắng `64×64 QP=0` `<= 16,384 B`) và 3 unit test Python cho parser tương thích ngược, `SSIM`/`BD-SSIM`, và CLI `--set 4k_evaluation`. |

## 2. Kết quả kiểm chứng (`VER-01`)

| Hạng mục | Kết quả | Ghi chú |
|---|---|---|
| `build/` (Release, `EDABK_ENABLE_BENCH_COUNTERS=OFF`) `ctest` | **3/3 PASS** | `ModelTests`, `CliIoRegression`, `BenchmarkUtilsTest` |
| `build-stats/` (Release, `EDABK_ENABLE_BENCH_COUNTERS=ON`) `ctest` | **3/3 PASS** | Bao gồm `testBenchCountersCabacAndTileImbalance()` |
| `build-asan/` (Debug ASan/UBSan + leak detection, `ON`) `ctest` | **3/3 PASS** | 0 lỗi bộ nhớ, undefined behavior hay leak |
| `python3 -m unittest discover -s test -p test_benchmark_edabk.py` | **29/29 PASS** | Gồm 3 test mới của `#44` |
| `python3 test/verify_standalone_all_intra.py` | **6/6 PASS** | Khớp từng byte với HM 20.0 |
| `python3 test/verify_hm_matrix.py` | **237/237 PASS** | Cộng 1 ca `EXPECTED_HM_REJECT` (`P3-EDGE-06`) |
| `quick_9f` (`1x1`, `2x1-lf0`, `2x1-lf0-s3`, `2x2-lf0` × 4 clip × 4 QP) | **64/64 PASS** | Build Release và Stats khớp từng byte bitstream; `TAppDecoderStatic` giải mã 100% byte-exact |
| Đối chiếu SHA256 bitstream & recon với `issue-32-results.json` (`gen2.1-rmd-opt`) | **48/48 MATCH** | Khớp toàn bộ `1x1`, `2x1-lf0`, `2x2-lf0` (16 điểm QP mỗi cấu hình) |

## 3. Baseline `CABAC`, `Tile imbalance` và `SSIM` trên `quick_9f`

Đo bằng `gcc`/`c++` (`Ubuntu 15.2.0-16ubuntu1 15.2.0`) tại commit gốc `3790532`, 4 clip × 4 QP `{22, 27, 32, 37}`.

### 3.1. Cực đại toàn tập theo cấu hình Tile/Slice

| Cấu hình | `max_CABAC_ctx/CTU` | `max_CABAC_ep/CTU` | `max_CABAC_bins/CTU` | `max_CABAC_bytes/CTU` | `max Tile Imb (TU / SATD / Bins)` |
|---|---:|---:|---:|---:|---:|
| `1x1` | `6,152` | `5,024` | `11,052` | `1,224 B` | `1.000 / 1.000 / 1.000` |
| `2x1-lf0` | `6,152` | `5,024` | `11,052` | `1,224 B` | `1.148 / 1.024 / 1.274` |
| `2x1-lf0-s3` (`SliceMode=3, Arg=1`) | `6,152` | `5,024` | `11,052` | `1,224 B` | `1.148 / 1.024 / 1.274` |
| `2x2-lf0` | `6,152` | `5,024` | `11,052` | `1,224 B` | `1.410 / 1.154 / 1.793` |

Ghi chú phần cứng: trên video tự nhiên `quick_9f`, cực đại `11,052 bins/CTU` và `1,224 B/CTU` xuất hiện tại `PedestrianArea_1080p25 QP=22`. Lệch tải `CABAC bins` ở `2x2-lf0` lên tới **`1.793×`** (`FourPeople_720p60 QP=37`), cao hơn rõ rệt so với `2x1-lf0` / `2x1-lf0-s3` (**`1.274×`**). Lưu ý: `Tile_*_imbalance` trong `EncApp` ([main.cpp](../../source/App/EncApp/main.cpp)) được tính trên tổng tải cộng dồn theo từng Tile qua toàn bộ chuỗi frame đã mã hóa (9 frame trên `quick_9f`), không phải cực đại của từng frame riêng lẻ.

### 3.2. Chi tiết `quick_9f` với cấu hình mục tiêu `2x1-lf0-s3`

| Clip | QP | Bitrate (kbps) | Y-PSNR (dB) | SSIM | `CABAC_ctx/CTU` (Avg / Max) | `CABAC_ep/CTU` (Avg / Max) | `CABAC_bins/CTU` (Avg / Max) | `CABAC_bytes/CTU` (Avg / Max) | `Tile Imb` (TU / SATD / Bins) |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| `FourPeople_720p60` | 22 | `30878.9` | `43.724` | `0.98074` | `1542.2 / 5119` | `926.2 / 3666` | `2469.5 / 8143` | `268.1 / 896` | `1.031 / 1.002 / 1.227` |
| `FourPeople_720p60` | 27 | `19090.7` | `41.165` | `0.97280` | `1018.4 / 3707` | `528.5 / 2330` | `1547.9 / 5590` | `165.8 / 601` | `1.079 / 1.001 / 1.253` |
| `FourPeople_720p60` | 32 | `11806.9` | `38.259` | `0.96057` | `675.0 / 2492` | `302.1 / 1315` | `978.0 / 3591` | `102.5 / 386` | `1.121 / 1.000 / 1.266` |
| `FourPeople_720p60` | 37 | `7181.6` | `35.123` | `0.94072` | `435.9 / 1677` | `172.5 / 754` | `609.3 / 2307` | `62.4 / 246` | `1.148 / 1.001 / 1.274` |
| `KristenAndSara_720p60` | 22 | `23142.1` | `44.354` | `0.98077` | `1148.3 / 4896` | `678.6 / 3816` | `1827.9 / 8425` | `200.9 / 954` | `1.018 / 1.004 / 1.074` |
| `KristenAndSara_720p60` | 27 | `14025.3` | `42.016` | `0.97415` | `745.9 / 3553` | `378.1 / 2383` | `1125.0 / 5904` | `121.8 / 660` | `1.019 / 1.012 / 1.112` |
| `KristenAndSara_720p60` | 32 | `8532.1` | `39.311` | `0.96426` | `483.5 / 2690` | `213.9 / 1488` | `698.4 / 4088` | `74.1 / 444` | `1.010 / 1.014 / 1.162` |
| `KristenAndSara_720p60` | 37 | `5182.4` | `36.387` | `0.94950` | `310.7 / 1915` | `123.2 / 909` | `435.0 / 2757` | `45.0 / 291` | `1.025 / 1.018 / 1.201` |
| `PedestrianArea_1080p25` | 22 | `18520.4` | `42.979` | `0.97311` | `1162.7 / 6152` | `547.4 / 5024` | `1711.1 / 11052` | `181.8 / 1224` | `1.040 / 1.023 / 1.115` |
| `PedestrianArea_1080p25` | 27 | `9542.7` | `41.186` | `0.96244` | `624.3 / 4453` | `274.6 / 3107` | `899.8 / 7383` | `93.8 / 804` | `1.049 / 1.024 / 1.082` |
| `PedestrianArea_1080p25` | 32 | `5281.0` | `39.275` | `0.94932` | `360.5 / 2796` | `146.0 / 1995` | `507.5 / 4698` | `52.0 / 527` | `1.029 / 1.023 / 1.050` |
| `PedestrianArea_1080p25` | 37 | `3041.3` | `37.112` | `0.93225` | `215.5 / 2034` | `80.5 / 1279` | `297.0 / 3146` | `30.1 / 359` | `1.011 / 1.022 / 1.041` |
| `Tractor_1080p25` | 22 | `38755.7` | `43.036` | `0.98076` | `2112.5 / 4843` | `1376.8 / 4155` | `3490.3 / 8882` | `380.2 / 988` | `1.003 / 1.001 / 1.069` |
| `Tractor_1080p25` | 27 | `22081.7` | `40.438` | `0.96572` | `1278.0 / 3334` | `726.7 / 2344` | `2005.7 / 5438` | `216.7 / 606` | `1.007 / 1.001 / 1.073` |
| `Tractor_1080p25` | 32 | `12850.5` | `37.751` | `0.94224` | `794.7 / 2214` | `383.6 / 1323` | `1179.3 / 3450` | `126.2 / 383` | `1.017 / 1.001 / 1.078` |
| `Tractor_1080p25` | 37 | `7482.6` | `34.928` | `0.90759` | `490.0 / 1429` | `201.6 / 773` | `692.6 / 2086` | `73.6 / 231` | `1.028 / 1.001 / 1.087` |

Điểm nổi bật so với `2x2-lf0` (QP=22 / QP=37): trên `FourPeople_720p60`, lệch tải `Tile Imb` tăng từ `1.031 / 1.002 / 1.227` lên `1.187 / 1.127 / 1.629` (QP=22) và từ `1.148 / 1.001 / 1.274` lên `1.410 / 1.142 / 1.793` (QP=37); trên `KristenAndSara_720p60`, lệch tải bins tăng lên `1.424` (QP=22) và `1.663` (QP=37).

### 3.3. BD-rate trực tiếp giữa các cấu hình Tile/Slice (`quick_9f`)

| So sánh | `FourPeople_720p60` (Y / YUV / SSIM) | `KristenAndSara_720p60` | `PedestrianArea_1080p25` | `Tractor_1080p25` | Trung bình 4 clip |
|---|---:|---:|---:|---:|---:|
| **`2x1-lf0-s3` vs `2x1-lf0`** | `+0.0247% / +0.0243% / +0.0246%` | `+0.0346% / +0.0340% / +0.0342%` | `+0.0233% / +0.0226% / +0.0217%` | `+0.0093% / +0.0090% / +0.0087%` | **`+0.0230% / +0.0225% / +0.0223%`** |
| `2x1-lf0` vs `1x1` | `+0.3363% / +0.3246% / +0.2867%` | `+0.8345% / +0.8769% / +0.9492%` | `+0.2778% / +0.2882% / +0.3103%` | `+0.3158% / +0.3028% / +0.3060%` | `+0.4411% / +0.4481% / +0.4631%` |
| `2x2-lf0` vs `1x1` | `+1.09% / +1.07% / +1.06%` | `+1.65% / +1.71% / +1.82%` | `+0.91% / +0.92% / +0.93%` | `+0.63% / +0.62% / +0.64%` | `+1.0700% / +1.0800% / +1.1125%` |

Nhận xét: tách 1 Tile = 1 Slice độc lập (`2x1-lf0-s3`) chỉ tốn thêm **`+0.0230%` BD-Y** (`+0.0223%` BD-SSIM) so với `2x1-lf0`, đổi lại mỗi Tile phát hành bitstream độc lập ngay khi xử lý xong mà không phụ thuộc header slice chung.

## 4. Stress test nhiễu trắng xác định (`random.Random(42)`)

Cả 3 ca `--mode=fast` dưới đây đều được giải mã đối chứng bằng HM 20.0 `TAppDecoderStatic` khớp 100% từng byte `rec.yuv`.

| Ca kiểm tra | Chế độ | `CABAC_ctx/CTU` | `CABAC_ep/CTU` | `CABAC_bins/CTU` | `CABAC_bytes/CTU` | Ghi chú |
|---|---|---:|---:|---:|---:|---|
| `64×64 QP=0` (`1x1`) | `--mode=fast` | `12,694` | `71,854` | **`84,549`** | **`9,212 B`** | `TU=2,272`, `RDOQ=2,272`, `TRM=1`, Annex-B `9,292 B` |
| `1920×1080 QP=0` (`2x1-lf0-s3`, 510 CTU) | `--mode=fast` | max `12,696` | max `72,522` | max **`85,218`** (avg `83,796.4`) | max **`9,230 B`** (avg `9,074.1 B`) | Trong ngân sách `16,384 B/CTU` |
| `64×64 QP=22` (`1x1`) | `--mode=fast` | `10,150` | `31,179` | **`41,330`** | **`4,372 B`** | Cao gấp `3.74×` cực đại trên `quick_9f` |

Dù `CABAC_bytes/CTU` cực đại (`9,230 B`) vẫn còn dư địa so với ngưỡng `16,384 B/CTU`, lượng bin **`85,218 bins/CTU`** (`7.7×` cực đại video tự nhiên `11,052`) gây áp lực trực tiếp lên thông lượng bin-rate của CABAC phần cứng. Cơ chế van an toàn giới hạn worst-case bin/byte budget được tách riêng sang Issue `#47` để đo và nghiệm thu sau các tối ưu kiến trúc ở `#45` và `#46`.
