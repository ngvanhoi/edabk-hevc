# Kế hoạch Triển khai HEVC All-Intra Encoder Bit-Exact trên ZCU104 bằng Vitis HLS

- **Baseline tham chiếu:** `/home/hoinguyen/Documents/Video_Compression/edabk-hevc` tại commit `e0eb9e5` (C++17 scalar thuần, đối chiếu bit-exact với `HM-20.0` `ecca89f`).
- **Phạm vi codec:** HEVC All-Intra, Main profile, 4:2:0 8-bit, CTU `64×64`, 1 tile, 1 slice, WPP tắt.
- **Nền tảng đích:** Board **ZCU104** (`XCZU7EV-2FFVC1156`), sử dụng **PS DDR4** sẵn có qua cổng `S_AXI_HP`, điều khiển từ **Linux/PetaLinux trên ARM Cortex-A53** (XRT hoặc UIO/`udmabuf`), trần cấp phát DDR Arena cho **1920×1080** (padding tối đa **1920×1088** khi bật `ConformanceWindowMode=1`).
- **Tổ chức mã nguồn:** Giữ nguyên 100% `source/` làm golden library đối chiếu; toàn bộ mã tổng hợp HLS, testbench, script Vitis/Vivado và host app trên ZCU104 đặt tách biệt trong thư mục mới `hls/` (`hls/include`, `hls/src`, `hls/tb`, `hls/scripts`, `hls/host`).

---

## 1. Phân tách Mốc Triển khai & Phạm vi Nghiệm thu

Toàn bộ encoder được đưa vào **Programmable Logic (PL)** ngay từ đầu. Các mốc được tách rạch ròi để khóa tính đúng đắn từng byte trước khi tối ưu hiệu năng:

| Mốc | Kiến trúc & Phạm vi | Cổng nghiệm thu bắt buộc |
| :--- | :--- | :--- |
| **Mốc 1a** *(Core Mainline On-Board)* | Toàn bộ encoder trong PL (`1 core CTU`, multi-pass qua PS DDR4 theo đúng thứ tự `e0eb9e5`). Hỗ trợ cấu hình mặc định `cfg/encoder_intra_main.cfg`. Toàn bộ layout DDR Arena, descriptor buffer và thanh ghi giao tiếp được thiết kế sẵn theo cận trên của Mốc 1b. | Khớp SHA-256 `str.bin`, `rec.yuv` và giải mã khớp bằng `TAppDecoder` trên ZCU104 cho **6 ca chuẩn (`test/verify_standalone_all_intra.py`)** + **1 ca sát trần `1920×1080`**. |
| **Mốc 1b** *(Full Scope Parity On-Board)* | Mở đầy đủ toàn bộ nhánh công cụ và hình học hợp lệ của `e0eb9e5`: `RDOQ` / `RDOQTS` (`0/1` kết hợp `QuantScalar`), `SAOLcuBoundary` (`0/1`), `testSAODisableAtPictureLevel` (`0/1`), `TransformSkip` / `TransformSkipFast`, `SignDataHiding`, `StrongIntraSmoothing`, `FastUDIUseMPM`, `LoopFilterDisable` & `Beta/TcOffset_div2`, `DecodingRefreshType` (`0/1/2`), `ReWriteParamSetsFlag` (`0/1`), `CABACZeroWordPadding` (`0/1`), `ConformanceWindowMode` (`0/1`), ma trận `MaxPartitionDepth ∈ [1..4]`, `QuadtreeTULog2Min/MaxSize ∈ [2..5]`, `QuadtreeTUMaxDepthIntra ∈ [1..5]`. | Khớp byte-exact với `e0eb9e5` & HM chấp nhận trên ZCU104 cho đủ **215 ca mở rộng** (`52` mức QP `0..51` + `96` tổ hợp cờ công cụ + `54` ca ma trận CU/TU + `13` ca biên) + **1 ca sát trần `1920×1080` (`ConformanceWindowMode=1` → `1920×1088`)**. |
| **Mốc 2** *(Tối ưu Dựa trên Số đo Thực tế)* | Chỉ bắt đầu sau khi có số đo `WNS`, tài nguyên Post-Route và bộ đếm chu kỳ thật từ Mốc 1b: tối ưu `II`/pipeline các điểm nóng (đặc biệt `QuantRDOQ` và `Transform`), thử nghiệm gộp streaming theo CTU (`Deblocking → SAO → CABAC` qua BRAM/URAM line buffer), khảo sát biên độ tie-break để đánh giá thu hẹp FP64 nếu chứng minh được bit-exact, và nhân bản nhiều core CTU song song cấp frame nếu còn dư tài nguyên. | Giữ nguyên 100% SHA-256 bit-exact với Mốc 1b trên toàn bộ suite; báo cáo tăng tốc dựa trên số đo thực trên board. |

---

## 2. Trụ cột 1: Ranh giới ARM (PS) ↔ PL, Trạng thái Phiên & Luồng Multi-Pass

### 2.1. Phân công PS vs PL
* **ARM Cortex-A53 (PS — Host App mỏng trên Linux):**
  - Đọc CLI & file `.cfg` bằng parser sẵn có ([EncAppCfg.cpp](file:///home/hoinguyen/Documents/Video_Compression/edabk-hevc/source/App/EncApp/EncAppCfg.cpp)), cấp phát vùng nhớ CMA/`udmabuf` liên tục trên PS DDR4.
  - Gửi lệnh `CMD_INIT_SESSION` (1 lần/chuỗi) và `CMD_ENCODE_FRAME` (1 lần/`poc`) qua `s_axilite`, chờ `ap_done`, kiểm tra `err_code`, rồi ghi trực tiếp `ddr_au_annexb_out[0 .. out_au_bytes - 1]` ra `str.bin` và (nếu bật `-o`) `ddr_rec_yuv_out` ra `rec.yuv`.
  - **ARM không thực hiện** sinh `VPS/SPS/PPS`, `SliceHeader`, pad/crop `ConformanceWindow`, `writeNaluContent` (`0x03` EPB), `applyCabacZeroWordPadding` hay đóng gói Annex-B.
* **PL Top IP (`hevc_enc_top`):**
  - Thực thi toàn bộ quy trình mã hóa All-Intra từ YUV thô đầu vào tới Access Unit Annex-B hoàn chỉnh và YUV tái tạo đã crop.

### 2.2. Vòng đời Phiên (Session State) vs Tham số theo Frame (`poc`)
1. **Lệnh `CMD_INIT_SESSION`:**
   - **Cấu hình cố định theo chuỗi (`HlsSessionCfg`):** `inputWidth`, `inputHeight`, `sourceWidth`, `sourceHeight`, `confWinLeft/Right/Top/Bottom`, `profileIdc`, `levelIdc`, `qp`, `intraPeriod`, `decodingRefreshType`, `reWriteParamSetsFlag`, `maxCUWidth/Height` (`64`), `maxPartitionDepth`, `quadtreeTULog2MinSize`, `quadtreeTULog2MaxSize`, `quadtreeTUMaxDepthIntra`, `useAMP`, `useSAO`, `saoLcuBoundary`, `testSAODisableAtPictureLevel`, `saoEncodingRate` / `saoEncodingRateChroma` (truyền raw IEEE-754 bit pattern), `useRDOQ`, `useRDOQTS`, `useTransformSkip`, `useTransformSkipFast`, `log2MaxTransformSkipBlockSize`, `useSignDataHiding`, `useStrongIntraSmoothing`, `fastUDIUseMPM`, `tmvpModeId`, `loopFilterDisable`, `loopFilterOffsetInPPS`, `loopFilterBetaOffsetDiv2`, `loopFilterTcOffsetDiv2`, `lfCrossSliceBoundaryFlag`, `lfCrossTileBoundaryFlag`, `cabacZeroWordPaddingEnabled`, cùng descriptor `work_arena`.
   - **Hành động của PL:** Kiểm tra hợp lệ phạm vi cấu hình (khớp [EncAppCfg.cpp](file:///home/hoinguyen/Documents/Video_Compression/edabk-hevc/source/App/EncApp/EncAppCfg.cpp#L416-L558)) và kiểm tra `work_arena.capacity_bytes >= requiredArenaBytes(sourceWidth, sourceHeight)`; dựng sẵn `VPSParams`, `SequenceParams`, `PictureParams`; nạp các hằng số FP64 ứng với `qp` từ bảng ROM 52-QP; đặt `session_initialized = true` và **reset thanh ghi phiên `m_lastIDR = 0`** (khớp `EncLib::init` tại [EncLib.cpp](file:///home/hoinguyen/Documents/Video_Compression/edabk-hevc/source/Lib/EncoderLib/EncLib.cpp#L318)).
   - *Ghi chú trạng thái `m_saoDisabledRate`:* Trong [EncSampleAdaptiveOffset.cpp](file:///home/hoinguyen/Documents/Video_Compression/edabk-hevc/source/Lib/EncoderLib/EncSampleAdaptiveOffset.cpp#L259-L272), `m_saoDisabledRate` chỉ được đọc khi `picTempLayer > 0`; do All-Intra khóa `slice.depth = 0` ([EncLib.cpp](file:///home/hoinguyen/Documents/Video_Compression/edabk-hevc/source/Lib/EncoderLib/EncLib.cpp#L361)), biến này không tác động đầu ra liên-frame. Tuy nhiên nếu reset phiên, PL vẫn xóa sạch mảng nội bộ này để đồng nhất tuyệt đối với `EncLib::init`.
2. **Lệnh `CMD_ENCODE_FRAME`:**
   - **Tham số theo frame:** `poc`, `writeReconFlag`, cùng descriptor của `raw_yuv_in`, `au_annexb_out`, `rec_yuv_out`.
   - **Cập nhật trạng thái phiên:** PL tính `nalType = resolveAllIntraNalType(poc, intraPeriod, decodingRefreshType)` ([EncLib.cpp](file:///home/hoinguyen/Documents/Video_Compression/edabk-hevc/source/Lib/EncoderLib/EncLib.cpp#L129-L147)); nếu `nalType == NAL_UNIT_CODED_SLICE_IDR_W_RADL || nalType == NAL_UNIT_CODED_SLICE_IDR_N_LP` thì **cập nhật và lưu giữ `m_lastIDR = poc`** trong thanh ghi phiên của PL ([EncLib.cpp](file:///home/hoinguyen/Documents/Video_Compression/edabk-hevc/source/Lib/EncoderLib/EncLib.cpp#L347-L350)) để dùng cho `pocLsb` ở các frame `CRA`/`TRAIL_R` tiếp theo ([VLCWriter.cpp](file:///home/hoinguyen/Documents/Video_Compression/edabk-hevc/source/Lib/EncoderLib/VLCWriter.cpp#L364-L369)).

### 2.3. Đặc tả Descriptor Buffer, Kiểm tra Tràn & Thanh ghi Trạng thái

Mỗi buffer truyền qua `s_axilite` đi kèm địa chỉ cơ sở 64-bit, dung lượng tối đa (bytes) và stride (nơi áp dụng):

| Buffer Descriptor | Trường thông số (`s_axilite`) | Quy tắc kiểm tra biên & An toàn |
| :--- | :--- | :--- |
| `raw_yuv_in` | `addr_y`, `addr_u`, `addr_v`, `stride_y`, `stride_uv`, `cap_y_bytes`, `cap_uv_bytes` | Kiểm tra `stride_y >= inputWidth`, `stride_uv >= inputWidth/2`, dung lượng đủ `height * stride`. |
| `work_arena` | `addr`, `capacity_bytes` | Kiểm tra tại `CMD_INIT_SESSION`: nếu `capacity_bytes < requiredArenaBytes(sourceW, sourceH)` → trả `ERR_ARENA_TOO_SMALL`. |
| `au_annexb_out` | `addr`, `capacity_bytes` | Kiểm tra trước mỗi byte ghi (cả `rbspSubstreamBuf` lẫn `au_annexb_out`). Nếu tràn → dừng ghi ngay, trả `ERR_RBSP_OVERFLOW` hoặc `ERR_AU_OVERFLOW`. |
| `rec_yuv_out` | `addr_y`, `addr_u`, `addr_v`, `stride_y`, `stride_uv`, `cap_y_bytes`, `cap_uv_bytes` | Chỉ kiểm tra & ghi khi `writeReconFlag != 0`. Thiếu dung lượng → trả `ERR_RECON_OVERFLOW`. |

**Thanh ghi trạng thái trả về (`HlsFrameStatus`):** `err_code` (`0 = OK`, `ERR_NOT_INITIALIZED`, `ERR_INVALID_CFG`, `ERR_ARENA_TOO_SMALL`, `ERR_RBSP_OVERFLOW`, `ERR_AU_OVERFLOW`, `ERR_RECON_OVERFLOW`), `out_au_bytes`, `out_recon_bytes`, `out_vcl_plus_ps_bits` (tương ứng `EncFrameStats::bits` không tính start code Annex-B, khớp [EncLib.cpp](file:///home/hoinguyen/Documents/Video_Compression/edabk-hevc/source/Lib/EncoderLib/EncLib.cpp#L450-L458)), `out_nal_unit_type`, `out_num_bins_coded`, `out_zero_words_inserted` (chẩn đoán xác nhận nhánh `cabac_zero_word`), và `out_cycles_pass[0..4]` (hardware cycle counter cho từng pass).

### 2.4. Luồng Thực thi 6 Pha Tuần tự trong PL (Mốc 1a & 1b)

```mermaid
flowchart TD
    PS["ARM Cortex-A53 (PS)\nChỉ cấu hình, cấp DMA buffer, đọc kết quả"] --> P0

    subgraph PL["PL Top IP: hevc_enc_top (1 Core CTU, Multi-Pass qua PS DDR4)"]
        P0["Pass 0: Raw YUV Load + Conformance Pad + Margin=2\n(raw_yuv_in -> work_arena.orgPlanes)"]
        P1["Pass 1: CompressSlice (ctuRsAddr = 0 .. numCtus-1)\nEncCu + IntraSearch + TrQuant/RDOQ + countCtuBits\n-> Ghi Pre-DBF recPlanes + ctuSyntaxArena + coeffArena"]
        P1B["Pass 1b (chỉ khi useSAO && saoLcuBoundary):\nQuét Pre-DBF recPlanes -> work_arena.preDbfStatData"]
        P2["Pass 2: DeblockIntraPicture\nLượt 1: EDGE_VER toàn ảnh -> Lượt 2: EDGE_HOR toàn ảnh"]
        P3["Pass 3: SaoFilterPicture (khi useSAO)\nCopy rec -> saoTemp (+Margin=2) -> getStatistics (+preDBF)\n-> decidePicParams -> decideBlkParams + offsetCTU\n-> testSAODisableAtPictureLevel -> chốt sliceSaoEnabled"]
        P4["Pass 4: Bitstream & Recon Output trong PL\n- VLCWriter(VPS/SPS/PPS) + EPB + Annex-B (nếu writePS)\n- BinEncoder + CABACWriter -> rbspSubstream + numBinsCoded\n- VLCWriter(SliceHdr+Align) + rbspSubstream -> EPB + cabac_zero_word -> Annex-B\n- Nếu writeReconFlag: Crop recPlanes (inputW x inputH) -> rec_yuv_out"]
    end

    P0 --> P1 --> P1B --> P2 --> P3 --> P4 --> PS
```

**Chi tiết bảo toàn bit-exact cho Pass 4 ([NALWriter.cpp](file:///home/hoinguyen/Documents/Video_Compression/edabk-hevc/source/Lib/EncoderLib/NALWriter.cpp#L29-L115)):**
1. **Emulation Prevention (`0x03`):** Trong `writeNaluContent`, giữ đúng logic `if (zeroCount == 2 && v <= 3) emit(0x03)` và **điều kiện đuôi RBSP** `if (zeroCount > 0) emit(0x03)` ([NALWriter.cpp](file:///home/hoinguyen/Documents/Video_Compression/edabk-hevc/source/Lib/EncoderLib/NALWriter.cpp#L41-L44)).
2. **Start code Annex-B:** Áp dụng trực tiếp quy tắc của [NALWriter.cpp](file:///home/hoinguyen/Documents/Video_Compression/edabk-hevc/source/Lib/EncoderLib/NALWriter.cpp#L104-L106): **prefix 4 byte (`00 00 00 01`) cho NAL đầu tiên trong access unit (`nalIdx == 0`) hoặc bất kỳ `VPS/SPS/PPS` nào; prefix 3 byte (`00 00 01`) cho các NAL còn lại** (ví dụ Slice NALU khi đi sau `VPS/SPS/PPS`).
3. **`applyCabacZeroWordPadding`:** Giữ nguyên phép chia số nguyên `(32 / 3)` (`== 10`) trong `threshold = (32 / 3) * numBytesInVclNalUnits + (rawBits / 32)` và công thức `targetBytes = ((binCountsInNalUnits - (rawBits / 32)) * 3 + 31) / 32`, với `numBytesInVclNalUnits = 2 (NAL header) + payload sau EPB` (không gồm start code Annex-B) ([NALWriter.cpp](file:///home/hoinguyen/Documents/Video_Compression/edabk-hevc/source/Lib/EncoderLib/NALWriter.cpp#L77-L92)).

---

## 3. Trụ cột 2: Kiến trúc Bộ nhớ (`ddr_work_arena` Cận 1b & On-Chip 1 Core CTU)

### 3.1. Dự toán `ddr_work_arena` trên PS DDR4 (Trần `1920 × 1088` = `510` CTU)

*Lưu ý: Mọi con số dung lượng dưới đây là **dự toán thiết kế** tính theo cận trên của Mốc 1b (`510` CTU), được kiểm chứng bằng unit test kích thước ở Pha 0 và cơ chế kiểm tra `capacity_bytes` trong IP.*

| Vùng con trong `work_arena` | Nội dung & Cận cấu trúc (Max `510` CTU) | Dự toán dung lượng |
| :--- | :--- | ---: |
| `orgPlanes` | `Y: 1924×1092`, `Cb/Cr: 964×548` (`Margin=2`) | `~3,2 MB` *(8-bit)* / `~6,3 MB` *(Pel 16-bit)* |
| `recPlanes` | `Y: 1924×1092`, `Cb/Cr: 964×548` (`Margin=2`) | `~3,2 MB` / `~6,3 MB` |
| `saoTempPlanes` | Bản sao sau DBF kèm `Margin=2` cho SAO | `~3,2 MB` / `~6,3 MB` |
| `ctuSyntaxArena[510]` | Mỗi CTU: `numLeaves (<=64)`, `HlsCuLeaf[64]`, `cell4x4Map[16][16]`, pool `RQTNode[341]` (đủ mọi cây CU/TU `4×4..64×64` Mốc 1b) | `~7,2 MB` |
| `coeffArena` | `510 × (4096 Y + 1024 Cb + 1024 Cr)` hệ số theo Z-order `4×4` (`int16_t` hoặc `int32_t`) | `~6,3 MB` *(16-bit)* / `~12,5 MB` *(32-bit)* |
| `saoStatsArena` | `statData[510]` + `preDBFstatData[510]` + `saoBlkParams[510]` + `reconParams[510]` | `~8,3 MB` |
| `rbspSubstreamBuf` | Luồng byte thô trước `SliceHeader` & EPB (mở rộng **16 MB** để an toàn cho ca `1080p` tại `QP=0` nhiều bypass/escape) | `16,0 MB` *(dự phòng cận xấu)* |
| **Tổng `work_arena` + `au_annexb_out`** | Tổng `work_arena` dự toán **`~48–60 MB`** + `ddr_au_annexb_out` dự phòng **`24 MB`** | **`~72–84 MB`** *(trên 2 GB PS DDR4)* |

### 3.2. Bộ nhớ On-Chip (BRAM / URAM / LUTRAM) trong Core CTU

* **CTU Local Cache (nạp đầu CTU, ghi cuối CTU — loại bỏ truy cập DDR trong vòng lặp RDO):**
  - `ctuOrgLocal` (`64×64` Y + `2×32×32` Cb/Cr) và `ctuRecWorking`.
  - **Viền tham chiếu Pre-DBF lân cận:** Hàng trên + trên-phải (`129` Y + `2×65` C từ `ry-1`), cột trái (`65` Y + `2×33` C từ `rx-1`), cùng `cuDepth` và `lumaIntraMode` của hàng/cột `4×4` sát biên trái & trên.
* **Scratchpad RDO nội bộ CTU:**
  - `m_recoYuvBest[0..3]` & `m_recoYuvTemp[0..3]` ([EncCu.h](file:///home/hoinguyen/Documents/Video_Compression/edabk-hevc/source/Lib/EncoderLib/EncCu.h#L67-L69)).
  - Stack đệm cho vòng lặp phẳng `IntraSearch` (`bestPuCoeffs/Reco`, `bestSingleCoeff/Reco[trDepth=0..4]`, `bestChromaCoeffs/Reco`).
  - Mảng tạm trong `QuantRDOQ::rateDistOptQuant`: `pdCostCoeff[1024]`, `pdCostSig[1024]`, `pdCostCoeff0[1024]`, `rateIncUp/Down[1024]`, `sigRateDelta[1024]`, `deltaU[1024]`.
  - `CabacRdState`: `maxTotalCUDepth` tối đa `= 4` ([EncLib.cpp](file:///home/hoinguyen/Documents/Video_Compression/edabk-hevc/source/Lib/EncoderLib/EncLib.cpp#L188-L189), [ChromaFormat.h](file:///home/hoinguyen/Documents/Video_Compression/edabk-hevc/source/Lib/CommonLib/ChromaFormat.h#L104-L107)) → `levels` có tối đa `5 × CI_NUM (5) = 25` slots + `goOn`, mỗi slot gồm 202 `BinProbModel` + `m_fracBits` + `m_uiBinsCoded` + `m_grAdaptStats[4]`.
  - Bảng ROM biên dịch tĩnh (`HlsRomTables.h`, `HlsQpTables.h`).

*(Không khóa trước con số giả định về % LUT/BRAM/URAM/DSP hay `II=1`/`250–300 MHz`; mọi thông số này sẽ được đọc từ ước tính `csynth` ở Pha 1–4 và chốt bằng Vivado Post-Route ở Pha 5.)*

---

## 4. Trụ cột 3: Chuyển đổi C++17 Chuẩn Xác, Kiểm định Số thực / Tie-Break & Lộ trình Phân pha

### 4.1. Khử đệ quy, Đa hình ảo & Nhánh công cụ chuẩn baseline
1. **Khử đệ quy có tham số hóa cận động (hỗ trợ đủ Mốc 1b):**
   - `EncCu::compressCu` → stack tường minh 4 mức `CuDfsFrame cuStack[4]`, dừng chia ở `depth == log2DiffMaxMinCodingBlockSize` (`∈ [0..3]`).
   - `IntraSearch::recurIntraCodingLumaQT` / `recurIntraChromaCodingQT` → stack tường minh 5 mức `RqtDfsFrame trStack[5]`, tuân theo đúng `cuMinTuLog2`, `tuLog2Min`, `tuLog2Max`, `tuMaxDepthIntra`.
   - `DeblockingPicture`, `CABACWriter::codeTransformTree` & `PictureCodingStructure::traverseCtuQuadtree` → duyệt phẳng trên `rqtNodes[341]` và `cell4x4Map[16][16]` (bỏ `std::function` và con trỏ hàm `CoeffLookup`).
2. **Chọn đường lượng tử hóa theo từng khối TU ([QuantRDOQ.cpp](file:///home/hoinguyen/Documents/Video_Compression/edabk-hevc/source/Lib/CommonLib/QuantRDOQ.cpp#L95), [IntraSearch.cpp](file:///home/hoinguyen/Documents/Video_Compression/edabk-hevc/source/Lib/EncoderLib/IntraSearch.cpp#L429)):**
   - Giữ đúng quy tắc: `const bool useRdoqForBlock = params.useTransformSkip ? cfg.useRDOQTS : cfg.useRDOQ;`.
   - Chỉ gọi `CABACWriter::estBit` và `QuantRDOQ::rateDistOptQuant` khi `useRdoqForBlock == true`; khi `false` (ví dụ block dùng Transform Skip khi `RDOQ=1, RDOQTS=0`), đi qua nhánh `Quant::quantScalar` + `signBitHidingHDQ`.
3. **Khử đa hình ảo & cấp phát động:**
   - Thay `BinEncIf` bằng template tĩnh `HlsCabacWriter<HlsBitEstimator>` và `HlsCabacWriter<HlsBinEncoder>`.
   - Thay `initROM()` (`new UInt[]`) bằng bảng hằng `constexpr` trong `HlsRomTables.h`.

### 4.2. Kiểm định Số thực IEEE-754 (`Double`), Thứ tự Làm tròn & Tie-Break
1. **Nạp hằng số FP64 tương thích C++17 & Vitis HLS (không dùng `std::bit_cast` của C++20):**
   - Khai báo bảng hằng 52-QP (`dLambda`, `sqrtLambda`, `weightCb/Cr`, `dLambdaMotionSAD`, `errScaleNoScalingList`, `sbhRdFactor`) bằng **C++17 hexadecimal floating-point literals (`0x1.xxxxxxxxxxxxxP+n`)** trực tiếp cho kiểu `constexpr double` (chuẩn ISO C++17, giữ trọn vẹn 52-bit mantissa + exponent mà không cần ép kiểu runtime hay C++20).
   - Kiểm chứng chéo bằng `std::memcpy(&u64, &val, sizeof(uint64_t))` so khớp với raw hex xuất từ `e0eb9e5` trên x86_64, đồng thời kiểm tra trên cả C-sim và RTL co-sim.
2. **Tắt gộp FMA & Cấm tái sắp xếp phép tính `double`:**
   - Build host reference và C-sim với `-ffp-contract=off` để tách rời `dmul` + `dadd` (2 lần làm tròn IEEE-754) khớp hành vi RTL mặc định của Vitis HLS.
   - Cấm `#pragma HLS expression_balance` hoặc đảo chiều vòng lặp trên mọi bộ tích lũy `double` (`d64BlockUncodedCost`, `d64BaseCost`, `rdStats`, `totalCost` SAO).
3. **Bảng kiểm toán thứ tự duyệt & Tie-Break ở từng điểm chọn ứng viên:**

| Điểm quyết định RDO | Mã nguồn tham chiếu | Thứ tự duyệt & Điều kiện cập nhật bắt buộc giữ nguyên |
| :--- | :--- | :--- |
| Rough mode list (`selectLumaRoughModes`) | [IntraSearch.cpp](file:///home/hoinguyen/Documents/Video_Compression/edabk-hevc/source/Lib/EncoderLib/IntraSearch.cpp#L171-L188) | Duyệt `modeIdx = 0..34`; trong `updateCandList` duyệt `shift` tăng dần, dùng `cost < candCostList[...]`. |
| Luma PU mode & pass `bCheckFirst=false` | [IntraSearch.cpp](file:///home/hoinguyen/Documents/Video_Compression/edabk-hevc/source/Lib/EncoderLib/IntraSearch.cpp#L966-L998) | Duyệt `uiMode` tăng dần với `dPUCost < dBestPUCost`; sau đó chạy lại `uiBestPUMode` với `bCheckFirst=false` và `dPUCost < dBestPUCost`. |
| TU TransformSkip vs DCT/DST & RQT Split | [IntraSearch.cpp](file:///home/hoinguyen/Documents/Video_Compression/edabk-hevc/source/Lib/EncoderLib/IntraSearch.cpp#L609-L888) | Thử `modeId = 0` trước `modeId = 1` (TS), dùng `singleCostTmp < dSingleCost`; so sánh chia TU dùng `dSplitCost < dSingleCost`. |
| Chroma mode (`estIntraPredChromaQT`) | [IntraSearch.cpp](file:///home/hoinguyen/Documents/Video_Compression/edabk-hevc/source/Lib/EncoderLib/IntraSearch.cpp#L1095-L1129) | Duyệt `uiMode = 0..4` theo `getAllowedChromaDirs`, dùng `dCost < dBestCost`. |
| CU `2Nx2N` vs `NxN` & Split CU | [EncCu.cpp](file:///home/hoinguyen/Documents/Video_Compression/edabk-hevc/source/Lib/EncoderLib/EncCu.cpp#L276-L429) | Thử `SIZE_2Nx2N` trước `SIZE_NxN` với `cand.totalCost < bestCost`; so sánh chia CU dùng `splitCost < outBestCost`. |
| `QuantRDOQ::xGetCodedLevel` & `iBestLastIdxP1` | [QuantRDOQ.cpp](file:///home/hoinguyen/Documents/Video_Compression/edabk-hevc/source/Lib/CommonLib/QuantRDOQ.cpp#L420-L657) | `xGetCodedLevel` duyệt `uiAbsLevel` **giảm dần** (`uiMaxAbsLevel` → `uiMinAbsLevel`) với `dCurrCost < rd64CodedCost`; vòng `iBestLastIdxP1` duyệt **ngược** CG & scanPos với `totalCost < d64BestCost`. |
| `Sign Bit Hiding` (Scalar & RDOQ) | [Quant.cpp](file:///home/hoinguyen/Documents/Video_Compression/edabk-hevc/source/Lib/CommonLib/Quant.cpp#L142-L193), [QuantRDOQ.cpp](file:///home/hoinguyen/Documents/Video_Compression/edabk-hevc/source/Lib/CommonLib/QuantRDOQ.cpp#L535-L588) | Duyệt **ngược** `n` từ cuối CG về `0` với `curCost < minCostInc`; riêng trong RDOQ (`QuantRDOQ.cpp:549`) dùng `if (costUp < costDown)` (khi bằng nhau lấy nhánh `else` = `costDown`, `curChange = -1`). |
| SAO (`xRoundIbdi`, Offset, Band, Merge, PicDisable) | [EncSampleAdaptiveOffset.cpp](file:///home/hoinguyen/Documents/Video_Compression/edabk-hevc/source/Lib/EncoderLib/EncSampleAdaptiveOffset.cpp#L32-L778) | `xRoundIbdi` làm tròn nửa ra xa 0 (`x >= 0 ? Int(x+0.5) : Int(x-0.5)`); chọn offset/band/mode dùng `<`; riêng điều kiện tắt SAO toàn ảnh dòng `767` dùng **`totalCost >= 0.0`**. |

### 4.3. Lộ trình Phân pha & Tách bạch Ước tính (`csynth`) vs Số đo (`Post-Route` / `Board`)

1. **Pha 0 — Hạ tầng `hls/`, Chuẩn hóa FP64 & Golden Vectors:**
   - Tạo khung thư mục `hls/`, kiểm chứng build `e0eb9e5` với `-ffp-contract=off`.
   - Sinh `HlsQpTables.h` (hex-float C++17) và `HlsRomTables.h` (`constexpr`), kèm công cụ dump golden vectors cho 4 tầng: TU, CU/CTU, từng Pass ảnh, và Access Unit Annex-B.
2. **Pha 1 — Khối Datapath Cốt lõi (`HlsIntraPred`, `HlsTransform`, `HlsQuant`, `HlsQuantRDOQ`):**
   - Triển khai & kiểm chứng C-sim + RTL co-sim tầng TU trên hàng chục nghìn vector (gồm cả `RDOQ=0/1`, `RDOQTS=0/1`, `TransformSkip=0/1`, `SBH=0/1`).
   - Ghi nhận **ước tính `csynth`** ban đầu (timing, latency/II ước tính, DSP/BRAM/LUT).
3. **Pha 2 — Khối `HlsCabac` (`BitEstimator` + `BinEncoder`) & `HlsVlcNal` (`VLCWriter` + `NALWriter`):**
   - Triển khai Pass 4 hoàn chỉnh trong PL.
   - *Vector kiểm chứng chuyên biệt cho `cabac_zero_word`:* Ngoài `QP=0`, bổ sung (a) unit test trực tiếp kích vượt `threshold` tại `NALWriter.cpp:77` kiểm tra cả `enabled=1` và `enabled=0`, và (b) frame tổng hợp đồng nhất kích thích chuỗi dài MPS bão hòa để xác nhận thanh ghi `out_zero_words_inserted > 0` trên thực tế chuỗi mã hóa.
   - Nghiệm thu C-sim + RTL co-sim Pass 4 bằng `PictureCodingStructure` golden từ `e0eb9e5`.
4. **Pha 3 — Khử đệ quy `HlsIntraSearch` & `HlsEncCu` (Pass 1: `CompressSlice` 1 Core CTU):**
   - Ghép Pha 1 + `HlsBitEstimator` thành vòng lặp stack phẳng đọc/ghi `work_arena` (kèm CTU local cache).
   - Nghiệm thu C-sim tầng CTU/Frame cho `Pre-DBF recPlanes`, `ctuSyntaxArena`, `coeffArena` khớp 100% với `e0eb9e5`.
5. **Pha 4 — Khối `HlsDeblock` (Pass 2), `HlsSao` (Pass 1b + Pass 3) & Tích hợp Top IP Mốc 1a:**
   - Ghép đủ Pass 0 → Pass 4 thành Top IP `hevc_enc_top` (kèm kiểm tra tràn buffer và state `m_lastIDR`).
   - Chạy **C-sim** cho 6 ca chuẩn (`encoder_intra_main.cfg`) + ca `1920×1080` + vector `cabac_zero_word`.
   - Chạy **RTL Co-simulation** trên các ca vi mô (`64×64`, `128×128`, `66×66` biên lẻ, `QP=0/32`) để xác nhận giao thức AXI4/FIFO/FSM và bit-exact RTL.
6. **Pha 5 — Tích hợp Vivado, Place & Route & Nghiệm thu Mốc 1a trên Board ZCU104:**
   - Tích hợp vào Block Design `Zynq UltraScale+ MPSoC` (`S_AXI_HP0..3_FPD`, `M_AXI_HPM0_FPD`), tổng hợp & Place & Route.
   - **Tách bạch số liệu báo cáo:**
     - *Ước tính từ `Vitis HLS csynth`:* Chỉ dùng làm tham chiếu trong pha thiết kế.
     - *Số đo thật sau Vivado Place & Route (`WNS >= 0`) & chạy trực tiếp trên board ZCU104:* Báo cáo xung nhịp chạy thật, % tài nguyên post-route, số chu kỳ từng Pass (`out_cycles_pass`), và FPS thực nghiệm trên **6 ca chuẩn + ca sát trần `1920×1080`**.
7. **Pha 6 — Mở rộng & Nghiệm thu Mốc 1b (215 ca + ca `1920×1080` pad `1920×1088`):**
   - Hoàn thiện/bật toàn bộ testbench & xác minh trên board cho 52 mức QP, 96 tổ hợp cờ, 54 ma trận CU/TU, 13 ca biên và ca `1920×1080` với `ConformanceWindowMode=1`. Sau khi Gate Mốc 1b đạt 100% mới chuyển sang **Mốc 2**.
