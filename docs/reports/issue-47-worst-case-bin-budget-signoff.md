# Báo cáo Issue #47: Van an toàn Worst-Case Bin/Byte Budget & Nghiệm thu Gen 2.2 (`gen2.2-tq-opt`)

## 1. Mục tiêu, phạm vi và bảo toàn hợp đồng

- Nhánh: `feat/issue-47-worst-case-bin-budget` (tách từ `main` `6f491b1` sau khi merge PR `#50` / `#46`).
- Khóa cận cứng **bin-rate** và **dung lượng bitstream mỗi CTU** ở mọi ca cực biên (`QP=0..51` / nhiễu trắng / CTU biên `64×56`, `64×48`) **không cần thêm `I_PCM` vào DBF/SAO/CABAC RTL**, **không gọi `CABACWriter`/`BinEncoder`** (`HW-01.4`), **không gây drift `rec.yuv`** và **`0%` đổi SHA256 trên video chuẩn `QP 22..37`**.
- **Bảo toàn 100% hợp đồng RTL `#16`/`#17` và `--mode=exact`**: `0` diff trên `Transform.cpp`, `Quant.cpp`, `CABACWriter.{h,cpp}`, `BinEncoder.{h,cpp}`, thân hàm `quantIntRdoq()`, và `StaticRateTable::quantCbpBits`.

| Tệp | Thay đổi chính |
|---|---|
| [FixedPointQuant.h](../../source/Lib/CommonLib/FixedPointQuant.h), [FixedPointQuant.cpp](../../source/Lib/CommonLib/FixedPointQuant.cpp) | Thêm `repairSdhParityMonotonic()` sửa chẵn-lẻ `Sign Data Hiding` đơn điệu 1 bước sau khi cắt hệ số cao tần. |
| [StaticRateEstimator.h](../../source/Lib/EncoderLib/StaticRateEstimator.h), [StaticRateEstimator.cpp](../../source/Lib/EncoderLib/StaticRateEstimator.cpp) | Thêm `countCoefRemainExGolombBins()`, `countCoeffLevelsBins()` (khớp bit-exact `CABACWriter::codeCoeffLevels`) và `countTransformTreeHeaderBins()` (DFS lặp trên stack cố định 32 phần tử). |
| [IntraRdoSearch.h](../../source/Lib/EncoderLib/IntraRdoSearch.h), [IntraRdoSearch.cpp](../../source/Lib/EncoderLib/IntraRdoSearch.cpp) | Bổ sung `buildMinimalZeroRqt()` (không cấp phát động) và `reconstructTuFromCoeffs()` (tái tạo nhân quả từ hệ số đã chốt bằng `inverseBlock`, ghi đồng thời cả `m_bestRec[0]` và `m_ctuRecCanvas`). |
| [FlatEncCu.h](../../source/Lib/EncoderLib/FlatEncCu.h), [FlatEncCu.cpp](../../source/Lib/EncoderLib/FlatEncCu.cpp) | Khóa `kMaxBinsPerCtu = 24,576`, `kSaoHeaderHeadroomBins = 128`, `kMaxIntraBinsPerCtu = 24,448`; triển khai `countIntraCtuBinsUpperBound()`, `enforceCtuBinBudget()` (Tier 1/2/3) và `buildMinimalZeroFallbackCtu()`. |
| [ModelTests.cpp](../../source/App/ModelTests/ModelTests.cpp) | Siết assertion `bcW.maxCabacBinsPerCtu <= FlatEncCu::kMaxBinsPerCtu` trong `testBenchCountersCabacAndTileImbalance()` và thêm `testIssue47WorstCaseBinByteSafetyValve()` (khớp bin `4×4..32×32`, unit test SDH Case 1/2, stress nhiễu trắng `64×64`, `192×120`, `512×120 2x1-lf0-s3`). |
| [PROJECT_SPEC.md](../PROJECT_SPEC.md) | Đồng bộ đặc tả giao diện phần cứng `Gen 2.2`: `allowTs4x4[256]`, `StreamingCtuSaoStats 864 B`, `quantIntParallelRdoq()`, `SliceMode=3, SliceArgument=1`, van an toàn CABAC `24,576` bins / `16,384 B`, và trạng thái `4k_evaluation`. |

## 2. Kiến trúc van an toàn nhân quả 3 tầng (`0` drift, `0` tăng `TU/RDOQ`)

Ngưỡng được chọn trên đỉnh thực đo video chuẩn (`full_90f`: `11,194` bins / `1,248 B`; `Class F`: `17,246` bins / `1,958 B`; nhiễu trắng `QP=0` trước `#47`: `85,961` bins / `9,347 B`):
- `FlatEncCu::kMaxBinsPerCtu = 24,576` (`24 Ki` bins tổng cả CTU, bao gồm SAO + bit kết thúc `trm`).
- `FlatEncCu::kSaoHeaderHeadroomBins = 128` bins dự phòng SAO header + `trm`.
- `FlatEncCu::kMaxIntraBinsPerCtu = 24,448` bins dành riêng cho Intra header + residual.
- `CtuStreamPipeline::kMaxCabacBytesPerCtu8Bit = 16,384 B` (dung lượng bộ đệm dự trữ trước / ngưỡng kiểm chứng mỗi CTU; không phải bộ giới hạn flush byte FIFO vật lý — số byte thực tế được chặn gián tiếp thông qua `kMaxBinsPerCtu = 24,576`, đo thực tế `<= 2,747 B`).

Luồng xử lý chạy duy nhất tại nút gốc `d == 0` của `FlatEncCu::compressCtuCore`, **không gọi `forwardBlockFixedPoint`** nên không làm tăng `TU/CTU`, `RDOQ/CTU` hay `SATD/CTU`:

1. **Tier 1 (đường nhanh bình thường):** tính cận trên bảo thủ `estIntraBins = headerBins + residBins` (`headerBins` dùng cận cứng `85` node split + `part_mode` + `6 × numPUs` luma mode + `3` chroma mode + `countTransformTreeHeaderBins`; `residBins` dùng `countCoeffLevelsBins` + `tsEligible`). Nếu `<= 24,448` → thoát ngay (`0%` tác động video chuẩn).
2. **Tier 2 (cắt tần số cao nhân quả + sửa SDH đơn điệu + tái tạo `inverseBlock`):**
   - Xóa metadata CTU trong `pic.pcs` (hàng 0 và cột 0 của `m_ctuRecCanvas` vẫn giữ nguyên biên trên/trái từ CTU lân cận).
   - Duyệt lần lượt các leaf và RQT theo đúng thứ tự Z-order nhân quả (stack lặp cố định 32 phần tử). Phân bổ ngân sách **không phép chia nguyên động** theo hằng số `(availResidualBins * tuPels * 43690ull) >> 28` (`43,690 × 6,144 <= 2^28`, cộng dồn phần dư `carriedSurplus` từ TB trước), giữ trọn cam kết `0` phép chia nguyên động trên toàn bộ đường nóng CTU RDO/SAO/Tier-2 của `--mode=fast`.
   - Với TB có `curBins > tuBudget`, tìm nhị phân `keepCount` theo thứ tự scan ngược trên bộ đệm stack tĩnh. Sau mỗi phép cắt (nếu bật `signDataHiding`), gọi `repairSdhParityMonotonic()` trên từng CG `4×4` thỏa `lastNZ - firstNZ >= SBH_THRESHOLD`: nếu sai chẵn-lẻ `(cgAbsSum & 1) != firstSignBit`, giảm `1` đơn vị độ lớn ở hệ số cuối cùng có `|c| >= 2` trong `(firstNZ, lastNZ]`; nếu mọi hệ số trong đoạn đó đều `|c| == 1`, đặt `coeff[lastNZ] = 0`. Cách này giữ nguyên `firstNZ` và dấu, đảo chẵn-lẻ trong 1 bước duy nhất và đếm lại bin ngay để bảo đảm nằm trong `tuBudget`.
   - Mọi TB (cả bị cắt lẫn giữ nguyên, vì pixel tham chiếu từ TB trước có thể đã thay đổi) đều chạy `reconstructTuFromCoeffs()` (`predictIntra` + `inverseBlock` / `zeroTuBlock`), ghi đồng bộ vào **cả** `m_bestRec[0]` (đầu vào Stage 2 DBF) **và** `m_ctuRecCanvas` (reference cho TB/CU kế tiếp), rồi công bố leaf vào `pic.pcs`.
3. **Tier 3 (backstop cứng `CBF = 0` tối thiểu):** chỉ chạy nếu sau Tier 2 vẫn vượt `kMaxIntraBinsPerCtu` (hoặc `headerBins >= kMaxIntraBinsPerCtu`). Dựng cây chia nhỏ tối thiểu khớp đúng biên ảnh (`SIZE_2Nx2N`, `DC_IDX`, `DM_CHROMA_IDX`, toàn bộ `CBF = 0`), tái tạo từ prediction thuần và ghi đồng bộ cả hai buffer trước khi vào DBF/SAO.

## 3. Bằng chứng `0%` đổi SHA256 và `0` kích hoạt trên video chuẩn (`QP 22..37`)

Tất cả các lượt `quick_9f` (`1x1`) và `screen_content_9f` (`1x1`) được giải mã đối chứng bằng HM 20.0 `TAppDecoderStatic` (`100%` byte-exact):

| Tập dữ liệu | `avgTU / maxTU` | `avgRDOQ` | `maxBins` (so với trần `24,448`) | `maxBytes` (so với `16,384 B`) | Đối chiếu báo cáo `#46` |
|---|---:|---:|---:|---:|---|
| `quick_9f` (`1x1`, 4 clip × 4 QP) | `971.8 / 1,553` | `618.6` | **`11,084`** (`0` trigger) | `1,243 B` | **Khớp tuyệt đối** |
| `screen_content_9f` (`Class F`, `1x1`) | `1,149.1 / 1,655` | `805.0` | **`17,246`** (`0` trigger) | `1,958 B` | **Khớp tuyệt đối** |
| `full_90f` (CI run `51836554720`, `ce8047a` — trước `#47`) | `975.1–977.1 / 1,557` | `620.9–623.0` | **`11,194`** (`<< 24,448`, `0` trigger) | `1,248 B` | Không đổi SHA256 do `0` trigger (cần chạy lại nếu muốn Artifact gắn SHA sau `#47`) |

Ngoài ra, `CliIoRegression` (`204/204` ca) **PASS 100%** trên cả 3 cấu hình build mà không cần sửa bất kỳ mã SHA256 ghim nào trong `test/test_cli_io.py`.

## 4. Kết quả stress test nhiễu trắng `QP = 0..51` (100% HM 20.0 byte-exact)

| Ca kiểm tra (`random.Random(42)`, `SAO=1`) | Build | Số ca / QP | `maxBins` (≤ `24,576`) | `maxBytes` (≤ `16,384 B`) | `Annex-B` (`QP=0`) | HM Decode |
|---|---|---:|---:|---:|---:|---|
| `64×64` (`1x1`) toàn dải `QP = 0..51` | `build-stats` | **`52/52`** | **`24,473`** (`QP=16..32`: `24,466–24,472`) | `2,747 B` | `2,739 B` (`-70.9%` vs `9,402 B`) | **EXACT** |
| `64×64` (`1x1`) `QP = {0,1,2,4,6,8,10,22,51}` | `build-asan` | **`9/9`** | `<= 24,473` | `<= 2,747 B` | `2,739 B` | **EXACT** |
| `192×120` biên `64×56` `QP = {0,4,10}` | `stats` + `asan` | **`6/6`** | `24,046–24,059` | `2,564–2,649 B` | `15,813 B` | **EXACT** |
| `1920×1080` `2x1-lf0-s3` (510 CTU) `QP = {0,4,22,51}` | `build-stats` | **`4/4`** | `24,065` (`QP=0`) / `24,477` (`QP=22`) | `2,661 B` | `1,328,630 B` (`-71.6%` vs `4,673,686 B`) | **EXACT** |
| `3840×2160` `2x1-lf0-s3` (2,040 CTU) `QP = 0` | `build-stats` | **`1/1`** | **`24,190`** (`avg = 23,939.78`) | `2,656 B` | `5,313,452 B` | **EXACT** |

Chi tiết đại diện trên `64×64` (`QP = 0..51`): `QP=0` `23,981` (`ctx=4,947`, `ep=19,033`, `2,659 B`), `QP=10` `23,891` (`2,570 B`), `QP=22` `24,467` (`2,614 B`), `QP=32` `24,466` (`2,730 B`), `QP=37` `19,952` (`2,335 B`), `QP=45` `12,515` (`1,363 B`), `QP=51` `3,540` (`370 B`).
Chỉ số `TU` trên `1920×1080 2x1-lf0-s3 QP=0`: `maxTU = 1,888` (`avgTU = 1,868.27`), trên `3840×2160 2x1-lf0-s3 QP=0`: `maxTU = 1,888` (`avgTU = 1,871.81`, `avgRDOQ = 1,871.81`, `maxSATD = 167,488`) — giữ nguyên tuyệt đối cận `<= 2,016` và xác nhận `0` cuộc gọi `forwardBlockFixedPoint` phụ.

*(Biên dự phòng `SAO + trm` theo chuẩn HEVC tối đa `119 <= 128` bins `kSaoHeaderHeadroomBins`, thực tế ghi nhận `<= 29` bins. Sau khi khử phép chia động cuối cùng trong Tier 2 bằng hằng số `43690 >> 28 + carriedSurplus`, lượt tái kiểm chứng `18/18` ca `stats` + `build-asan` — gồm `64×64 QP ∈ {0,4,16,22,32,51}`, `192×120 QP ∈ {0,4}`, `1920×1080 2x1-lf0-s3 QP ∈ {0,22}` — đều PASS 100% HM 20.0 byte-exact với `64×64 QP=0: 23,671` bins / `2,630 B`, `QP=16: 24,469` bins, `192×120 QP=0/4: 23,655/23,678` bins, `1080p S3 QP=0/22: 23,733/24,473` bins, `maxBytes = 2,728 B`.)*

## 5. Kết quả `4k_evaluation` (`3840×2160`, 2,040 CTU gồm hàng biên `64×48`)

**Ghi chú nguồn dữ liệu (phương pháp luận):** Do kho dataset cục bộ chưa có chuỗi JVET Class A 4K gốc, chuỗi thử 4 frame `3840×2160` (`49,766,400 B`, `sha256` prefix `f006e99e511f280b`) được ghép mosaic không gian `2×2` xác định từ 2 chuỗi `1080p25` sẵn có (`TL = Tractor`, `TR = PedestrianArea`, `BL = PedestrianArea`, `BR = Tractor`). Phép đo này nhằm kiểm chứng **thông lượng Release CPU, Peak RAM, xử lý CTU biên `64×48`, van an toàn 4K và giải mã HM 20.0 byte-exact** — **không** dùng thay thế phép đo BD-rate trên video JVET Class A 4K gốc (và bố cục đối xứng trái/phải tạo tỷ lệ cân tải `Tile = 1.000×`; độ lệch tải bất đối xứng thực tế tham chiếu từ `full_90f 2x1-lf0` là `TU 1.132×`, `Bins 1.276×`).

| Cấu hình | `QP` | `FPS` (Release) | `Peak MiB` | `kbps` (`60 fps`) | `maxBins` | `maxBytes` | HM 20.0 Decode |
|---|---:|---:|---:|---:|---:|---:|---|
| `1x1` | `22` / `27` / `32` / `37` | `0.129 / 0.158 / 0.184 / 0.205` | `75.7 / 75.0 / 74.5 / 74.3` | `271,546.8 / 153,924.1 / 89,531.8 / 52,672.7` | `11,069 / 7,187 / 4,585 / 3,219` | `1,236 / 787 / 519 / 363` | **EXACT** |
| `2x1-lf0` | `22` / `27` / `32` / `37` | `0.124 / 0.150 / 0.179 / 0.228` | `75.5 / 74.9 / 74.5 / 74.2` | `271,307.6 / 153,707.0 / 89,284.3 / 52,533.1` | `11,069 / 7,187 / 4,585 / 3,192` | `1,236 / 788 / 519 / 365` | **EXACT** |
| `2x1-lf0-s3` | `22` / `27` / `32` / `37` | `0.137 / 0.169 / 0.204 / 0.232` | `75.3 / 74.7 / 74.6 / 74.4` | `271,310.9 / 153,710.2 / 89,287.6 / 52,536.7` | `11,069 / 7,187 / 4,585 / 3,192` | `1,236 / 788 / 519 / 365` | **EXACT** |

Chi tiết bộ đếm phần cứng `build-stats` trên `4K 2x1-lf0-s3`:

| `QP` | `avgTU` | `maxTU` | `avgRDOQ` | `avg TU_pels` | `maxSATD` | `maxBins` | `maxBytes` | `Tile Imb (TU/SATD/Bins)` |
|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| `22` | `1,261.99` | `1,557` | `1,032.17` | `76,790.21` | `170,736` | `11,069` | `1,236 B` | `1.000 / 1.000 / 1.000` |
| `27` | `1,133.41` | `1,530` | `793.02` | `74,013.36` | `170,128` | `7,187` | `788 B` | `1.000 / 1.000 / 1.000` |
| `32` | `1,004.47` | `1,510` | `614.14` | `70,880.68` | `168,400` | `4,585` | `519 B` | `1.000 / 1.000 / 1.000` |
| `37` | `863.31` | `1,505` | `464.68` | `67,110.84` | `168,448` | `3,192` | `365 B` | `1.000 / 1.000 / 1.000` |
| `0` (nhiễu trắng) | `1,871.81` | `1,888` | `1,871.81` | `88,892.91` | `167,488` | **`24,190`** | `2,656 B` | `1.000 / 1.000 / 1.000` |

### Tóm tắt bàn giao ngân sách chu kỳ `4K60 @ 250 MHz` cho RTL `#15–#19`

Với `2` nhân Tile ở `250 MHz` (`4,085 chu kỳ/CTU/nhân`):
- **TQ (`TU_pels/CTU`):** mosaic 4K `QP=22` đạt `76,790` mẫu/CTU (`full_90f 2x1-lf0`: `68,296` avg / `79,241` max trên `Tractor QP=22`) → đường `16-wide` đơn lý tưởng cần **`4,269–4,953 cycles/CTU`** (`+4.5%..+21.3%` vượt `4,085`), nên `#17 v2` nên thiết kế **2 engine TQ `16-wide` / nhân** (`32 samples/cycle`), đẩy **`Fmax >= 300 MHz`**, hoặc tiếp tục tối ưu `TU_pels/CTU`, đồng thời xử lý phụ thuộc liên-CG (`prevCgHadGt1`, `uiSigCoeffGroupFlag`) và chuỗi `pGoRice` 16 bước.
- **CABAC (`bins/CTU`):** natural đỉnh `11,194` bins/CTU (`2.74 bins/cycle` @ `4,085` chu kỳ); cực biên sau `#47` khóa cứng ở **`24,576` bins/CTU** (`6.02 bins/cycle` nếu xét đơn CTU, giảm **`3.5×`** từ `85,961` bins trước `#47`) và `<= 2,747 B` (`<< 16 KiB/CTU`). Cần định cỡ FIFO đầu vào CABAC + cơ chế backpressure `tready` theo biên này khi tích hợp `#16`–`#18`.

## 6. Kết quả kiểm chứng nghiệm thu (`VER-01`)

| Hạng mục | Kết quả | Ghi chú |
|---|---|---|
| Biên dịch 3 cấu hình (`build/`, `build-stats/`, `build-asan/`) | **PASS** | `0` cảnh báo dưới `-Wall -Wextra -Werror` |
| `build/` (Release, `OFF`) `ctest` | **3/3 PASS** | `33.09s` (`ModelTests` `23.22s`, `CliIoRegression` `8.33s`, `BenchmarkUtilsTest` `1.54s`) |
| `build-stats/` (Release, `ON`) `ctest` | **3/3 PASS** | `33.94s` (`ModelTests` `24.03s`, `CliIoRegression` `8.36s`, `BenchmarkUtilsTest` `1.55s`) |
| `build-asan/` (Debug ASan/UBSan + leak detection, `ON`) `ctest` | **3/3 PASS** | `603.85s` (`ModelTests` `479.44s`, `CliIoRegression` `122.46s`, `BenchmarkUtilsTest` `1.95s`; `0` lỗi bộ nhớ/UB/leak) |
| `python3 test/verify_standalone_all_intra.py` | **6/6 PASS** | Khớp từng byte với HM 20.0 |
| `python3 test/verify_hm_matrix.py` | **237/237 PASS** | Cộng 1 ca `EXPECTED_HM_REJECT` (`P3-EDGE-06`) |
| Stress test nhiễu trắng `QP=0..51` + `4k_evaluation` | **PASS 100%** | Toàn bộ `84` lượt (`52+9+6+4+12+1`) giải mã HM 20.0 `rec.yuv` byte-exact, `<= 24,576` bins & `<= 16,384 B` |
| Audit tĩnh hợp đồng RTL `#16`/`#17` | **PASS** | `0` diff trên `Transform.cpp`, `Quant.cpp`, `CABACWriter.{h,cpp}`, `BinEncoder.{h,cpp}`, thân `quantIntRdoq()` |
| Audit tĩnh `float`/`double` | **PASS** | `0` `float`/`double` trong các tệp đường nóng đã sửa |
| Audit `NFR-04.3` | **PASS** | `0` đường dẫn tuyệt đối cá nhân trong mã nguồn và tài liệu |

*Sẵn sàng gắn tag `gen2.2-tq-opt` sau khi người dùng duyệt & merge PR `#51` (`Closes #47`) để mở lại bàn giao `#15`, `#17`, `#18` cho `@nbaduc311`.*
