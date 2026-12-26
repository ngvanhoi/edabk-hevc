# Báo cáo Issue #45: Khử phép chia SAO/CTU, thu gọn RAM tĩnh và chuẩn hóa `FixedPointRdCost` `27×18-bit` (`DSP48E2`)

## 1. Mục tiêu và phạm vi thay đổi

- Nhánh: `feat/issue-45-sao-ram-rdcost` (tách từ `main` `62d7eae` sau khi merge PR `#48` / `#44`).
- Phạm vi: 12 tệp C++ trong `--mode=fast` và `ModelTests.cpp`.
- **Bảo toàn hợp đồng bit-exact RTL `#16`/`#17` và `--mode=exact`**: `0` diff trên `Transform.cpp`, `Quant.cpp`, `FixedPointQuant.{h,cpp}`, `CABACWriter.{h,cpp}`, `BinEncoder.{h,cpp}`; giữ nguyên `SaoStatData` / `CtuSaoStats` cho `--mode=exact`.
- **Tuân thủ `HW-01`/`HW-02`**: `0` `float`/`double`, `0` cấp phát động, `0` đệ quy, `0` ước lượng CABAC trong đường nóng CTU của `--mode=fast`.

| Nhóm tệp | Thay đổi chính |
|---|---|
| [EncSampleAdaptiveOffset.h](../../source/Lib/EncoderLib/EncSampleAdaptiveOffset.h), [EncSampleAdaptiveOffset.cpp](../../source/Lib/EncoderLib/EncSampleAdaptiveOffset.cpp) | Thêm `StreamingCompSaoStats` (`288 B`, bỏ slot `SAO_CLASS_EO_PLAIN`, `int32_t` diff / `uint16_t` count → RTL `21b` diff + `13b` count) và `StreamingCtuSaoStats` (`864 B`); thay `roundDivInt64` + vòng `while (iter != 0)` bằng vòng cố định 7 bước `k = 7..1` **không phép chia**; hỗ trợ `lambdaChromaQ16[2]` và `chromaWeightQ12[2]` riêng cho `Cb`/`Cr`; thêm `assert(fracBitsQ15 <= kDspMaxUnsignedA)` trong `saoFracBitsCostQ16`. |
| [FlatEncCu.h](../../source/Lib/EncoderLib/FlatEncCu.h), [FlatEncCu.cpp](../../source/Lib/EncoderLib/FlatEncCu.cpp) | Thu gọn ping-pong buffer theo dung lượng chính xác từng mức sâu `(64 >> d)^2` (`d = 0..3`): `m_recStorageA/B` (`5,440 Y + 1,360 Cb + 1,360 Cr`), `m_bestCoeff*` / `m_splitCoeff*`, `m_bestLeavesStorage` (`85`) / `m_splitLeavesStorage` (`84`), `m_bestRqtStorage` (`452`) / `m_splitRqtStorage` (`447`); truyền `ctuRsAddr` trực tiếp vào `addSplitFlagFracBits` để bỏ phép chia `/ ctuWidth`, `/ ctuHeight`. |
| [IntraRdoSearch.h](../../source/Lib/EncoderLib/IntraRdoSearch.h), [IntraRdoSearch.cpp](../../source/Lib/EncoderLib/IntraRdoSearch.cpp) | Thêm view không sở hữu `YuvView` / `CoeffView`; thu gọn 5 mảng scratch đơn-TU (`m_sharedPredTs` từ `3 × 4,096` xuống `1 × 1,024`, `m_scratchResi` / `m_scratchReco` / `m_bestTuReco` / `m_bestTuCoeff` xuống `kMaxTuPels = 1,024`); truyền `pps.chromaQpOffset` vào `calcWeightedSse`. |
| [RdCost.h](../../source/Lib/CommonLib/RdCost.h) | Vá phòng xa `pps.chromaQpOffset` bằng bảng `kChromaWeightByDeltaQpQ12` (`deltaQp` trong `[-18, +18]`) và `chromaWeightForQpcQ12`. Chuẩn hóa `rate * lambda` và `rate * sqrt(lambda)` về một bộ nhân `DSP48E2` `27×18-bit` có dấu (`kDspMaxUnsignedA = 2^26 - 1`, `kDspMaxUnsignedB = 2^17 - 1`) thông qua `kLambdaMant17`/`kLambdaShift17`, `kSqrtLambdaMant17`/`kSqrtLambdaShift17`, `mulLambdaQ16Dsp`, `mulSqrtLambdaQ12Dsp`, `lambdaDspQ16`. |
| [CtuStreamPipeline.h](../../source/Lib/EncoderLib/CtuStreamPipeline.h), [CtuStreamPipeline.cpp](../../source/Lib/EncoderLib/CtuStreamPipeline.cpp) | Tính sẵn bảng `m_ctuGrid[ctuRsAddr]` trong `init()` để bỏ phép chia `/` và `%` trong `makeCtuContext`; tính `qpcCb`/`qpcCr` và `lambdaChromaQ16[2]`/`chromaWeightQ12[2]` theo slice bằng `FixedPointRdCost::lambdaDspQ16`. |
| [IntraPreAnalysis.cpp](../../source/Lib/EncoderLib/IntraPreAnalysis.cpp), [StaticRateEstimator.cpp](../../source/Lib/EncoderLib/StaticRateEstimator.cpp) | Thay `ry / quart`, `rx / quart` bằng dịch bit `>> quartShift` và `cgBlkPos / widthInGroups` bằng `>> sizeIdx` + bitmask. |
| [ModelTests.cpp](../../source/App/ModelTests/ModelTests.cpp) | Thêm `testIssue45SaoDivFreeRamAndDspRdCost()` kiểm chứng giới hạn `sizeof`, bất biến `DSP48E2` `26u×17u` trên `QP 0..51`, độ chính xác `calcWeightedSse` theo `chromaQpOffset` (`-12..+12`) và tương đương bit-exact giữa vòng 7 bước SAO không phép chia với oracle có phép chia (kể cả biên làm tròn `2*|diff| == (2k-1)*count`). |

## 2. Khử phép chia, tối ưu phần cứng và RAM tĩnh

### 2.1. Khử phép chia trong SAO và đường nóng `--mode=fast`

- **SAO (Phần A):** với `den > 0` và `k >= 1`, bất đẳng thức đại số sau tương đương chính xác tuyệt đối:
  $$\lvert \mathrm{roundDiv}(num, den) \rvert \ge k \iff 2 \cdot \lvert num \rvert \ge (2k - 1) \cdot den$$
  Nhờ đó toàn bộ `144` phép chia 64-bit và vòng `while (iter != 0)` trong `decideSingleCtuFixedPoint` được thay bằng vòng lặp cố định `7` bước (`k = 7..1`, có chặn `k <= offsetTh`), cho **0 phép chia** và **0.0000% lệch bitstream**.
- **Đường nóng CTU RDO/SAO:** loại bỏ toàn bộ phép chia nguyên động trong `FlatEncCu::addSplitFlagFracBits`, `IntraPreAnalysis.cpp`, `StaticRateEstimator.cpp`, `EncSampleAdaptiveOffset::decideSingleCtuFixedPoint` và `CtuStreamPipeline::makeCtuContext` (giữ `m_ctuGrid` tính sẵn trong `init()`). Các phép toán `/` còn lại trong đường nóng đã audit tĩnh chỉ là hằng số biên dịch (`buildGlobalEdgeThreshDepth0` `/ 5` và `kMaxSaoFixedPointCost` `/ 4`), hoặc modulo lũy thừa của 2 (`% NUM_SAO_BO_CLASSES = 32` và `% (2u * kDeblockGridLuma)`). Các phép chia cấp frame/slice/địa chỉ bên ngoài vòng nóng CTU RDO/SAO (`EncSlice.cpp`, `PictureCodingStructure.cpp`, `CABACWriter.cpp`, `Picture.cpp`, và `CtuStreamPipeline::init`) giữ nguyên.

### 2.2. Chuẩn hóa `FixedPointRdCost` & SAO về `27×18-bit` `DSP48E2` (Phần B)

- Mỗi phép nhân `rate * lambda` và `rate * sqrt(lambda)` trong `FixedPointRdCost` (`mulLambdaQ16Dsp` / `mulSqrtLambdaQ12Dsp`) thực thi trực tiếp đúng một bộ nhân `27×18-bit` có dấu (`26-bit` unsigned `A` × `17-bit` unsigned `B`) kết hợp barrel shift. Riêng `saoFracBitsCostQ16` trong C++ scalar nhân `fracBitsQ15` với `lambdaDspQ16` đã tái tạo (`mant17 << shift`), cho kết quả số học tương đương và tách gọn thành cùng bộ nhân `26u × 17u` + barrel shift khi ánh xạ sang RTL.
- `kLambdaMant17` có `static_assert` vừa khít `17-bit` (`<= 131,071`): chính xác tuyệt đối ở `26/52` QP (bao gồm toàn bộ `QP 0..17` với `shift = 0`), sai số tương đối cực đại toàn dải `QP 0..51` chỉ **`0.00042%`** (`diff = 2` tại `QP = 23`).
- `kSqrtLambdaMant17`: chính xác tuyệt đối ở `48/52` QP (`QP 0..44` với `shift = 0`), sai số tương đối cực đại **`0.00071%`** (`diff = 1` tại `QP = 45`).
- Bảng `kLambdaQ16` cũ được giữ nguyên để không ảnh hưởng bài kiểm tra đơn vị sẵn có.

### 2.3. Thu gọn RAM tĩnh (`sizeof` đo thực tế)

| Đối tượng / Bể nhớ | Trước `#45` | Sau `#45` | Giảm | Ghi chú |
|---|---:|---:|---:|---|
| `StreamingCtuSaoStats` | `7,680 B` | **`864 B`** | **`-88.75%`** | `288 B/component`, bỏ slot `EO_PLAIN` không dùng |
| `FlatEncCu` (bể CU/RQT ping-pong theo `(64 >> d)^2`) | `24,576` Pel / `512` `CuLeaf` / `2,728` `RQTNode` | `8,160` Pel / `85+84` `CuLeaf` / `452+447` `RQTNode` | **`-66.8%` .. `-67.0%`** | `d = 3` không tách CU con |
| `IntraRdoSearch` | `152,688 B` | **`99,440 B`** | **`-34.87%`** (`-53,248 B`) | TU scratch giảm **`-76.9%`** |
| **`FlatEncCu` (toàn đối tượng)** | `869,824 B` | **`430,800 B`** | **`-50.47%`** (`-428.7 KiB`) | Gồm `m_ctuOrig`, `m_pre`, `m_scratch`, `m_rdo` |

### 2.4. `Peak MiB` và `FPS` Release (đo cục bộ trên `c++ Ubuntu 15.2.0-16ubuntu1 15.2.0`)

- **Peak RSS (`quick_9f` Release `OFF`):** `14.6–14.9 MiB` tại `720p` (`FourPeople`, `KristenAndSara`), `24.2–24.8 MiB` tại `1080p` (`PedestrianArea`, `Tractor`), và **`10.2–10.4 MiB`** tại `Screen Content` (`BasketballDrillText_832x480_50`). So với `issue-32-results.json` (CI `f49d198`): `720p` giảm `~0.2–0.6 MiB`, `1080p` giảm `~0.1–0.3 MiB`, `Screen Content` ghi nhận `10.2–10.4 MiB` (mốc `issue-32` là `19.4 MiB`, khác môi trường runner).
- **FPS Release (`partA_1x1` vs `partB_1x1` cùng máy):** tốc độ giữ nguyên hoặc nhỉnh nhẹ trong sai số đo (`FourPeople QP=37`: `1.99 → 2.04 fps`; `PedestrianArea QP=37`: `1.06 → 1.10 fps`; `Tractor QP=27`: `0.50 → 0.53 fps`; `Tractor QP=32`: `0.64 → 0.64 fps`).
- **Thông lượng `Screen Content` (`BasketballDrillText_832x480_50`, `1x1`):** `QP=22` `1.93 fps`, `maxBins/CTU = 17,306`, `maxBytes/CTU = 1,955 B`, `SSIM = 0.973285`; `QP=37` `3.69 fps`, `maxBins/CTU = 5,167`, `maxBytes/CTU = 576 B`, `SSIM = 0.874229`.

## 3. Đối chứng A/B cô lập Phần A và Phần B

Tất cả các lượt chạy dưới đây đều bật giải mã đối chứng HM 20.0 `TAppDecoderStatic` (`hm_decode_new_runs = True`) và vượt qua `100%` byte-exact.

### 3.1. Phần A (SAO không phép chia + thu gọn RAM + bỏ `/` đường nóng) vs `issue-32-results.json`

| Tập / Cấu hình | Khớp SHA256 (bitstream & recon) | `ΔBD-Y` | `ΔBD-YUV` | Kết luận |
|---|---:|---:|---:|---|
| `quick_9f` `[1x1]` | **`16/16`** | **`+0.0000%`** | **`+0.0000%`** | Bit-exact |
| `quick_9f` `[2x1-lf0]` | **`16/16`** | **`+0.0000%`** | **`+0.0000%`** | Bit-exact |
| `quick_9f` `[2x2-lf0]` | **`16/16`** | **`+0.0000%`** | **`+0.0000%`** | Bit-exact |
| **Tổng Phần A** | **`48/48`** | **`+0.0000%`** | **`+0.0000%`** | **Giữ nguyên** |

### 3.2. Phần B (`27×18-bit` `DSP48E2` `FixedPointRdCost` & SAO) cô lập so với Phần A / `issue-32`

Tính bằng `bjontegaard_bdrate` không làm tròn (`BD-SSIM` đo trực tiếp giữa Phần B và Phần A trên cùng máy; `screen_content_9f` đối chiếu với `issue-32-results.json`).

| Tập / Cấu hình | Khớp SHA256 vs `issue-32` | `ΔBD-Y` | `ΔBD-YUV` | `ΔBD-SSIM` | Chi tiết theo clip (`ΔBD-Y`) |
|---|---:|---:|---:|---:|---|
| `quick_9f` `[1x1]` | `14/16` | **`+0.0013%`** | **`-0.0023%`** | **`-0.0009%`** | `FourPeople` `+0.0000%`, `KristenAndSara` `+0.0056%`, `PedestrianArea` `+0.0000%`, `Tractor` `-0.0002%` |
| `quick_9f` `[2x1-lf0]` | `15/16` | **`-0.0001%`** | **`-0.0001%`** | **`+0.0004%`** | `FourPeople` `+0.0000%`, `KristenAndSara` `-0.0004%`, `PedestrianArea` `+0.0000%`, `Tractor` `+0.0000%` |
| `quick_9f` `[2x2-lf0]` | `14/16` | **`+0.0004%`** | **`+0.0005%`** | **`-0.0003%`** | `FourPeople` `+0.0000%`, `KristenAndSara` `+0.0000%`, `PedestrianArea` `+0.0011%`, `Tractor` `+0.0006%` |
| `screen_content_9f` `[1x1]` | **`4/4`** | **`+0.0000%`** | **`+0.0000%`** | — | `BasketballDrillText` `+0.0000%` |

- **Đối chiếu cấu hình mục tiêu `2x1-lf0-s3` vs `2x1-lf0` (sau Phần B):** trung bình 4 clip `BD-Y = +0.0230%`, `BD-YUV = +0.0225%`, `BD-SSIM = +0.0223%` (không đổi so với baseline `#44`); cực đại `max_CABAC_ctx = 6,152`, `max_CABAC_ep = 5,024`, `max_CABAC_bins = 11,052`, `max_CABAC_bytes = 1,224 B`, `max Tile Imb (TU / SATD / Bins) = (1.148, 1.024, 1.274)`.
- **Quyết định Phần B:** `|ΔBD-Y| <= 0.0013% << 0.05%` ngưỡng chấp nhận → **GIỮ Phần B**.

## 4. Kết quả kiểm chứng (`VER-01`)

| Hạng mục | Kết quả | Ghi chú |
|---|---|---|
| Biên dịch 3 cấu hình (`build/`, `build-stats/`, `build-asan/`) | **PASS** | `0` cảnh báo dưới `-Wall -Wextra -Werror` |
| `build/` (Release, `EDABK_ENABLE_BENCH_COUNTERS=OFF`) `ctest` | **3/3 PASS** | `ModelTests` (gồm `testIssue45SaoDivFreeRamAndDspRdCost`), `CliIoRegression`, `BenchmarkUtilsTest` |
| `build-stats/` (Release, `EDABK_ENABLE_BENCH_COUNTERS=ON`) `ctest` | **3/3 PASS** | Đầy đủ test bộ đếm & `#45` |
| `build-asan/` (Debug ASan/UBSan + leak detection, `ON`) `ctest` | **3/3 PASS** | `0` lỗi bộ nhớ, UB hay leak |
| `python3 test/verify_standalone_all_intra.py` | **6/6 PASS** | Khớp từng byte với HM 20.0 |
| `python3 test/verify_hm_matrix.py` | **237/237 PASS** | Cộng 1 ca `EXPECTED_HM_REJECT` (`P3-EDGE-06`) |
| HM 20.0 `TAppDecoderStatic` decode parity (Phần A & Phần B) | **PASS** | Toàn bộ các lượt benchmark (`hm_decode_new_runs = True`) |
| Audit tĩnh `float`/`double` & phép chia động `--mode=fast` | **PASS** | `0` `float`/`double`, `0` phép chia nguyên động trong đường nóng CTU RDO/SAO (ngoài `quantIntRdoq` đóng băng cho `#17` và các helper cấp frame/slice/CABAC/PCS ngoài vòng nóng) |
| Audit hợp đồng RTL `#16`/`#17` | **PASS** | `0` diff trên `Transform.cpp`, `Quant.cpp`, `FixedPointQuant.{h,cpp}`, `CABACWriter.{h,cpp}`, `BinEncoder.{h,cpp}` |
