# Báo cáo Issue #28 (`G21-01`): Đo tải RMD/TU theo CTU và loại bỏ bản sao ảnh gốc

## 1. Mục tiêu và phạm vi thực hiện

- Nhánh: `feat/issue-28-rmd-tu-counters-orig-view` (tách từ `main` `73b26c5`, đối chứng byte-exact với tag `gen2-all-intra-ip` tại `e6ea55c`).
- Các thay đổi chính:
  - Mở rộng `BenchCounters` ([BenchCounters.h](../../source/Lib/CommonLib/BenchCounters.h)), gắn hook tại `TrQuant` ([TrQuant.cpp](../../source/Lib/CommonLib/TrQuant.cpp)), `FlatEncCu` ([FlatEncCu.cpp](../../source/Lib/EncoderLib/FlatEncCu.cpp)) và `IntraSearch` ([IntraSearch.cpp](../../source/Lib/EncoderLib/IntraSearch.cpp)), cập nhật dòng `BenchStats:` ở `EncApp` ([main.cpp](../../source/App/EncApp/main.cpp)) và bộ thu thập trong [test/benchmark_edabk.py](../../test/benchmark_edabk.py).
  - Các bộ đếm thêm mới (`EDABK_ENABLE_BENCH_COUNTERS=ON`, chỉ dùng biến POD cố định, không cấp phát động hay sắp xếp): `RMD_calls`, `SATD_samples`, `TU_calls` / `TU_samples`, phân bố `TU` theo kích thước `4×4`, `8×8`, `16×16`, `32×32` cùng giá trị `Average` và `Max` theo CTU. Khi `EDABK_ENABLE_BENCH_COUNTERS=OFF`, mọi macro thu gọn thành `((void)0)`.
  - Ý nghĩa thực tế các bộ đếm Transform/Quant: theo điểm đặt hook tại [TrQuant.cpp](../../source/Lib/CommonLib/TrQuant.cpp#L103), `TU_calls` và `TU_samples` đếm **tổng số lượt thử xử lý khối Transform/Quant** (bao gồm cả nhánh `TransformSkip`, chưa tách riêng số phép biến đổi DCT/DST) và **chưa phản ánh riêng số lượt `inverseBlock`** (vốn bị bỏ qua khi khối toàn 0 `uiAbsSum == 0`).
  - Loại bỏ mảng `std::array<YuvBlock, kMaxCuDepth> m_orig` và phép chép `m_orig[0] -> m_orig[d]` trong `FlatEncCu` ([FlatEncCu.h](../../source/Lib/EncoderLib/FlatEncCu.h), [FlatEncCu.cpp](../../source/Lib/EncoderLib/FlatEncCu.cpp)), thay bằng 1 vùng đệm `m_ctuOrig` kết hợp view `CPelBuf` đúng stride và tọa độ cục bộ CTU.
- Ghi nhận tách biệt phép đo: thời gian chạy (`FPS`) và `Peak MiB` đo trên build Release sạch (`EDABK_ENABLE_BENCH_COUNTERS=OFF`), toàn bộ số đếm phần cứng đo trên build Release riêng bật `EDABK_ENABLE_BENCH_COUNTERS=ON`. Trong `test/benchmark_edabk.py`, mọi lượt chạy `--stats-encoder` đều kiểm khớp từng byte bitstream `s.hevc == out.hevc` với build tắt counters và báo lỗi nếu thiếu `BenchStats:`; mọi ca `--mode=fast` đều qua giải mã đối chứng từng byte với HM 20.0 `TAppDecoderStatic`.

## 2. Đối chiếu bit-exact với `gen2-all-intra-ip` và tác động bỏ chép `m_orig`

### 2.1. Kiểm tra `str.bin` và `rec.yuv` (0-byte diff)

So sánh trực tiếp đầu ra `EncApp` của `#28` với `EncApp` biên dịch từ tag `gen2-all-intra-ip` (`e6ea55c`) trên **22/22 ca** (cả `--mode=exact` và `--mode=fast`):

| Nhóm ca kiểm tra | Cấu hình | `--mode=exact` | `--mode=fast` |
|---|---|---:|---:|
| Biên QP (`256×256`, 2 frame) | `QP = 0, 22, 32, 51` | 4/4 khớp 100% | 4/4 khớp 100% |
| Padding biên (`136×104`, `130×98`, `66×66`, 2 frame) | `ConformanceWindowMode=1`, `QP=27` (gồm padding thực sự không chia hết 8) | 3/3 khớp 100% | 3/3 khớp 100% |
| Tiles đều (`512×256`, 2 frame) | `2×2` uniform, `LFCrossTileBoundaryFlag=0/1` | 2/2 khớp 100% | 2/2 khớp 100% |
| Tiles không đều (`1024×256`, 2 frame) | `2×1` (`12+4`), `LFCrossTileBoundaryFlag=0` | 1/1 khớp 100% | 1/1 khớp 100% |
| WPP (`256×256`, 2 frame) | `WaveFrontSynchro=1`, `QP=27` | 1/1 khớp 100% | 1/1 khớp 100% |
| Multi-Slice (`SliceMode=1` & `SliceMode=3`) | `SliceArgument=4` (`256×256`), `SliceArgument=1` + Tiles `2×2` (`512×256`) | 2/2 khớp 100% | 2/2 khớp 100% |

Tổng cộng `26/26` ca trùng khớp hoàn toàn cả `str.bin` lẫn `rec.yuv` và đúng từng byte bitrate/PSNR trên toàn bộ `quick_9f` và `screen_content_9f`.

### 2.2. Tác động thời gian và RAM trước/sau bỏ chép `m_orig[0] -> m_orig[d]` (`1x1`, Release `OFF`)

| Clip | QP | Trước (`73b26c5`) Thời gian / FPS / Peak MiB | Sau (`#28`) Thời gian / FPS / Peak MiB | Chênh thời gian |
|---|---:|---:|---:|---:|
| `FourPeople_720p60` | 22 | `8.010s` / `1.12` / `15.4` | `7.900s` / `1.14` / `15.3` | `-1.4%` |
| `FourPeople_720p60` | 27 | `6.480s` / `1.39` / `14.9` | `6.440s` / `1.40` / `15.2` | `-0.6%` |
| `FourPeople_720p60` | 32 | `5.470s` / `1.65` / `15.2` | `5.540s` / `1.62` / `15.2` | `+1.3%` |
| `FourPeople_720p60` | 37 | `4.640s` / `1.94` / `15.1` | `4.710s` / `1.91` / `15.2` | `+1.5%` |
| `KristenAndSara_720p60` | 22 | `7.070s` / `1.27` / `15.3` | `6.890s` / `1.31` / `15.3` | `-2.5%` |
| `KristenAndSara_720p60` | 27 | `5.520s` / `1.63` / `15.2` | `5.520s` / `1.63` / `15.4` | `0.0%` |
| `KristenAndSara_720p60` | 32 | `4.680s` / `1.92` / `14.9` | `4.670s` / `1.93` / `15.1` | `-0.2%` |
| `KristenAndSara_720p60` | 37 | `3.880s` / `2.32` / `15.1` | `3.780s` / `2.38` / `15.2` | `-2.6%` |
| `PedestrianArea_1080p25` | 22 | `18.020s` / `0.50` / `25.1` | `17.530s` / `0.51` / `25.0` | `-2.7%` |
| `PedestrianArea_1080p25` | 27 | `12.950s` / `0.69` / `24.8` | `12.990s` / `0.69` / `24.8` | `+0.3%` |
| `PedestrianArea_1080p25` | 32 | `10.260s` / `0.88` / `24.9` | `10.280s` / `0.88` / `24.6` | `+0.2%` |
| `PedestrianArea_1080p25` | 37 | `8.300s` / `1.08` / `24.7` | `8.300s` / `1.08` / `24.7` | `0.0%` |
| `Tractor_1080p25` | 22 | `24.040s` / `0.37` / `25.2` | `23.090s` / `0.39` / `25.2` | `-4.0%` |
| `Tractor_1080p25` | 27 | `19.270s` / `0.47` / `25.2` | `19.310s` / `0.47` / `25.2` | `+0.2%` |
| `Tractor_1080p25` | 32 | `16.020s` / `0.56` / `25.1` | `16.120s` / `0.56` / `24.9` | `+0.6%` |
| `Tractor_1080p25` | 37 | `13.490s` / `0.67` / `24.8` | `13.940s` / `0.65` / `24.9` | `+3.3%` |
| `BasketballDrillText_832x480_50` | 22 | `5.120s` / `1.76` / `10.8` | `5.070s` / `1.78` / `10.8` | `-1.0%` |
| `BasketballDrillText_832x480_50` | 27 | `4.020s` / `2.24` / `10.8` | `4.060s` / `2.22` / `10.7` | `+1.0%` |
| `BasketballDrillText_832x480_50` | 32 | `3.240s` / `2.78` / `10.7` | `3.240s` / `2.78` / `10.6` | `0.0%` |
| `BasketballDrillText_832x480_50` | 37 | `2.590s` / `3.47` / `10.7` | `2.650s` / `3.40` / `10.7` | `+2.3%` |

Nhận xét: loại bỏ copy `m_orig` giúp loại hoàn toàn `3` bản sao `YuvBlock` tương đương `36 KiB` trong C++ (`sizeof(Pel) = 2` byte, tức `18 KiB` ở dạng mẫu 8-bit `ap_uint<8>`) và làm sạch đường dẫn dữ liệu trước khi tách `IntraPreAnalysis` / `IntraRdoSearch`. Trên CPU đơn luồng, độ lệch thời gian nằm trong nhiễu đo (~`-4.0%` đến `+3.3%`) vì nút thắt thời gian thực tế nằm ở `SATD` 35 mode và vòng xử lý Transform/Quant.

## 3. Số liệu tải RMD/SATD/TU trên `quick_9f` và `screen_content_9f` (`QP 22, 27, 32, 37`)

Mọi phép đo dưới đây có `CABAC_est/CTU = 0.0` và `CABAC_estBit/CTU = 0.0`. Cặp giá trị ghi theo định dạng `Avg (Max)` trên CTU.

### 3.1. Cấu hình `1x1` (`edabk-fast (1T)`)

| Tập / Clip | QP | FPS | Peak MiB | `RMD/CTU` | `SATD_pels/CTU` | `TU/CTU` | `TU_pels/CTU` |
|---|---:|---:|---:|---:|---:|---:|---:|
| `FourPeople_720p60` (`quick_9f`) | 22 | 1.14 | 15.3 | `217.3 (341)` | `583,507 (716,800)` | `1,357.3 (2,080)` | `74,804 (93,184)` |
| `FourPeople_720p60` | 27 | 1.40 | 15.2 | `185.1 (341)` | `551,360 (716,800)` | `1,176.7 (2,044)` | `70,577 (92,608)` |
| `FourPeople_720p60` | 32 | 1.62 | 15.2 | `158.4 (341)` | `523,562 (716,800)` | `1,027.9 (2,032)` | `66,952 (92,416)` |
| `FourPeople_720p60` | 37 | 1.91 | 15.2 | `128.7 (321)` | `490,777 (705,600)` | `862.7 (1,924)` | `62,685 (90,688)` |
| `KristenAndSara_720p60` (`quick_9f`) | 22 | 1.31 | 15.3 | `174.5 (341)` | `537,790 (716,800)` | `1,120.5 (2,060)` | `68,902 (92,864)` |
| `KristenAndSara_720p60` | 27 | 1.63 | 15.4 | `143.0 (341)` | `494,037 (716,800)` | `934.6 (2,048)` | `63,250 (92,672)` |
| `KristenAndSara_720p60` | 32 | 1.93 | 15.1 | `117.5 (341)` | `463,900 (716,800)` | `789.8 (2,028)` | `59,322 (92,352)` |
| `KristenAndSara_720p60` | 37 | 2.38 | 15.2 | `91.0 (329)` | `430,222 (710,080)` | `639.5 (1,961)` | `54,970 (91,264)` |
| `PedestrianArea_1080p25` (`quick_9f`) | 22 | 0.51 | 25.0 | `254.9 (341)` | `622,997 (716,800)` | `1,567.3 (2,104)` | `79,976 (93,568)` |
| `PedestrianArea_1080p25` | 27 | 0.69 | 24.8 | `193.8 (341)` | `576,010 (716,800)` | `1,236.0 (2,036)` | `73,530 (92,480)` |
| `PedestrianArea_1080p25` | 32 | 0.88 | 24.6 | `140.7 (337)` | `524,500 (714,560)` | `944.9 (2,000)` | `66,881 (91,904)` |
| `PedestrianArea_1080p25` | 37 | 1.08 | 24.7 | `97.9 (324)` | `473,262 (705,600)` | `702.2 (1,929)` | `60,351 (90,624)` |
| `Tractor_1080p25` (`quick_9f`) | 22 | 0.39 | 25.2 | `302.2 (341)` | `671,326 (716,800)` | `1,819.4 (2,068)` | `86,378 (92,992)` |
| `Tractor_1080p25` | 27 | 0.47 | 25.2 | `285.7 (341)` | `658,678 (716,800)` | `1,723.7 (2,044)` | `84,525 (92,608)` |
| `Tractor_1080p25` | 32 | 0.56 | 24.9 | `260.9 (341)` | `640,322 (716,800)` | `1,592.0 (2,028)` | `82,018 (92,352)` |
| `Tractor_1080p25` | 37 | 0.65 | 24.9 | `219.6 (337)` | `609,596 (714,560)` | `1,376.9 (1,996)` | `77,872 (91,840)` |
| `BasketballDrillText_832x480_50` (`screen_content_9f`) | 22 | 1.78 | 10.8 | `292.3 (341)` | `643,804 (716,800)` | `1,806.4 (2,164)` | `83,620 (94,528)` |
| `BasketballDrillText_832x480_50` | 27 | 2.22 | 10.7 | `257.0 (341)` | `622,584 (716,800)` | `1,597.7 (2,140)` | `80,158 (94,144)` |
| `BasketballDrillText_832x480_50` | 32 | 2.78 | 10.6 | `209.9 (337)` | `588,476 (714,560)` | `1,338.1 (2,088)` | `75,337 (93,312)` |
| `BasketballDrillText_832x480_50` | 37 | 3.40 | 10.7 | `163.0 (333)` | `545,253 (712,320)` | `1,076.3 (2,004)` | `69,649 (91,968)` |

### 3.2. Cấu hình `2x2-lf0` (`edabk-fast-t2x2-lf0 (1T)`)

| Tập / Clip | QP | FPS | Peak MiB | `RMD/CTU` | `SATD_pels/CTU` | `TU/CTU` | `TU_pels/CTU` |
|---|---:|---:|---:|---:|---:|---:|---:|
| `FourPeople_720p60` (`quick_9f`) | 22 | 1.07 | 15.2 | `217.5 (341)` | `583,699 (716,800)` | `1,358.1 (2,068)` | `74,826 (92,992)` |
| `FourPeople_720p60` | 27 | 1.32 | 14.9 | `185.4 (341)` | `551,621 (716,800)` | `1,178.3 (2,048)` | `70,612 (92,672)` |
| `FourPeople_720p60` | 32 | 1.54 | 15.0 | `158.8 (341)` | `523,860 (716,800)` | `1,030.2 (2,024)` | `66,994 (92,288)` |
| `FourPeople_720p60` | 37 | 1.85 | 15.2 | `129.8 (329)` | `492,336 (710,080)` | `869.4 (1,964)` | `62,886 (91,328)` |
| `KristenAndSara_720p60` (`quick_9f`) | 22 | 1.25 | 15.1 | `175.6 (341)` | `538,991 (716,800)` | `1,126.8 (2,068)` | `69,057 (92,992)` |
| `KristenAndSara_720p60` | 27 | 1.58 | 15.1 | `143.6 (341)` | `495,162 (716,800)` | `938.5 (2,044)` | `63,392 (92,608)` |
| `KristenAndSara_720p60` | 32 | 1.89 | 15.3 | `118.7 (337)` | `465,532 (714,560)` | `796.8 (2,008)` | `59,529 (92,032)` |
| `KristenAndSara_720p60` | 37 | 2.27 | 15.2 | `92.1 (329)` | `432,807 (710,080)` | `646.8 (1,956)` | `55,298 (91,200)` |
| `PedestrianArea_1080p25` (`quick_9f`) | 22 | 0.49 | 24.8 | `255.4 (341)` | `623,348 (716,800)` | `1,570.0 (2,108)` | `80,022 (93,632)` |
| `PedestrianArea_1080p25` | 27 | 0.67 | 24.7 | `194.5 (341)` | `576,508 (716,800)` | `1,239.7 (2,036)` | `73,596 (92,480)` |
| `PedestrianArea_1080p25` | 32 | 0.84 | 24.8 | `141.9 (337)` | `525,762 (714,560)` | `951.4 (2,000)` | `67,043 (91,904)` |
| `PedestrianArea_1080p25` | 37 | 1.03 | 24.6 | `99.1 (324)` | `474,801 (705,600)` | `709.0 (1,929)` | `60,548 (90,624)` |
| `Tractor_1080p25` (`quick_9f`) | 22 | 0.37 | 25.4 | `302.4 (341)` | `671,432 (716,800)` | `1,820.2 (2,072)` | `86,393 (93,056)` |
| `Tractor_1080p25` | 27 | 0.47 | 25.2 | `286.0 (341)` | `658,861 (716,800)` | `1,725.0 (2,048)` | `84,551 (92,672)` |
| `Tractor_1080p25` | 32 | 0.56 | 24.8 | `261.4 (341)` | `640,794 (716,800)` | `1,594.8 (2,024)` | `82,080 (92,288)` |
| `Tractor_1080p25` | 37 | 0.66 | 24.7 | `220.6 (341)` | `610,416 (716,800)` | `1,382.0 (2,016)` | `77,979 (92,160)` |
| `BasketballDrillText_832x480_50` (`screen_content_9f`) | 22 | 1.77 | 10.8 | `292.8 (341)` | `644,055 (716,800)` | `1,808.9 (2,164)` | `83,658 (94,528)` |
| `BasketballDrillText_832x480_50` | 27 | 2.25 | 10.8 | `258.2 (341)` | `623,431 (716,800)` | `1,604.2 (2,140)` | `80,276 (94,144)` |
| `BasketballDrillText_832x480_50` | 32 | 2.74 | 10.7 | `211.6 (337)` | `589,694 (714,560)` | `1,347.3 (2,088)` | `75,504 (93,312)` |
| `BasketballDrillText_832x480_50` | 37 | 3.37 | 10.8 | `165.1 (329)` | `546,943 (710,080)` | `1,087.7 (2,004)` | `69,870 (91,968)` |

## 4. Phân bố `TU count` theo kích thước (`4×4..32×32`, chuyển giao `#17`)

Bảng dưới trích từ `1x1` (`2x2-lf0` chênh dưới 1% tương ứng với phần reset qua biên Tile), định dạng `Avg (Max)` trên 1 CTU:

| Clip | QP | `4×4` / CTU | `8×8` / CTU | `16×16` / CTU | `32×32` / CTU | Tổng `TU/CTU` |
|---|---:|---:|---:|---:|---:|---:|
| `FourPeople_720p60` | 22 | `952.2 (1,600)` | `288.5 (352)` | `101.9 (112)` | `14.7 (16)` | `1,357.3 (2,080)` |
| `FourPeople_720p60` | 27 | `795.1 (1,564)` | `266.1 (352)` | `100.8 (112)` | `14.7 (16)` | `1,176.7 (2,044)` |
| `FourPeople_720p60` | 32 | `666.8 (1,552)` | `246.9 (352)` | `99.7 (112)` | `14.6 (16)` | `1,027.9 (2,032)` |
| `FourPeople_720p60` | 37 | `526.2 (1,444)` | `224.2 (352)` | `97.7 (112)` | `14.6 (16)` | `862.7 (1,924)` |
| `KristenAndSara_720p60` | 22 | `750.0 (1,580)` | `256.0 (352)` | `99.9 (112)` | `14.6 (16)` | `1,120.5 (2,060)` |
| `KristenAndSara_720p60` | 27 | `603.2 (1,568)` | `220.7 (352)` | `96.3 (112)` | `14.5 (16)` | `934.6 (2,048)` |
| `KristenAndSara_720p60` | 32 | `482.6 (1,548)` | `198.5 (352)` | `94.2 (112)` | `14.4 (16)` | `789.8 (2,028)` |
| `KristenAndSara_720p60` | 37 | `358.4 (1,484)` | `175.3 (352)` | `91.6 (112)` | `14.2 (16)` | `639.5 (1,961)` |
| `PedestrianArea_1080p25` | 22 | `1,136.1 (1,624)` | `312.7 (352)` | `103.7 (112)` | `14.9 (16)` | `1,567.3 (2,104)` |
| `PedestrianArea_1080p25` | 27 | `826.6 (1,556)` | `291.3 (352)` | `103.3 (112)` | `14.9 (16)` | `1,236.0 (2,036)` |
| `PedestrianArea_1080p25` | 32 | `572.7 (1,520)` | `255.1 (352)` | `102.2 (112)` | `14.9 (16)` | `944.9 (2,000)` |
| `PedestrianArea_1080p25` | 37 | `374.3 (1,452)` | `213.3 (352)` | `99.7 (112)` | `14.8 (16)` | `702.2 (1,929)` |
| `Tractor_1080p25` | 22 | `1,362.2 (1,588)` | `334.4 (352)` | `107.5 (112)` | `15.3 (16)` | `1,819.4 (2,068)` |
| `Tractor_1080p25` | 27 | `1,272.1 (1,564)` | `329.1 (352)` | `107.2 (112)` | `15.3 (16)` | `1,723.7 (2,044)` |
| `Tractor_1080p25` | 32 | `1,148.0 (1,548)` | `321.6 (352)` | `107.1 (112)` | `15.3 (16)` | `1,592.0 (2,028)` |
| `Tractor_1080p25` | 37 | `945.7 (1,516)` | `309.2 (352)` | `106.7 (112)` | `15.3 (16)` | `1,376.9 (1,996)` |
| `BasketballDrillText_832x480_50` | 22 | `1,366.5 (1,684)` | `322.9 (352)` | `102.5 (112)` | `14.5 (16)` | `1,806.4 (2,164)` |
| `BasketballDrillText_832x480_50` | 27 | `1,160.3 (1,660)` | `320.4 (352)` | `102.5 (112)` | `14.5 (16)` | `1,597.7 (2,140)` |
| `BasketballDrillText_832x480_50` | 32 | `914.4 (1,608)` | `306.7 (352)` | `102.5 (112)` | `14.5 (16)` | `1,338.1 (2,088)` |
| `BasketballDrillText_832x480_50` | 37 | `682.3 (1,524)` | `277.4 (352)` | `102.1 (112)` | `14.5 (16)` | `1,076.3 (2,004)` |

## 5. Cực đại quan sát và cận trên lý thuyết ở cấu hình mặc định (`64×64`, `--mode=fast`)

- Khác với `TU count` (`4×4` chiếm khoảng `53%–76%` số lượt thử), tổng diện tích `TU_samples` (bao gồm cả nhánh thử `TransformSkip`, chưa tách riêng DCT/DST hay `inverseBlock`) trên `quick_9f` và `screen_content_9f` nằm trong khoảng `54,970–86,393` mẫu/CTU (cực đại quan sát `94,528` mẫu/CTU).
- Tổng diện tích đánh giá RMD (`SATD_samples/CTU`) nằm trong khoảng `430,222–671,432` mẫu/CTU; tỷ lệ `SATD_pels / TU_pels` theo giá trị trung bình đạt `7.70×–7.84×`. Lưu ý đây là tỷ lệ số mẫu giữa hai phép đo phần mềm, không đồng nghĩa `SATD` tiêu tốn tài nguyên hoặc chu kỳ RTL gấp `7.8×` so với khối Transform/Quant.
- **Điều kiện áp dụng của cận trên trong bảng dưới (chốt phạm vi cho RTL `#17`):**
  - Các cận lý thuyết `341` RMD, `716,800` mẫu SATD, `2,272` lượt TU và `96,256` mẫu TU **chỉ áp dụng cho cấu hình mặc định**: `MaxCUWidth = 64`, `MaxCUHeight = 64`, `MaxPartitionDepth = 4`, `QuadtreeTULog2MinSize = 2`, `QuadtreeTULog2MaxSize = 5`, `QuadtreeTUMaxDepthIntra = 1`, `TransformSkip = 1`, `TransformSkipLog2MaxSize = 2`, `TransformSkipFast = 1`.
  - Khi đổi sang các cấu hình hình học khác vẫn hợp lệ ở C++ (ví dụ giảm `QuadtreeTULog2MaxSize` hoặc đặt `TransformSkipFast = 0`), tải thử TU có thể tăng cao hơn nhiều (`<= 8,192` lượt TU trên ca nhiễu `64×64` đã thử nghiệm). Khuyến nghị **khóa cấu hình mặc định** trên cho pha RTL Gen 2.1 (`#17`) thay vì thiết kế phần cứng dư thừa cho mọi tổ hợp biên.

| Chỉ số / CTU `64×64` (cấu hình mặc định) | Cực đại quan sát (`quick_9f` / `2x2`) | Cực đại quan sát (`screen_content_9f`) | Cận trên lý thuyết & ca nhiễu `QP=0` | Giải thích cận trên lý thuyết |
|---|---:|---:|---:|---|
| `RMD calls` | `341` | `341` | `341` | `1 (64×64) + 4 (32×32) + 16 (16×16) + 64 (8×8) + 256 (4×4)` |
| `SATD samples` | `716,800` | `716,800` | `716,800` | `35` mode × `5` tầng × `4,096` mẫu |
| `TU 32×32` (lượt thử TQ) | `16` | `16` | `16` | Depth 0 (`2×4=8`) + Depth 1 (`4×2×1=8`) |
| `TU 16×16` (lượt thử TQ) | `112` | `112` | `112` | Depth 0 Chroma (`40`) + Depth 1 Chroma (`40`) + Depth 2 Luma (`32`) |
| `TU 8×8` (lượt thử TQ) | `352` | `352` | `352` | Depth 2 Chroma (`160`) + Depth 3 `2Nx2N` Luma (`64×3=192`) |
| `TU 4×4` (lượt thử TQ + TS) | `1,628` | `1,684` | `1,792` | Depth 3 `2Nx2N` Chroma (`256`) + Depth 3 `NxN` Luma (`1,024`) + Chroma (`<= 512` khi đủ điều kiện TS) |
| Tổng `TU count` | `2,108` | `2,164` | `2,272` | Tổng 4 kích thước khi mọi khối `8×8 NxN` đều bật 2 lượt TS ở Luma và Chroma |
| `TU samples` | `93,632` | `94,528` | `96,256` | `16×1024 + 112×256 + 352×64 + 1792×16` |

## 6. Tổng hợp kiểm chứng (`VER-01` và `HW-01`)

| Hạng mục kiểm tra | Kết quả | Ghi chú |
|---|---|---|
| Release `-Wall -Wextra -Werror` (`OFF` và `ON`) | PASS | `39/39` target không cảnh báo |
| `build-stats/bin/ModelTests` (`BenchCounters` + zero-heap) | PASS | Gồm `testBenchCountersExactGeometry()` (`64×64`, `80×80` cắt biên, `64×64 QP=0` chạm cận `341 / 716,800 / 2,272 / 96,256`, padding thực sự `130×98`/`66×66`, `exact`) và V05 không cấp phát heap |
| Release `ctest` (`EDABK_ENABLE_BENCH_COUNTERS=OFF`) | 2/2 PASS | `ModelTests` (`24.95s`) + `CliIoRegression` (`8.17s`) |
| `test/test_cli_io.py --require-hm-decoder` | 181/181 PASS | Toàn bộ giải mã đối chiếu HM |
| Đối chiếu `gen2-all-intra-ip` (`str.bin` và `rec.yuv`) | 26/26 PASS | Cả `--mode=exact` và `--mode=fast` (gồm padding thực sự `130×98` và `66×66`), `0` byte sai khác |
| `verify_standalone_all_intra.py` (`--mode=exact`) | 6/6 PASS | Khớp từng byte với HM 20.0 |
| `verify_hm_matrix.py` (`--mode=exact`) | 234/234 PASS | Cộng 1 ca `P3-EDGE-06` HM từ chối theo tài liệu |
| Debug ASan/UBSan/LSan `ctest` | 2/2 PASS | Sạch lỗi bộ nhớ, số học và rò rỉ |
| Kiểm tra tĩnh (`py_compile`, `ZERO_FLOAT_OK`, không đường dẫn cá nhân) | PASS | Không `float`/`double` ở 8 tệp fast-path, không đường dẫn máy cá nhân ở các tệp PR |
