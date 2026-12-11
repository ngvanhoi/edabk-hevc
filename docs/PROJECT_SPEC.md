# Đặc tả Hệ thống — `edabk-hevc`

## 1. Mô tả Tổng quan & Phạm vi Hệ thống (Overview & Scope)

### 1.1 Mô tả hệ thống
`edabk-hevc` là bộ mã hóa video chuẩn **HEVC / H.265 (ISO/IEC 23008-2)** phát triển độc lập bằng C++17, đóng vai trò **Golden Model** cho triển khai phần cứng **FPGA (RTL / Hybrid)**. Kiến trúc được thiết kế theo hướng tiến hóa có phân lớp từ lõi **All-Intra** đến **Full Video Codec IP** đầy đủ các chế độ và chức năng thương mại.

### 1.2 Mục tiêu thiết kế (Design Goals)
1. **Nhẹ & Độc lập:** Codebase gọn sạch, không phụ thuộc thư viện ngoài ở lõi mã hóa, mức chiếm dụng bộ nhớ RAM thấp hơn rõ rệt so với `libx265`.
2. **Đúng chuẩn tuyệt đối:** Bitstream đầu ra tuân thủ 100% chuẩn HEVC, giải mã khớp từng byte với bộ giải mã tham chiếu HM 20.0 (`TAppDecoderStatic`).
3. **Hiệu quả nén vượt trội:** Đạt bitrate thấp hơn (ở cùng PSNR) so với các IP FPGA thương mại và bộ mã hóa GPU chuyên dụng khi đối chiếu trong cùng chế độ/cấu hình, đồng thời đạt mức ngang hoặc vượt `x265-slow`.
4. **Tối ưu phần cứng FPGA:** Tách bạch đường dữ liệu cho triển khai FPGA (ZCU104 / UltraScale+) nhằm đạt thông lượng vượt trội so với IP soft-FPGA HEVC 4K60 thương mại, độ trễ xử lý dưới 1 ms và hiệu suất năng lượng (`FPS/Watt`) vượt xa GPU rời.

### 1.3 Phạm vi & Ranh giới Đối chiếu (Scope & Boundaries)
- **Phạm vi tiến hóa:** Chia thành 4 thế hệ sản phẩm kế thừa trực tiếp nhau (`Gen 1 → Gen 4`), trong đó phần cứng của mỗi thế hệ chỉ khởi tạo sau khi Golden Model C++ của thế hệ đó đã đóng băng.
- **Ranh giới so sánh công bằng:**
  - So sánh hiệu quả nén luôn thực hiện trong **cùng chế độ mã hóa** (All-Intra vs All-Intra ở `Gen 1–2`; Inter LDP/RA vs Inter LDP/RA ở `Gen 3–4`).
  - So sánh thông lượng đỉnh phần cứng luôn tách bạch giữa **IP soft-FPGA** cùng phân khúc chip và **GPU ASIC 4nm** (`NVENC / QSV / VCN`). FPGA soft-logic 16nm không cạnh tranh tốc độ đỉnh tuyệt đối của ASIC 4nm trên đơn chip, nhưng phải vượt trội về **hiệu quả nén (trong cùng chế độ)**, **độ trễ đầu-cuối** và **`FPS/Watt`**.

---

## 2. Yêu cầu Chức năng (Functional Requirements — `FR`)

### `FR-01` — Hợp đồng hai chế độ vận hành
| Chế độ | Vai trò | Yêu cầu bắt buộc |
|---|---|---|
| **`--mode=exact`** *(mặc định)* | Chuẩn tham chiếu nội bộ & bảo chứng `CommonLib` | Bit-exact 100% với HM 20.0 (`ecca89f`) trên cả `str.bin` và `rec.yuv`; làm mốc BD-rate **`0.00%`**. Mọi tối ưu của `turbo` không được làm sai lệch 1 byte của `exact`. |
| **`--mode=turbo`** | Golden Model cho FPGA (HLS / RTL) | Sinh bitstream HEVC hợp lệ 100% (`TAppDecoderStatic` khớp từng byte `rec.yuv`); tuân thủ toàn bộ ràng buộc phần cứng tại Mục 4. |

Mọi tính năng mới qua các thế hệ đều phải có mốc đối chứng `--mode=exact` / HM 20.0 để khóa chuẩn bitstream trước khi tối ưu sang `--mode=turbo`.

### `FR-02` — Giao diện Đầu vào / Đầu ra & Cấu hình
- **Đầu vào:** Chuỗi ảnh YUV raw planar (`4:2:0` ở `Gen 1–3`, mở rộng tùy chọn `4:2:2 / 4:4:4` ở `Gen 4`).
- **Đầu ra:** Bitstream HEVC chuẩn Annex-B (`VPS / SPS / PPS / Slice / NAL`) và chuỗi ảnh tái tạo `rec.yuv` (tùy chọn).
- **Cấu hình & Kiểm tra đầu vào:** Hỗ trợ tệp cấu hình (`.cfg`) và cờ dòng lệnh (CLI); phải có bộ kiểm tra tham số dùng chung ở cấp API lõi (`EncLib::init`) hoạt động trên cả bản Release lẫn Debug.

### `FR-03` — Yêu cầu tính năng theo 4 thế hệ sản phẩm

| Thế hệ | Phạm vi chức năng HEVC (ISO/IEC 23008-2) | Đích sản phẩm |
|---|---|---|
| **`Gen 1`** | **Core All-Intra Main (8-bit, 4:2:0):** Đủ 35 chế độ Intra, cây CU Quadtree (`64×64..8×8`), RQT, DCT/DST, Quant, Deblocking Filter (DBF), SAO, CABAC. | Golden Model mức thuật toán sạch phần cứng. |
| **`Gen 2`** | **Streaming, Đa nhân & 10-bit:** 1-pass CTU streaming (`Intra → DBF(-4,-4) → SAO(-5,-5) → CABAC`), Tiles, WPP, Multi-Slice, Main10 (10-bit 4:2:0). | **IP All-Intra hoàn chỉnh cho FPGA** (0 đệm khung DDR, chạy đa nhân Tile). |
| **`Gen 3`** | **Inter Low-Delay P & Rate Control:** DPB / RPS, P-slice, IME + FME 1/4-pel, Motion Compensation (MC), Merge / AMVP (`2Nx2N / 2NxN / Nx2N`), Rate Control (`CBR / VBR / HRD + delta_qp`). | **Full Low-Latency Video Codec IP** cho camera, drone, truyền dẫn thời gian thực. |
| **`Gen 4`** | **Full Codec / Random Access & Pro-Video:** B-slice (Hierarchical GOP), Lookahead / Scene-Cut, Intra Refresh (GDR), VUI / HDR SEI, tùy chọn `4:2:2 / 4:4:4`. | **Full Production HEVC Codec IP** đầy đủ chức năng thương mại. |

---

## 3. Yêu cầu Phi chức năng (Non-Functional Requirements — `NFR`)

### `NFR-01` — Tuân thủ chuẩn & Độ tin cậy
- Mọi bitstream sinh bởi `--mode=turbo` phải giải mã bằng HM 20.0 `TAppDecoderStatic` khớp **100% từng byte** với ảnh tái tạo `rec.yuv`.
- `--mode=exact` phải duy trì độ khớp **100% từng byte** với HM 20.0 trên cả bitstream lẫn ảnh tái tạo.
- Toàn bộ đường chạy phải sạch hoàn toàn lỗi bộ nhớ và hành vi không xác định (`0` lỗi ASan/UBSan/leak) trên toàn dải `QP ∈ [0..51]`.

### `NFR-02` — Hiệu quả nén (BD-rate)
**Mốc đối chiếu ngoài cố định** trên tập dữ liệu chuẩn (4 clip tự nhiên 720p/1080p `quick_9f` & chuỗi Screen Content Class F `BasketballDrillText`, QP `{22, 27, 32, 37}`, All-Intra 1T Release):
- `HM 20.0` / `edabk-hevc exact`: **`0.00%`**
- `x265-slow` (`--tune psnr`, `aq-mode=0`): **`+8.30%`** BD-Y (`+8.84%` BD-YUV)
- `x265-medium` (`--tune psnr`, `aq-mode=0`): **`+13.26%`** BD-Y (`+13.03%` BD-YUV)
- `x265-ultrafast` (`--tune psnr`, `aq-mode=0`): **`+35.25%`** BD-Y (`+32.90%` BD-YUV)

**Ngưỡng BD-rate mục tiêu của `--mode=turbo` theo thế hệ:**

| Thế hệ | Ngưỡng BD-Y (tập tự nhiên) | Ngưỡng BD-Y (Screen Content Class F) | Vị thế đối chiếu |
|---|---:|---:|---|
| **`Gen 1`** *(All-Intra Golden Model)* | **`≤ +6.5% .. +7.0%`** vs HM 20.0 | **`≤ +7.5%`** vs HM 20.0 | Vượt rõ `x265-slow`, `x265-medium` và GPU All-Intra. |
| **`Gen 2`** *(All-Intra Streaming + 2–4 Tiles)* | **`≤ +8.0% .. +8.5%`** vs HM 20.0 | **`≤ +9.0%`** vs HM 20.0 | Ngang/vượt `x265-slow`; vượt GPU All-Intra (`~+10%..+25%`) và IP thương mại. |
| **`Gen 3`** *(Inter LDP + Rate Control)* | Ngang/vượt `x265-medium/slow` LDP | Ngang/vượt `x265-medium/slow` LDP | Vượt GPU `NVENC` Low-Latency trong cùng cấu hình. |
| **`Gen 4`** *(Inter RA / Full Codec)* | Ngang/vượt `x265-slow` RA | Ngang/vượt `x265-slow` RA | Vượt GPU `NVENC` & IP thương mại trong cùng cấu hình. |

### `NFR-03` — Thông lượng, Độ trễ, Công suất & Bộ nhớ

| Hạng mục | Nền tảng / Cấu hình | Mục tiêu cần đạt | Đối chiếu |
|---|---|---|---|
| **Tốc độ & RAM Golden Model CPU** | `Gen 1`, C++ scalar 1T (không SIMD) | Nhanh **`6× – 12×`** `exact`; RAM đỉnh thấp hơn `libx265` (`~48–50 MiB` 720p, `~99–105 MiB` 1080p) | Tiệm cận `x265-slow` 1T dù không dùng AVX2. |
| **Thông lượng FPGA All-Intra** | ZCU104 (`230K LUT`, `1,728 DSP`, `312 BRAM`; khai thác `≤ 70–75%`, trừ `10–15%` lệch tải Tile) | **Hybrid (`250 MHz`, 2–4 Tiles):** `4K @ 60–120 FPS`<br>**Full RTL (`300 MHz`, 2–4 Tiles):** **`4K @ 120–200 FPS`**<br>**UltraScale+ lớn:** **`4K @ 240–400 FPS`** | **2× – 3.3×** (ZCU104) và **4× – 6×** (UltraScale+ lớn) so với IP soft-FPGA 4K60 thương mại. |
| **Thông lượng FPGA Full Inter** | `Gen 3–4` (có Search Window Cache) | **ZCU104 (1–2 nhân Tile):** `4K @ 60–120 FPS`<br>**UltraScale+ lớn:** `4K120+` | Đạt chuẩn xử lý thời gian thực 4K đầy đủ Inter P/B. |
| **Độ trễ & Công suất** | ZCU104 (1-pass CTU streaming) | Độ trễ đầu-cuối **`< 1 ms`**; công suất **`~10–15 W`** | Vượt trội GPU rời (`15–30 ms`, `150–300 W`) về Latency (`15–30×`) và `FPS/Watt`. |

### `NFR-04` — Khả năng bảo trì & Tái lập
- Lõi mã hóa không phụ thuộc thư viện ngoài; bảng hằng số tra cứu (`ROM`) phải là `constexpr` (0 cấp phát động, 0 khóa đồng bộ, an toàn đa luồng).
- Mọi phép đo tốc độ/RAM phải chạy trên bản build Release sạch (`EDABK_ENABLE_BENCH_COUNTERS=OFF`); chỉ số tải phần cứng (`TU/CTU`, `RDOQ/CTU`, `CABAC_est/CTU`, `estBit/CTU`) đo trên bản build tách riêng (`ON`).
- Kho mã nguồn và tài liệu không chứa đường dẫn máy cục bộ hay tệp tạm.

---

## 4. Ràng buộc Kiến trúc & Phần cứng (Hardware & Architectural Constraints — `HW`)

### `HW-01` — Ràng buộc mã nguồn Golden Model (`--mode=turbo`)
Đường nóng xử lý CTU của `--mode=turbo` phải thỏa mãn đồng thời **5 ràng buộc cứng**:
1. **0 Heap Allocation:** Không `new`, `malloc`, hay cấp phát `std::vector` động trong vòng lặp CTU/CU/TU/Filter/CABAC; toàn bộ vùng đệm là mảng tĩnh cận cứng theo CTU `64×64` và Line Buffer.
2. **0 Đệ quy:** Cây CU và RQT chạy vòng lặp phẳng dùng stack mảng tĩnh `kMaxCuDepth = 4`.
3. **0 Dấu phẩy động (`float` / `double` / `std::pow` / `std::sqrt`):** Toàn bộ tính toán chi phí R-D, lượng tử hóa, ước lượng tốc độ bit và SAO dùng số học nguyên fixed-point và bảng tra `constexpr`.
4. **0 Phụ thuộc CABAC trong vòng RDO:** `CABAC_est/CTU = 0` và `CABAC_estBit/CTU = 0` trong pha quyết định CU/TU/Quant; CABAC chỉ chạy **1 lần duy nhất** khi xuất bitstream của CTU.
5. **0 Phụ thuộc liên CTU ở tiền phân tích:** Tiền phân tích ảnh gốc chỉ sử dụng pixel ảnh gốc nội bộ CTU hiện tại, không phụ thuộc CTU trái để bảo toàn khả năng chạy song song Tiles và streaming.

### `HW-02` — Ràng buộc độ rộng bit dữ liệu (`B ∈ {8, 10}`)
- **Sample (`orig`, `pred`, `reco`):** `[0, 2^B - 1]` (với `B = 8`: `[0, 255]` → `ap_uint<8>`).
- **Sai phân residual:** `[-(2^B - 1), 2^B - 1]` (với `B = 8`: `[-255, 255]` → `int16_t` / `ap_int<9>`).
- **Hệ số trung gian Forward Transform:** `int32_t` (chống tràn cho cả Main 8-bit và Main10 10-bit).
- **Hệ số sau lượng tử hóa (`maxLog2TrDynamicRange = 15`):** `[-32768, 32767]` (`int16_t` cho cả Main và Main10).
- Các bất biến dải bit phải được kiểm tra thường xuyên bằng `assert` trong cấu hình Debug.

### `HW-03` — Ràng buộc đường ống & tài nguyên FPGA
- **Luồng dữ liệu 1-pass CTU Streaming:** Tầng lọc vòng lặp phải xử lý lệch pha biên `DBF(-4, -4)` và `SAO(-5, -5)` qua Line Buffer (BRAM/URAM) nhằm loại bỏ hoàn toàn băng thông đọc/ghi khung ảnh tái tạo qua DDR ở chế độ All-Intra.
- **Ngân sách chu kỳ mỗi CTU:** Để đạt ngưỡng `≤ 2,500 chu kỳ/CTU` ở pha phần cứng All-Intra, thiết kế phải đáp ứng ít nhất một trong hai điều kiện: giới hạn `max TU/CTU ≤ 600–1,000` (cắt `TransformSkip` / siết `4×4 NxN`) hoặc bố trí `2–4` lane Transform-Quant song song.
- **Kiểm soát 4 nút thắt vật lý trọng yếu:**
  1. *Vòng phản hồi tái tạo Intra (`4×4 SIZE_NxN`):* Hạn chế độ dài vòng lặp phụ thuộc pixel trái/trên; cho phép dùng pixel gốc ở tầng RMD khi ánh xạ phần cứng.
  2. *Áp lực cổng BRAM (`ARRAY_PARTITION`):* Thu hẹp kiểu lưu trữ bộ đệm CTU theo đúng độ rộng bit `HW-02`; ưu tiên URAM cho Line Buffer và Search Window Cache (Inter).
  3. *Đóng timing CABAC (`250–300 MHz`, `II = 1`):* Ưu tiên viết **RTL tay (SystemVerilog)** cho khối CABAC để tránh giới hạn vòng renormalization của HLS thuần.
  4. *Băng thông DDR4 ở chế độ Inter (`Gen 3–4`):* Bắt buộc có Search Window Cache trên URAM/BRAM tái sử dụng dữ liệu vùng tìm kiếm giữa các CTU liền kề.

---

## 5. Yêu cầu Kiểm chứng & Tiêu chí Nghiệm thu (Verification & Acceptance Criteria — `VER`)

### `VER-01` — Cổng kiểm chứng phần mềm (Software Verification Gates)
Mọi thay đổi gộp vào nhánh chính (`main`) phải vượt qua đủ **5 cổng**:
1. **Hồi quy Build & CLI:** Release `ctest` (`ModelTests` + `CliIoRegression`) đạt **100% PASS**.
2. **An toàn bộ nhớ & Số học:** Debug **ASan/UBSan** (`halt_on_error=1:detect_leaks=1`) đạt **100% PASS**, bao gồm kiểm thử biên `QP = 0` và `QP = 51`.
3. **Bảo toàn `--mode=exact`:** Vượt qua toàn bộ bộ đối chiếu HM 20.0 (`verify_standalone_all_intra.py` `6/6` và `verify_hm_matrix.py` `218/218`).
4. **Tuân thủ chuẩn `--mode=turbo`:** 100% ca benchmark (`quick_9f` + `screen_content_9f` × 4 QP) giải mã bằng **HM 20.0 `TAppDecoderStatic`** khớp **100% từng byte `rec.yuv`**. Khi đóng mỗi thế hệ sản phẩm (`Gen 1..4`), bắt buộc chạy thêm lượt xác nhận trên toàn bộ tập **`full_90f`** (90 frame/clip).
5. **Đo đạc minh bạch:** Báo cáo đủ chỉ số `FPS`, `RAM`, `BD-Y`, `BD-YUV`, `avg/max TU/CTU`, `RDOQ/CTU`, `CABAC_est/CTU`, `estBit/CTU` (kèm đối chứng `x265` / GPU cùng cấu hình khi có thiết bị) và lưu kết quả trong thư mục báo cáo (`docs/reports/`).

### `VER-02` — Cổng chuyển đổi sang Phần cứng (Hardware Freeze & Cosimulation Gate)
Chỉ được phép khởi tạo thiết kế **RTL / Hybrid** cho một thế hệ khi đã hoàn tất đủ **3 điều kiện**:
1. **Đóng băng Golden Model C++:** Cố định thuật toán, định dạng dữ liệu và đạt trọn bộ cổng `VER-01` trên tập `full_90f`.
2. **Khóa đặc tả giao diện phần cứng (`ARM–PL / DDR`):** Mô tả đầy đủ bản đồ thanh ghi điều khiển, định dạng descriptor mặt phẳng Y/Cb/Cr, quy tắc stride/alignment, vòng đời phiên và cơ chế xử lý lỗi/thử lại frame.
3. **Kiểm chứng đồng mô phỏng mức khối (Block-Level Cosimulation):** Xuất bộ golden test vector trực tiếp từ Golden Model C++ theo từng tầng (`PreAnalysis → RMD → Intra/Inter → TQ → DBF → SAO → CABAC`) và xác minh bit-exact trên môi trường mô phỏng RTL (Verilator / Vivado) kết hợp giải mã `TAppDecoderStatic`.
