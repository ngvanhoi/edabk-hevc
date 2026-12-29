# Đặc tả hệ thống `edabk-hevc`

## 1. Tổng quan và phạm vi

### 1.1 Mô tả & nguyên tắc chính
- **Hệ thống:** Bộ mã hóa HEVC/H.265 (ISO/IEC 23008-2) viết bằng C++17 độc lập, làm Golden Model cho FPGA (RTL hoặc Hybrid), mở rộng theo 4 thế hệ `Gen 1 → Gen 4`.
- **Phát triển & phản hồi RTL:** Các khối lõi đã ổn định giao diện được khởi tạo RTL song song; tích hợp toàn nhân và đối chứng bit-exact khóa theo Golden Model đạt `VER-02.1`, và kết quả tổng hợp (`RTL → Golden Model`) dùng để tinh chỉnh trước khi đóng băng.
- **Đối chiếu nén:** Đo riêng theo thứ tự **AI → LDP → LDB → RA** (xem [DESIGN_TARGETS.md](DESIGN_TARGETS.md)), cùng cấu hình và GOP.
- **Đối chiếu phần cứng:** Tách bạch IP logic FPGA (cùng phân khúc chip) và khối mã hóa cứng GPU (`NVENC`, `QSV`, `VCN`; trọng tâm so hiệu quả nén, độ trễ đầu-cuối và `FPS/Watt`).

### 1.2 Mục tiêu thiết kế

| Mã | Mục tiêu | Yêu cầu cốt lõi |
|---|---|---|
| `DG-01` | Nhẹ và độc lập | Không dùng thư viện ngoài ở lõi mã hóa; RAM thấp hơn `libx265`. |
| `DG-02` | Đúng chuẩn HEVC | Bitstream tuân thủ ISO/IEC 23008-2, giải mã khớp 100% ảnh tái tạo. |
| `DG-03` | Hiệu quả nén | Ngang/hơn `x265-medium` ban đầu; tiệm cận/vượt `x265-slow` và encoder phần cứng ở mục tiêu nghiên cứu. |
| `DG-04` | Sẵn sàng FPGA | Mở rộng từ `ZCU104` lên FPGA lớn / đa FPGA / ASIC; độ trễ `< 1 ms` và tối ưu `FPS/Watt`. |

### 1.3 Phân định tài liệu

| Tài liệu | Vai trò |
|---|---|
| `docs/PROJECT_SPEC.md` | Yêu cầu hệ thống, ràng buộc kỹ thuật và điều kiện kiểm chứng. |
| `docs/DESIGN_TARGETS.md` | Đối thủ tham chiếu, mục tiêu nâng cao/nghiên cứu và lộ trình. |
| `docs/reports/` | Kết quả thực nghiệm, benchmark và bằng chứng kiểm chứng. |
| GitHub Issues | Tác vụ triển khai, phụ thuộc và tiêu chí đóng từng hạng mục. |

> Không lặp lại cùng một bảng thông số ở nhiều tệp; tham chiếu bằng liên kết về nguồn chuẩn.

## 2. Yêu cầu chức năng (`FR`)

### `FR-01`: Hai chế độ vận hành

| Chế độ CLI | Vai trò | Yêu cầu |
|---|---|---|
| `--mode=exact` (mặc định) | Chuẩn tham chiếu nội bộ | Bit-exact với HM 20.0 (`ecca89f`) theo `NFR-01.2`, mốc BD-rate `0.00%`; không bị ảnh hưởng bởi `fast`. |
| `--mode=fast` | Golden Model FPGA | Sinh bitstream HEVC hợp lệ, giải mã khớp `rec.yuv`; tuân thủ đầy đủ Mục 4. |

### `FR-02`: Đầu vào, đầu ra và cấu hình
- **Đầu vào:** Chuỗi YUV raw planar (`4:2:0`; mở rộng tùy chọn `4:2:2`, `4:4:4` ở `Gen 4`).
- **Đầu ra:** Bitstream HEVC Annex-B (`VPS`, `SPS`, `PPS`, `Slice`, `NAL`) và `rec.yuv` (tùy chọn).
- **Cấu hình & kiểm tra:** Hỗ trợ `.cfg` và CLI; validate tham số dùng chung tại `EncLib::init` trên cả Release và Debug.

### `FR-03`: Năng lực theo 4 thế hệ

| Thế hệ | Phạm vi HEVC | Sản phẩm bàn giao |
|---|---|---|
| `Gen 1` | All-Intra Main (8-bit, 4:2:0): 35 mode Intra, CU `64×64..8×8`, RQT, DCT/DST, Quant, DBF, SAO, CABAC. | Golden Model thuật toán cho phần cứng. |
| `Gen 2` | AI streaming 1-pass (`Intra -> DBF(-4,-4) -> SAO decision + CABAC -> SAO recon(-5,-5)`), Tiles, WPP, Multi-Slice. | IP All-Intra 8-bit không đệm khung DDR, đa nhân Tile. |
| `Gen 3.1` | LDP: P-slice (L0), DPB/RPS, IME, FME 1/4 mẫu, MC, Merge/AMVP (`2Nx2N`, `2NxN`, `Nx2N`), RDO, lọc biên Inter. | Kiểm chứng QP cố định trước CBR/VBR/HRD (`delta_qp`). |
| `Gen 3.2` | LDB: B-slice dự đoán hai chiều; L0/L1 chỉ chứa ảnh quá khứ. | Kiểm chứng L0/L1, thứ tự mã hóa trùng thứ tự hiển thị. |
| `Gen 4` | RA & `Main 10` (10-bit 4:2:0): GOP phân cấp, reorder, lookahead, scene-cut, GDR, VUI/HDR SEI, tùy chọn `4:2:2`/`4:4:4`. | Kiểm chứng truy cập ngẫu nhiên và thứ tự hiển thị. |

## 3. Yêu cầu phi chức năng (`NFR`)

### `NFR-01`: Tuân thủ chuẩn và độ tin cậy

| Mã | Yêu cầu | Tiêu chuẩn đạt |
|---|---|---|
| `NFR-01.1` | Tương thích chuẩn (`--mode=fast`) | Giải mã được bằng bộ giải mã chuẩn HEVC, khớp 100% từng byte `rec.yuv`. |
| `NFR-01.2` | Bit-exact (`--mode=exact`) | Khớp từng byte `str.bin` và `rec.yuv` với HM 20.0 Encoder (trừ ngoại lệ [`MODE-07`](../test/test_cli_io.py) bên dưới). |
| `NFR-01.3` | An toàn bộ nhớ & số học | Không lỗi bộ nhớ, rò rỉ hay tràn số nguyên trên toàn dải `QP 0..51`. |

- **Ngoại lệ `NFR-01.2` (`MODE-07`):** Khi `TestSAODisableAtPictureLevel=1` và HM tắt SAO toàn ảnh nhưng vẫn giữ offset đã loại trong ảnh tái tạo, ảnh đó phải khớp từng byte với đầu ra HM 20.0 Decoder giải mã chính bitstream ấy.

### `NFR-02`: Hiệu quả nén (BD-rate)

- **Phân tầng dữ liệu:**
  - **Cấp 1 (phát triển / A/B):** `quick_9f` + `screen_content_9f` (`BasketballDrillText`) cho All-Intra; tập nhanh frame liên tiếp cho Inter (*dự kiến bổ sung*).
  - **Cấp 2 (chốt thế hệ):** `full_90f` (90 frame liên tiếp/clip) cho cả All-Intra và Inter.
  - **Cấp 3 (phần cứng):** `4k_evaluation` (`3840×2160` liên tiếp trong `test/benchmark_edabk.py`; `Gen 2.2` bước đầu kiểm chứng mosaic 4K, JVET Class A gốc dự kiến bổ sung).
- **Giao thức đo:** 4 QP `{22, 27, 32, 37}`, đơn luồng `1T`; nội suy **PCHIP** bảo toàn đơn điệu (chuẩn JCT-VC/JVET). Anchor gồm `HM 20.0` (`0.00%`) và `x265` CLI công bằng (`--tune psnr`, `aq-mode=0`, `keyint=1` cho AI); tính BD-rate **trực tiếp** với từng đối thủ (mốc nền: [gen2-baseline-x265cli-full90f.md](./reports/gen2-baseline-x265cli-full90f.md)).

| Thế hệ | `BD-Y` 4 clip tự nhiên (`full_90f`) | `BD-Y` Screen Content (`Class F`) | Mục tiêu đối thủ |
|---|---:|---:|---|
| `Gen 1` (AI) | `1x1 <= +6.5%` vs HM 20.0 | `<= +7.5%` vs HM 20.0 | Ngang/hơn `x265-medium`. |
| `Gen 2` (AI Tile) | `2 tile <= +8.0%`, `4 tile <= +8.5%` vs HM 20.0 | `<= +9.0%` vs HM 20.0 | Ngang/hơn `x265-medium` AI. |
| `Gen 3.1` (LDP)* | Ngang/hơn `x265-medium` LDP | Ngang/hơn `x265-medium` LDP | Tiệm cận `x265-slow`, vượt HW cùng chế độ. |
| `Gen 3.2` (LDB)* | Ngang/hơn `x265-medium` LDB | Ngang/hơn `x265-medium` LDB | Tiệm cận `x265-slow`, vượt HW cùng chế độ. |
| `Gen 4` (RA)* | Vượt `x265-slow` RA | Vượt `x265-slow` RA | Vượt `x265-slow` và HW đo cùng điều kiện. |

*\*`Gen 3.1`, `Gen 3.2` và `Gen 4` là định hướng nghiên cứu; ngưỡng đóng sẽ khóa sau khi có mốc `exact` và baseline Inter.*

#### Tiêu chí khóa All-Intra `--mode=fast`: `Gen 2.1` vs `Gen 2.2`

| Chỉ tiêu | `Gen 2.1` (`gen2.1-rmd-opt`) | `Gen 2.2` (`gen2.2-tq-opt`) | Ghi chú phạm vi |
|---|---:|---:|---|
| `BD-Y` `1x1` vs HM 20.0 (`full_90f`) | `<= +5.0%` | `<= +5.1%` | TB 4 clip; `Gen 2.1` đạt `+4.92%`. |
| `BD-Y` `2x1-lf0` vs HM 20.0 (`full_90f`) | `<= +5.5%` | `<= +5.6%` | TB 4 clip; `Gen 2.1` đạt `+5.38%`. |
| `BD-Y` `2x1-lf0` vs `x265-medium (1T)` | `<= 0.0%` | `<= 0.0%` | TB 4 clip trên `full_90f`. |
| `BD-Y` `Class F` (`screen_content_9f`) | — | `<= +8.0%` | So với HM 20.0 (`BasketballDrillText`). |
| `Max SATD samples/CTU` | `<= 250,000` | `<= 250,000` | Giảm `>= 65%` so với `716,800` ([báo cáo `#28`](./reports/issue-28-rmd-tu-counters-orig-view.md)). |
| `avg TU/CTU` (`full_90f`) | — | `<= 1,000` | TB 4 clip × 4 QP `{22, 27, 32, 37}`. |
| `max TU/CTU` (tự nhiên / cận trên lý thuyết) | `<= 2,272` | `<= 1,600` / `<= 2,016` | Hình học mặc định\* (`Gen 2.2`: winner-only `TS 4×4`). |
| Van an toàn CABAC worst-case | — | Đạt (`#47`) | Nhiễu trắng `QP 0..51` đạt trần `kMaxBinsPerCtu` & `16 KiB/CTU`, `0` drift. |

*\*Cấu hình hình học mặc định: `MaxCUWidth=Height=64`, `MaxPartitionDepth=4`, `QuadtreeTULog2MinSize=2`, `QuadtreeTULog2MaxSize=5`, `QuadtreeTUMaxDepthIntra=1`, `TransformSkip=1`, `TransformSkipLog2MaxSize=2`, `TransformSkipFast=1`. Mục tiêu nâng cao đặt tại [DESIGN_TARGETS.md](DESIGN_TARGETS.md).*

### `NFR-03`: Thông lượng, độ trễ, công suất và bộ nhớ

| Hạng mục | Cấu hình | Tiêu chí |
|---|---|---|
| CPU Golden Model | `Gen 1`, C++ scalar 1T (không SIMD) | Nhanh `3–4×` so với `exact`; Peak RAM `<= exact` và `<= 60%` `x265-slow (1T)`. |
| Tài nguyên & thông lượng FPGA | ZCU104 (`230K` LUT, `1,728` DSP, `312` BRAM), 2 nhân RTL | `4K60`; LUT, DSP và BRAM mỗi loại `<= 75%` (Post-Route, tính dự phòng lệch tải Tile). |
| Độ trễ & công suất | Low-latency FPGA | `< 1 ms` (mẫu đầu vào đầu tiên → byte CTU đầu tiên sau slice header); đo công suất toàn bo và `FPS/Watt`. |

### `NFR-04`: Bảo trì và tái lập

| Mã | Yêu cầu | Tiêu chuẩn đạt |
|---|---|---|
| `NFR-04.1` | Độc lập & an toàn đa luồng | Không thư viện ngoài ở lõi; bảng ROM bất biến (`constexpr`/`extern const`, không lock/alloc). |
| `NFR-04.2` | Tách phép đo | FPS/RAM đo trên `EDABK_ENABLE_BENCH_COUNTERS=OFF`; counter phần cứng đo bản build riêng (`ON`). |
| `NFR-04.3` | Sạch đường dẫn | Không chứa đường dẫn tuyệt đối máy cá nhân hoặc tệp tạm trong repo. |

## 4. Ràng buộc kiến trúc và phần cứng (`HW`)

### `HW-01`: Ràng buộc mã nguồn (`--mode=fast`)

| Mã | Ràng buộc | Quy định trong vòng xử lý CTU |
|---|---|---|
| `HW-01.1` | Không cấp phát động | Không `new`/`malloc`/mở rộng `std::vector`; chỉ dùng mảng tĩnh theo CTU `64×64` và Line Buffer. |
| `HW-01.2` | Không đệ quy | Cây CU/RQT dùng ngăn xếp mảng tĩnh (`kMaxCuDepth = 4`). |
| `HW-01.3` | Không số thực | Không `float`, `double`, `std::pow`, `std::sqrt`; dùng số nguyên fixed-point và bảng `constexpr`. |
| `HW-01.4` | Tách CABAC khỏi RDO | `CABAC_est/CTU = 0` và `CABAC_estBit/CTU = 0` ở pha CU/TU/Quant/SAO; CABAC chỉ chạy 1 lần khi xuất bitstream. |
| `HW-01.5` | Tiền phân tích độc lập | Tầng đầu chỉ đọc luma gốc nội CTU, không phụ thuộc CTU bên trái. |

#### Giao diện Intra hai tầng (`Fast Gradient10`)
- **Tầng 1 — [IntraPreAnalysis](../source/Lib/EncoderLib/IntraPreAnalysis.h):**
  - Đầu vào: luma gốc + stride, kích thước CTU/vùng hợp lệ, độ sâu CU, TU tối thiểu, bit depth, chroma format, QP, 2 cờ smoothing.
  - Đầu ra: bản đồ cạnh, cờ cắt nhánh, 7 mode cơ sở (G7) trên reference gốc nội CTU; **không** đọc ảnh tái tạo, PCS hay MPM thực.
- **Tầng 2 — [IntraRdoSearch](../source/Lib/EncoderLib/IntraRdoSearch.cpp):**
  - Lấy MPM thực, xếp hạng lại G7 và xét tối đa 3 MPM còn thiếu (chỉ SATD muộn cho MPM thiếu, chi phí RMD `uint64_t` Q12, hòa điểm giữ mode trước).
  - Full RDO dùng reference tái tạo (Top-3 cho PU `8×8`, Top-2 cho các cỡ khác); nơi duy nhất dựng RQT thử và quyết định TU.
- **Điều phối — `FlatEncCu`:** duyệt cây CU, so sánh chi phí, lưu/khôi phục trạng thái và công bố leaf vào PCS; dùng chung bộ đệm dự đoán tuần tự với 2 tầng trên.

| Trường `CtuPreAnalysisTable` | Quy ước Golden Model |
|---|---|
| Chỉ số PU (341 vị trí) | `base + (ly / s) × (64 / s) + lx / s` với `s = 64, 32, 16, 8, 4` → `base = 0, 1, 5, 21, 85` (`uint32_t`). |
| `puFlags`, `skipCuSplitByEdge` | `uint8_t`; bit 0 = hợp lệ, bit 1 = đã dùng (khi bật counter); cờ cắt nhánh gồm 85 vị trí (CU `64..8`). |
| `angModes`, `satd` | 5 hướng góc `uint8_t` (`2..34`) + 7 SATD thô `uint32_t` (Planar, DC, 5 góc). Hiệu lực đến CTU kế tiếp. |
| `allowTs4x4[256]` | `uint8_t` theo ô `4×4` (`ts4x4SlotIndex`, `HW-01.5`), bật `1` khi bước nhảy luma liền kề `>= 64` (`kTsMaxJumpThresh`) để gác cổng `TS 4×4` winner-only. |

### `HW-02`: Miền giá trị và độ rộng bit (`B` thuộc `{8, 10}`)

| Dữ liệu | Phạm vi `B`-bit | Giá trị 8-bit (`Main`) | Kiểu lưu trữ phần cứng |
|---|---|---|---|
| Mẫu điểm ảnh (`orig`, `pred`, `reco`) | `[0, 2^B - 1]` | `[0, 255]` | `ap_uint<B>` (`ap_uint<8>`) |
| Sai phân residual | `[-(2^B - 1), 2^B - 1]` | `[-255, 255]` | `ap_int<B+1>` (`int16_t` / `ap_int<9>`) |
| Hệ số trung gian Forward Transform | Theo chuẩn HEVC | Theo chuẩn HEVC | `int32_t` (cho cả 8/10-bit) |
| Hệ số sau lượng tử (`maxLog2TrDynamicRange = 15`) | `[-32768, 32767]` | `[-32768, 32767]` | `int16_t` (Main & Main10) |

> Giới hạn độ rộng bit được kiểm tra bằng `assert` ở cấu hình Debug.

### `HW-03`: Đường ống và ràng buộc khối FPGA
- **1-pass CTU Streaming:** Lệch pha `DBF(-4, -4)` và `SAO(-5, -5)` qua Line Buffer (BRAM/URAM); không đọc/ghi khung tái tạo qua DDR ở All-Intra.
- **RMD:** Tách bộ đếm SATD tính trước và SATD muộn theo MPM thực; SATD của PU bị loại là tập con của phần tính trước.
- **TQ & vòng phản hồi Intra:**
  - Mặc định `--mode=fast` dùng `quantIntParallelRdoq()` (3-stage `16-wide` prefix context trong CG `4×4` + 1-pass rate-aware `HDQ-SDH`, `28 KiB/lane` scratch hệ số + `768 B` mảng phụ CG).
  - Bảo toàn nguyên vẹn `quantIntRdoq()` và `quantCbpBits` cho đối chiếu bit-exact RTL `#17`.
  - Mọi thay đổi rút gọn thuật toán để đạt ngân sách chu kỳ/CTU (đo kèm `II` và stall của vòng phản hồi Intra trên RTL) phải cập nhật đồng bộ vào Golden Model C++.
- **SAO streaming:** `EncSampleAdaptiveOffset::StreamingCtuSaoStats` (`864 B/CTU`, `288 B/component`, bỏ `EO_PLAIN`), tối ưu offset vòng lặp cố định `k = 7..1` không phép chia động.
- **Cấu hình Tile/Slice khuyến nghị:** `2x1-lf0-s3` (`TileUniformSpacing=1`, `NumTileColumnsMinus1=1`, `LFCrossTileBoundaryFlag=0`, `SliceMode=3`, `SliceArgument=1`).
- **Van an toàn worst-case CABAC (`FlatEncCu`):**
  - Trần cứng: `kMaxBinsPerCtu = 24,576` (`kSaoHeaderHeadroomBins = 128`, `kMaxIntraBinsPerCtu = 24,448`); ngân sách dự trữ `CtuStreamPipeline::kMaxCabacBytesPerCtu8Bit = 16,384 B` (FIFO/backpressure vật lý do RTL `#16` xử lý).
  - Khi vượt trần (cực biên `QP 0..10` / nhiễu trắng), chạy 2 tầng nhân quả (không gọi `forwardBlockFixedPoint`): (1) cắt hệ số tần số cao theo scan ngược + `repairSdhParityMonotonic()` + tái tạo `inverseBlock` đồng bộ `m_bestRec[0]`/`m_ctuRecCanvas`; (2) backstop `CBF = 0` (`DC_IDX`). `0` drift `rec.yuv` và `0` đổi SHA256 ở `QP 22..37`.
- **BRAM/URAM & `ARRAY_PARTITION`:** Thu hẹp kiểu dữ liệu theo `HW-02`; ưu tiên URAM cho Line Buffer và Search Window Cache (LDP/LDB/RA).
- **CABAC (`250–300 MHz`, `II = 1`):** Viết RTL tay (SystemVerilog) để tránh giới hạn vòng renormalization của HLS.

## 5. Yêu cầu kiểm chứng (`VER`)

### `VER-01`: Kiểm chứng phần mềm

| Mã | Phạm vi | Tiêu chí đạt |
|---|---|---|
| `VER-01.1` | Build & CLI | Release `ctest --parallel 3` (`ModelTests`, `CliIoRegression`, `BenchmarkUtilsTest`) PASS 100%. |
| `VER-01.2` | An toàn bộ nhớ | Debug ASan/UBSan (`-O1 -UNDEBUG`, `halt_on_error=1:detect_leaks=1`) PASS 100%, gồm `QP = 0, 51`. |
| `VER-01.3` | Hồi quy `exact` | `verify_standalone_all_intra.py` `6/6` và `verify_hm_matrix.py` 100% ca hợp lệ so với HM 20.0. |
| `VER-01.4` | Chuẩn `fast` | 100% ca chuẩn giải mã bằng HM 20.0 `TAppDecoderStatic` khớp từng byte `rec.yuv` theo 3 cấp dữ liệu tại `NFR-02`. |
| `VER-01.5` | Báo cáo đo | Lưu đủ bộ chỉ số hiệu năng, BD-rate (PCHIP) và counter phần cứng vào `docs/reports/`. |
| `VER-01.6` | Inter QP cố định | `exact` khớp từng byte bitstream & `rec.yuv` với HM 20.0 trên LDP, LDB, RA Main và RA Main 10 (`Gen 4`). |

- **Danh sách chỉ số `VER-01.5`:** `FPS`, `RAM`, `BD-Y`/`BD-YUV`/`BD-SSIM` (trực tiếp với `x265-medium`/`x265-slow`/HW), `RMD/CTU`, `avg/max SATD_pels/CTU`, `avg/max TU/CTU`, `TU_pels/CTU`, `RDOQ/CTU`, `CABAC_bins/CTU`, `max_CABAC_bytes/CTU`, `Tile_*_imbalance`, `CABAC_est/CTU`, `estBit/CTU`.
- **Quy tắc RA `VER-01.6`:** Dùng `>= effectiveIntraPeriod + GOPSize + 1` frame (HM quy đổi `IntraPeriod = -32` theo fps); giải mã lại từ điểm truy cập ngẫu nhiên thứ hai và đối chiếu với luồng giải mã từ đầu theo thứ tự hiển thị.

### `VER-02`: Điều kiện chuyển sang phần cứng

| Mã | Điều kiện | Tiêu chí đạt |
|---|---|---|
| `VER-02.1` | Chốt Golden Model | Cố định thuật toán, bit-width và đạt `VER-01` tương ứng (`VER-01.1..01.5` cho AI `Gen 2`, thêm `VER-01.6` cho Inter `Gen 3/4`). |
| `VER-02.2` | Giao diện `ARM-PL/DDR` | Đủ thanh ghi điều khiển, descriptor Y/Cb/Cr, stride/alignment, trạng thái phiên và xử lý lỗi/thử lại. |
| `VER-02.3` | Cosim từng khối | Golden test vector (`PreAnalysis -> RMD -> Intra/Inter -> TQ -> DBF -> SAO -> CABAC`) khớp bit/byte trên QuestaSim/Vivado + `TAppDecoderStatic`. |
