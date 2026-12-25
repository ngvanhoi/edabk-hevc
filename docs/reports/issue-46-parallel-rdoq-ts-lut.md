# Báo cáo Issue #46: Song song hóa `Parallel-RDOQ` trong CG `4×4`, cắt tỉa `TransformSkip 4×4` winner-only và mở rộng LUT `QP 0..51`

## 1. Mục tiêu, phạm vi và bảo toàn hợp đồng

- Nhánh: `feat/issue-46-dzq-parallel-rdoq-ts-lut` (tách từ `main` `8a3de4e` sau khi merge PR `#49` / `#45`).
- Chiến lược **"Hướng 1 có bảo hiểm"**:
  - **Bảo toàn 100% hợp đồng RTL `#16`/`#17` và `--mode=exact`**: `0` diff trên `Transform.cpp`, `Quant.cpp`, `CABACWriter.{h,cpp}`, `BinEncoder.{h,cpp}`, **thân hàm `quantIntRdoq()`**, và `StaticRateTable::quantCbpBits` (lộ trình `FastQuantMode::FullRdoq` vẫn gọi nguyên vẹn `quantIntRdoq()`).
  - **Bảo toàn 100% `HW-01.5`**: Stage 1 (`IntraPreAnalysis`) chỉ đọc luma gốc nội CTU, không mượn biên `orgFrame`, không phụ thuộc liên CTU.
  - **Tuân thủ `HW-01`/`HW-02`**: `0` `float`/`double`, `0` cấp phát động, `0` phép chia nguyên động trong toàn bộ đường nóng mới (`quantIntDzq`, `signBitHidingHdqInt`, `quantIntParallelRdoq`, `IntraPreAnalysis.h`, `IntraRdoSearch.*`, `FlatEncCu.*`).

| Tệp | Thay đổi chính |
|---|---|
| [FixedPointQuant.h](../../source/Lib/CommonLib/FixedPointQuant.h), [FixedPointQuant.cpp](../../source/Lib/CommonLib/FixedPointQuant.cpp) | Thêm `FastQuantMode { FullRdoq, DirectParallelRdoq }`, `FixedPointQuantOp`, `quantIntDzq()` (1-pass deadzone, 0 scratch), `quantIntParallelRdoq()` (3-stage 16-wide combinational prefix context trong CG `4×4` + `HDQ-SDH` có trọng số rate 0 mảng phụ, giữ nguyên `quantCbpBits`), và mở rộng LUT `prices` lên 6 mốc `{12, 22, 27, 32, 37, 45}` phủ `QP 0..51`. |
| [TrQuant.h](../../source/Lib/CommonLib/TrQuant.h), [TrQuant.cpp](../../source/Lib/CommonLib/TrQuant.cpp) | Thêm tham số `FixedPointQuantOp quantOp = FixedPointQuantOp::Rdoq` cho `forwardBlockFixedPoint`. |
| [EncLib.h](../../source/Lib/EncoderLib/EncLib.h), [EncLib.cpp](../../source/Lib/EncoderLib/EncLib.cpp) | Đặt mặc định `--mode=fast` sang `FastQuantMode::DirectParallelRdoq`; kiểm tra hợp lệ `FastQuantMode` trong `validateEncCfg`. |
| [IntraPreAnalysis.h](../../source/Lib/EncoderLib/IntraPreAnalysis.h), [IntraPreAnalysis.cpp](../../source/Lib/EncoderLib/IntraPreAnalysis.cpp) | Thêm `allowTs4x4[256]` (nội CTU, `HW-01.5`) bật khi bước nhảy luma liền kề cực đại trong ô `4×4` đạt `kTsMaxJumpThresh = 64`. |
| [IntraRdoSearch.h](../../source/Lib/EncoderLib/IntraRdoSearch.h), [IntraRdoSearch.cpp](../../source/Lib/EncoderLib/IntraRdoSearch.cpp), [FlatEncCu.h](../../source/Lib/EncoderLib/FlatEncCu.h), [FlatEncCu.cpp](../../source/Lib/EncoderLib/FlatEncCu.cpp) | Chuyển thử `TransformSkip 4×4` ra **winner-only** (sau khi chốt mode thắng DST/DCT, bỏ qua nếu `CBF == 0`, Luma gác cổng `allowTs4x4`); định tuyến `FastQuantMode` xuống `m_searchQuantOp` và dọn sạch code thí nghiệm `DzqWinner*` bị loại. |
| [ModelTests.cpp](../../source/App/ModelTests/ModelTests.cpp), [test_cli_io.py](../../test/test_cli_io.py) | Cập nhật `testHeaderRateTable()` (6 mốc `{12, 22, 27, 32, 37, 45}`), cận trên `Case 4a` (`tuCountBySize[0] <= 1,536`, `tuCalls <= 2,016`, `tuSamples <= 92,160`), thêm `testIssue46DzqAndParallelRdoqModes()`; cập nhật 2 cặp SHA256 `TILE-CORNER` và `FAST-STAGES` đã qua giải mã HM 20.0. |

## 2. Kết quả thực nghiệm A/B Phase 1: Vì sao loại tách 2 tầng `DZQ` `(A)` / `(B)`

Đo có kiểm soát trên cùng máy, tất cả các lượt đều bật giải mã đối chứng HM 20.0 `TAppDecoderStatic` (`hm_decode_new_runs = True`, `100%` byte-exact). `dBD` tính bằng `bjontegaard_bdrate` không làm tròn so với `base` (`FullRdoq` sau `#45`).

| Phương án | `quick_9f` `ΔBD-Y / ΔBD-YUV / ΔBD-SSIM` | `sc9` `ΔBD-Y / ΔBD-YUV / ΔBD-SSIM` | `q9` `avgTU / maxTU` | `q9` `avgRDOQ` | `q9 / sc9` `avgFPS` | `q9 / sc9` `maxBins / maxBytes` |
|---|---:|---:|---:|---:|---:|---:|
| `base` (`FullRdoq`) | `0.0000%` | `0.0000%` | `1,233.7 / 2,080` | `752.8` | `1.27 / 2.78` | `11,052 / 1,224` & `17,306 / 1,955` |
| `(A)` `DzqWinnerFullRdoq` | **`+4.2002% / +4.1813% / +3.9441%`** | **`+5.8572% / +5.8325% / +5.4327%`** | `1,338.0 / 2,346` | `43.8` (`-94.2%`) | `1.48 / 3.56` | `11,212 / 1,251` & `17,550 / 1,984` |
| `(B)` `DzqWinnerParallelRdoq` | **`+4.6893% / +4.8552% / +4.5076%`** | **`+6.1927% / +6.1287% / +5.5709%`** | `1,337.9 / 2,361` | `43.8` (`-94.2%`) | `1.47 / 3.60` | `11,449 / 1,273` & `17,864 / 2,016` |
| **`(C)` `DirectParallelRdoq` (v1)** | **`+0.3441% / +0.5220% / +0.4495%`** | **`+0.2365% / +0.2279% / +0.3568%`** | `1,234.6 / 2,072` | `752.5` | `1.34 / 3.00` | `11,287 / 1,259` & `17,619 / 1,986` |

**Kết luận Phase 1:** Dù `(A)` và `(B)` giảm `94.2%` số lần gọi `RDOQ`, việc dùng `DZQ` dò mode làm lệch mạnh quyết định CU/PU/TS/mode nên vỡ `NFR-02` (`+4.20%..+4.69%` BD-Y trên video tự nhiên, `+5.86%..+6.19%` trên Screen Content) đồng thời **tăng** `TU/CTU` (`1,233.7 → 1,338.0`, `maxTU 2,080 → 2,361`) do ít dừng sớm all-zero hơn và phải tái mã hóa CU thắng. `(C)` `DirectParallelRdoq` vượt trội hoàn toàn về chất lượng nén, giải phóng nút thắt tuần tự RTL và đã được chọn phát triển tiếp.

## 3. Tiến hóa Phase 2: `Parallel-RDOQ` 16-wide, `HDQ-SDH` có trọng số rate & tỉa `TS 4×4`

| Biến thể | `q9` `ΔBD-Y / ΔBD-YUV / ΔBD-SSIM` | `q9` `avgTU / maxTU` | `q9` `avgRDOQ` | `q9` `avgFPS` | `sc9` `ΔBD-Y / ΔBD-YUV / ΔBD-SSIM` | `sc9` `vs HM20` (`BD-Y`) | `sc9` `avgTU / maxTU` |
|---|---:|---:|---:|---:|---:|---:|---:|
| `base` (`FullRdoq`) | `0.0000%` | `1,233.7 / 2,080` | `752.8` | `1.27` | `0.0000%` | `+6.4254%` | `1,483.7 / 2,128` |
| `C` (ngữ cảnh cố định trong CG) | `+0.3441% / +0.5220% / +0.4495%` | `1,234.6 / 2,072` | `752.5` | `1.34` | `+0.2365% / +0.2279% / +0.3568%` | — | `1,484.2 / 2,116` |
| `Cv2` (16-wide prefix, all TS) | `+0.1650% / +0.3559% / +0.3595%` | `1,233.7 / 2,080` | `752.2` | `1.29` | `+0.2900% / +0.1770% / +0.3338%` | — | `1,482.0 / 2,116` |
| `Cv2_ts48` (WinnerTS `>= 48`) | `+0.1685% / +0.3614% / +0.3709%` | `973.4 / 1,607` | `620.4` | `1.34` | `+0.4156% / +0.4340% / +0.4673%` | — | `1,156.3 / 1,701` |
| `Cv2_ts64` (WinnerTS `>= 64`) | `+0.1558% / +0.3580% / +0.3492%` | `971.2 / 1,556` | `618.3` | `1.36` | `+0.4599% / +0.4854% / +0.4571%` | — | `1,149.5 / 1,663` |
| `Cv2_tsOff` (NoTS) | `+0.1707% / +0.3685% / +0.3411%` | `968.4 / 1,504` | `615.6` | `1.35` | `+0.6822% / +0.7133% / +0.4590%` | — | `1,133.2 / 1,504` |
| `Cv3_ts64` (rate-HDQ + `blockCbpBits`) | `+0.1757% / +0.1862% / +0.1459%` | `971.0 / 1,556` | `618.9` | `1.36` | `+0.4676% / +0.3833% / +0.1381%` | `+6.9237%` | `1,147.1 / 1,658` |
| `Cv3_tsOff` (rate-HDQ + `blockCbpBits`, NoTS) | `+0.1820% / +0.1821% / +0.1403%` | `968.4 / 1,504` | `616.3` | `1.36` | `+0.7446% / +0.7134% / +0.2876%` | `+7.2248%` | `1,131.7 / 1,504` |
| **`Cv3b_ts64` (chốt cuối)** | **`+0.1352% / +0.2074% / +0.1726%`** | **`971.8 / 1,553`** | **`618.6`** | **`1.37`** | **`+0.4408% / +0.4164% / +0.2051%`** | **`+6.9018%`** | **`1,149.1 / 1,655`** |

### Chi tiết kỹ thuật bản chốt (`Cv3b_ts64`)

1. **`quantIntParallelRdoq()` (phá nút thắt `hevc_quant_rdoq.sv`):**
   - **3-stage 16-wide combinational prefix context trong CG `4×4`:** Stage 1 tính `levelDouble` & `preLevel` song song → Stage 2 quét prefix 16 phần tử chỉ từ `preLevel` (cắt hoàn toàn vòng phản hồi `uiLevel → c1/c2/c1Idx/c2Idx/goRice`) → Stage 3 đánh giá RDOQ 16 hệ số độc lập song song. Mở khóa kiến trúc phần cứng `4–16 hệ số/chu kỳ (II = 1)`.
   - **Rate-aware `HDQ-SDH` 1-pass (0 mảng phụ):** xóa 3 mảng `rateIncUp`, `rateIncDown`, `sigRateDelta` (**`-12 KiB/lane`** scratch, `> 60%` BRAM scratch của RDOQ), chỉ giữ `deltaU`, dùng `rdFactor` + chi phí `kEPRateQ15` giúp giảm mạnh `ΔBD-YUV` và `ΔBD-SSIM` (`+0.35% → +0.17%`).
   - Giữ `quantCbpBits` trong Step C để không bị lệch do `blockCbpBits` vốn hiệu chỉnh trên Screen Content.
2. **Tỉa `TransformSkip 4×4` winner-only (`kTsMaxJumpThresh = 64`):**
   - `avgTU/CTU` trên `quick_9f` giảm **`-21.2%`** (`1,233.7 → 971.8 < 1,000`), `maxTU/CTU` giảm **`-25.3%`** (`2,080 → 1,553`), `avgRDOQ/CTU` giảm **`-17.8%`** (`752.8 → 618.6`).
   - Trên Screen Content, giữ `TS` tại biên sắc nét giúp tiết kiệm **`0.30%` BD-Y** so với tắt hẳn `TS` (`+6.9018%` vs `+7.2248%` so với HM 20.0).
3. **Mở rộng LUT `StaticRateTable` lên 6 mốc `{12, 22, 27, 32, 37, 45}`:**
   - Giữ nguyên 100% 4 mốc giữa `{22, 27, 32, 37}` (`16/16` SHA256 trên `quick_9f [1x1]` khớp tuyệt đối với `q9_Cv3b_ts64.json`).
   - Ngoại suy xác suất cho 2 mốc biên `QP 12` và `QP 45`, kẹp `p0` trong `[0.01, 0.99]`, nội suy tuyến tính số nguyên phủ đủ `QP 0..51`.

### Tổng hợp trên các cấu hình Tile/Slice (`quick_9f`, bản cuối)

| Cấu hình | So sánh | `BD-Y` | `BD-YUV` | `BD-SSIM` | `avgTU / maxTU` | `avgRDOQ` | `maxBins / maxBytes` | `max Tile Imb (TU / SATD / Bins)` |
|---|---|---:|---:|---:|---:|---:|---:|---:|
| `1x1` | vs `q9_base` | **`+0.1352%`** | `+0.2074%` | `+0.1726%` | `971.8 / 1,553` | `618.6` | `11,084 / 1,243` | `1.000 / 1.000 / 1.000` |
| `2x1-lf0` | vs `ref32[2x1-lf0]` | **`+0.1358%`** | `+0.2138%` | — | `972.6 / 1,556` | `619.3` | `11,084 / 1,242` | `1.131 / 1.024 / 1.274` |
| `2x1-lf0-s3` | vs `2x1-lf0` (final) | **`+0.0240%`** | `+0.0235%` | `+0.0233%` | `972.6 / 1,556` | `619.3` | `11,084 / 1,242` | `1.131 / 1.024 / 1.274` |
| `2x1-lf0-s3` | vs `ref32[2x1-lf0]` | **`+0.1599%`** | `+0.2373%` | — | `972.6 / 1,556` | `619.3` | `11,084 / 1,242` | `1.131 / 1.024 / 1.274` |
| `2x2-lf0` | vs `ref32[2x2-lf0]` | **`+0.1508%`** | `+0.2352%` | — | `973.9 / 1,556` | `620.7` | `11,084 / 1,242` | `1.372 / 1.154 / 1.793` |

Chi tiết `BD-Y` theo clip của bản chốt:
- `1x1` vs `q9_base`: `FourPeople +0.0931%`, `KristenAndSara +0.1274%`, `PedestrianArea +0.1682%`, `Tractor +0.1522%`.
- `2x1-lf0` vs `ref32`: `FourPeople +0.0806%`, `KristenAndSara +0.0852%`, `PedestrianArea +0.2137%`, `Tractor +0.1636%`.

### Đánh giá biên `NFR-02`

- **Class F (`BasketballDrillText_832x480_50`):** `+6.9018%` BD-Y so với HM 20.0 (thấp hơn trần `+8.0%` tới **`1.10%`**).
- **Video tự nhiên:** mốc `full_90f` của `gen2.1-rmd-opt` (`#32`) là `+4.9196%` (`1x1`) và `+5.3757%` (`2x1-lf0`). Cộng thêm phần chênh đo trên `quick_9f` (`+0.1352%` / `+0.1358%`), giá trị **ước phóng `full_90f`** là khoảng **`~+5.05%` (`1x1`)** và **`~+5.51%` (`2x1-lf0`)** — chạm sát trần `NFR-02` (`5.0% / 5.5%`) ở mức **`~0.01%–0.05%`** trong khi giữ nguyên `HW-01.5`. Cần chạy `full_90f` chính thức trên Cloud CI để xác nhận; nếu vượt nhẹ trần `5.0% / 5.5%`, các phương án dự phòng là thêm bảng hiệu chỉnh `sigFlag`/`oneFlag` trên tập clip độc lập hoặc cân nhắc `Ref-C` (mượn biên `orgFrame`, cứu tối đa `~0.31%` theo `#31`).

## 4. Stress test nhiễu trắng xác định (`random.Random(42)`)

Cả 3 ca dưới đây đều được giải mã đối chứng bằng HM 20.0 `TAppDecoderStatic` khớp `100%` từng byte `rec.yuv`.

| Ca kiểm tra | `TU_calls` (avg / max) | `TU_4x4` | `RDOQ/CTU` | `CABAC_bins/CTU` (avg / max) | `CABAC_bytes/CTU` (avg / max) | Annex-B |
|---|---:|---:|---:|---:|---:|---:|
| `64×64 QP=0` (`1x1`) | `1,886.0 / 1,886` (`-17.0%` vs `2,272`) | `1,406` (`-21.5%` vs `1,792`) | `1,886.0` | `85,480.0 / 85,480` | `9,322.0 / 9,322 B` | `9,402 B` |
| `1920×1080 QP=0` (`2x1-lf0-s3`, 510 CTU) | `1,868.3 / 1,888` (`-16.9%` vs `2,272`) | `1,408` max | `1,868.3` | `84,569.7 / 85,961` | `9,164.4 / 9,347 B` | `4,673,686 B` |
| `64×64 QP=22` (`1x1`) | `1,854.0 / 1,854` (`-18.4%` vs `2,272`) | `1,374` | `1,854.0` | `41,373.0 / 41,373` | `4,372.0 / 4,372 B` | `4,452 B` |

Lượng bin cực đại trên nhiễu trắng (`85,961 bins/CTU`) tiếp tục là đầu vào trực tiếp cho cơ chế van an toàn worst-case ở **Issue `#47`**.

## 5. Kết quả kiểm chứng (`VER-01`)

| Hạng mục | Kết quả | Ghi chú |
|---|---|---|
| Biên dịch 3 cấu hình (`build/`, `build-stats/`, `build-asan/`) | **PASS** | `0` cảnh báo dưới `-Wall -Wextra -Werror` |
| `build/` (Release, `OFF`) `ctest` | **3/3 PASS** | `ModelTests` (`24.19s`), `CliIoRegression` (`204/204`), `BenchmarkUtilsTest` |
| `build-stats/` (Release, `ON`) `ctest` | **3/3 PASS** | Bao gồm `Case 4a`, `testHeaderRateTable`, `testIssue46DzqAndParallelRdoqModes` |
| `build-asan/` (Debug ASan/UBSan + leak detection, `ON`) `ctest` | **3/3 PASS** | `583.73s`, `0` lỗi bộ nhớ, UB hay leak |
| `python3 test/verify_standalone_all_intra.py` | **6/6 PASS** | Khớp từng byte với HM 20.0 |
| `python3 test/verify_hm_matrix.py` | **237/237 PASS** | Cộng 1 ca `EXPECTED_HM_REJECT` (`P3-EDGE-06`) |
| Đối chiếu `q9_final_1x1` vs `q9_Cv3b_ts64` sau khi thêm mốc LUT `QP 12 / 45` | **16/16 MATCH** | Khớp tuyệt đối cả bitstream và recon SHA256 tại `QP 22/27/32/37` |
| Audit tĩnh `float`/`double` & phép chia động `--mode=fast` | **PASS** | `0` `float`/`double`, `0` phép chia nguyên động trong các hàm mới & đường nóng CTU |
| Audit hợp đồng RTL `#16`/`#17` | **PASS** | `0` diff trên `Transform.cpp`, `Quant.cpp`, `CABACWriter.{h,cpp}`, `BinEncoder.{h,cpp}` và thân hàm `quantIntRdoq()` |
| Audit `NFR-04.3` | **PASS** | `0` đường dẫn cá nhân trong báo cáo và `git diff` |
