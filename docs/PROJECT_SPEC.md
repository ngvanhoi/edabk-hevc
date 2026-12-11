# Đặc tả Hệ thống — `edabk-hevc`

## 1. Mô tả Tổng quan & Phạm vi Hệ thống (Overview & Scope)

### 1.1 Mô tả hệ thống
`edabk-hevc` là bộ mã hóa video chuẩn **HEVC / H.265 (ISO/IEC 23008-2)** phát triển độc lập bằng C++17, đóng vai trò **Golden Model** cho triển khai phần cứng **FPGA (RTL / Hybrid)**. Hệ thống tiến hóa có phân lớp từ lõi **All-Intra** đến **Full Video Codec IP** đầy đủ các chế độ và chức năng thương mại.

### 1.2 Mục tiêu thiết kế (Design Goals)

| Mã | Mục tiêu | Nội dung cốt lõi |
|---|---|---|
| **`DG-01`** | Nhẹ & Độc lập | Codebase gọn sạch, không phụ thuộc thư viện ngoài ở lõi mã hóa; chiếm dụng RAM thấp hơn rõ rệt so với `libx265`. |
| **`DG-02`** | Đúng chuẩn tuyệt đối | Bitstream đầu ra tuân thủ 100% chuẩn HEVC, giải mã khớp từng byte với HM 20.0 (`TAppDecoderStatic`). |
| **`DG-03`** | Hiệu quả nén vượt trội | Đạt bitrate thấp hơn (ở cùng PSNR) so với IP FPGA thương mại và GPU chuyên dụng trong cùng chế độ/cấu hình; đạt mức ngang hoặc vượt `x265-slow`. |
| **`DG-04`** | Tối ưu phần cứng FPGA | Thiết kế đường dữ liệu sẵn sàng cho FPGA (ZCU104 / UltraScale+) nhằm vượt trội tốc độ IP soft-FPGA 4K60 thương mại, độ trễ `< 1 ms` và `FPS/Watt` vượt xa GPU rời. |

### 1.3 Phạm vi & Ranh giới Đối chiếu (Scope & Boundaries)

| Trục ranh giới | Quy tắc áp dụng |
|---|---|
| **Tiến hóa đa thế hệ** | Chia thành 4 thế hệ kế thừa trực tiếp (`Gen 1 → Gen 4`); phần cứng mỗi thế hệ chỉ khởi tạo sau khi Golden Model C++ của thế hệ đó đã đóng băng. |
| **Đối chiếu hiệu quả nén** | Luôn so trong **cùng chế độ mã hóa** (All-Intra vs All-Intra ở `Gen 1–2`; Inter LDP/RA vs Inter LDP/RA ở `Gen 3–4`). |
| **Đối chiếu phần cứng** | Tách bạch **IP soft-FPGA** cùng phân khúc chip và **GPU ASIC 4nm** (`NVENC / QSV / VCN`). FPGA soft-logic 16nm không cạnh tranh tốc độ đỉnh ASIC 4nm trên đơn chip, nhưng vượt trội về **hiệu quả nén (cùng chế độ)**, **độ trễ đầu-cuối** và **`FPS/Watt`**. |

---

## 2. Yêu cầu Chức năng (Functional Requirements — `FR`)

### `FR-01` — Hợp đồng hai chế độ vận hành

| Chế độ CLI | Vai trò | Yêu cầu bắt buộc |
|---|---|---|
| **`--mode=exact`** *(mặc định)* | Chuẩn tham chiếu nội bộ & bảo chứng `CommonLib` | Bit-exact 100% với HM 20.0 (`ecca89f`) trên cả `str.bin` và `rec.yuv`; làm mốc BD-rate **`0.00%`**. Mọi tối ưu của `fast` không được làm sai lệch 1 byte của `exact`. |
| **`--mode=fast`** | Golden Model cho FPGA (HLS / RTL) | Sinh bitstream HEVC hợp lệ 100% (`TAppDecoderStatic` khớp từng byte `rec.yuv`); tuân thủ toàn bộ ràng buộc phần cứng tại Mục 4. |

> Mọi tính năng mới qua các thế hệ đều phải có mốc đối chứng `--mode=exact` / HM 20.0 để khóa chuẩn bitstream trước khi tối ưu sang `--mode=fast`.

### `FR-02` — Giao diện Đầu vào / Đầu ra & Cấu hình

| Hạng mục | Đặc tả yêu cầu |
|---|---|
| **Đầu vào** | Chuỗi ảnh YUV raw planar (`4:2:0` ở `Gen 1–3`, mở rộng tùy chọn `4:2:2 / 4:4:4` ở `Gen 4`). |
| **Đầu ra** | Bitstream HEVC chuẩn Annex-B (`VPS / SPS / PPS / Slice / NAL`) và ảnh tái tạo `rec.yuv` (tùy chọn). |
| **Cấu hình & Kiểm tra** | Hỗ trợ tệp cấu hình (`.cfg`) và cờ CLI; có hàm kiểm tra tham số dùng chung ở API lõi (`EncLib::init`) chạy trên cả bản Release và Debug. |

### `FR-03` — Năng lực mã hóa theo 4 thế hệ sản phẩm

| Thế hệ | Phạm vi chức năng HEVC (ISO/IEC 23008-2) | Đích sản phẩm |
|---|---|---|
| **`Gen 1`** | **Core All-Intra Main (8-bit, 4:2:0):** Đủ 35 chế độ Intra, cây CU Quadtree (`64×64..8×8`), RQT, DCT/DST, Quant, Deblocking Filter (DBF), SAO, CABAC. | Golden Model mức thuật toán sạch phần cứng. |
| **`Gen 2`** | **Streaming, Đa nhân & 10-bit:** 1-pass CTU streaming (`Intra → DBF(-4,-4) → SAO(-5,-5) → CABAC`), Tiles, WPP, Multi-Slice, Main10 (10-bit 4:2:0). | **IP All-Intra hoàn chỉnh cho FPGA** (0 đệm khung DDR, đa nhân Tile). |
| **`Gen 3`** | **Inter Low-Delay P & Rate Control:** DPB / RPS, P-slice, IME + FME 1/4-pel, Motion Compensation (MC), Merge / AMVP (`2Nx2N / 2NxN / Nx2N`), Rate Control (`CBR / VBR / HRD + delta_qp`). | **Full Low-Latency Video Codec IP** cho camera, drone, truyền dẫn thời gian thực. |
| **`Gen 4`** | **Full Codec / Random Access & Pro-Video:** B-slice (Hierarchical GOP), Lookahead / Scene-Cut, Intra Refresh (GDR), VUI / HDR SEI, tùy chọn `4:2:2 / 4:4:4`. | **Full Production HEVC Codec IP** đầy đủ chức năng thương mại. |

---

## 3. Yêu cầu Phi chức năng (Non-Functional Requirements — `NFR`)

### `NFR-01` — Tuân thủ chuẩn & Độ tin cậy

| Mã | Yêu cầu | Tiêu chuẩn đạt |
|---|---|---|
| **`NFR-01.1`** | Tương thích giải mã `--mode=fast` | Giải mã bằng HM 20.0 `TAppDecoderStatic` khớp **100% từng byte** với `rec.yuv`. |
| **`NFR-01.2`** | Bảo toàn bit-exact `--mode=exact` | Khớp **100% từng byte** với HM 20.0 trên cả bitstream lẫn ảnh tái tạo. |
| **`NFR-01.3`** | An toàn bộ nhớ & số học | `0` lỗi bộ nhớ, rò rỉ hoặc tràn số (ASan/UBSan) trên toàn dải `QP ∈ [0..51]`. |

### `NFR-02` — Hiệu quả nén (BD-rate)

**Mốc tham chiếu ngoài cố định** (tập 4 clip tự nhiên 720p/1080p `quick_9f` & Screen Content Class F `BasketballDrillText`, QP `{22, 27, 32, 37}`, All-Intra 1T Release):

| Bộ mã hóa tham chiếu | Cấu hình đối chiếu | BD-Y (`quick_9f`) | BD-YUV (`quick_9f`) |
|---|---|---:|---:|
| `HM 20.0` / `edabk-hevc exact` | All-Intra Main 8-bit | `0.00%` | `0.00%` |
| `x265-slow` (1T) | `--tune psnr`, `aq-mode=0`, `keyint=1` | `+8.30%` | `+8.84%` |
| `x265-medium` (1T) | `--tune psnr`, `aq-mode=0`, `keyint=1` | `+13.26%` | `+13.03%` |
| `x265-ultrafast` (1T) | `--tune psnr`, `aq-mode=0`, `keyint=1` | `+35.25%` | `+32.90%` |

**Ngưỡng BD-rate mục tiêu của `--mode=fast` theo thế hệ:**

| Thế hệ | Ngưỡng BD-Y (tập tự nhiên) | Ngưỡng BD-Y (Screen Content Class F) | Vị thế đối chiếu |
|---|---:|---:|---|
| **`Gen 1`** *(All-Intra Golden Model)* | **`≤ +6.5% .. +7.0%`** vs HM 20.0 | **`≤ +7.5%`** vs HM 20.0 | Vượt rõ `x265-slow`, `x265-medium` và GPU All-Intra. |
| **`Gen 2`** *(All-Intra Streaming + 2–4 Tiles)* | **`≤ +8.0% .. +8.5%`** vs HM 20.0 | **`≤ +9.0%`** vs HM 20.0 | Ngang/vượt `x265-slow`; vượt GPU All-Intra (`~+10%..+25%`) và IP thương mại. |
| **`Gen 3`** *(Inter LDP + Rate Control)* | Ngang/vượt `x265-medium/slow` LDP | Ngang/vượt `x265-medium/slow` LDP | Vượt GPU `NVENC` Low-Latency trong cùng cấu hình. |
| **`Gen 4`** *(Inter RA / Full Codec)* | Ngang/vượt `x265-slow` RA | Ngang/vượt `x265-slow` RA | Vượt GPU `NVENC` & IP thương mại trong cùng cấu hình. |

### `NFR-03` — Thông lượng, Độ trễ, Công suất & Bộ nhớ

| Hạng mục | Nền tảng / Cấu hình | Mục tiêu cần đạt | Đối chiếu |
|---|---|---|---|
| **Tốc độ & RAM Golden Model CPU** | `Gen 1`, C++ scalar 1T thuần (không SIMD để ánh xạ 1-1 sang phần cứng) | Nhanh **`~3× – 4×`** `exact`; RAM đỉnh thấp hơn `libx265` (`~48–50 MiB` 720p, `~98–105 MiB` 1080p) | Gọn hơn `libx265` về RAM (`87–126 MiB`) và giữ mã scalar sạch cho HLS/RTL. |
| **Thông lượng FPGA All-Intra** | ZCU104 (`230K LUT`, `1,728 DSP`, `312 BRAM`; khai thác `≤ 70–75%`, trừ `10–15%` lệch tải Tile) | **Hybrid (`250 MHz`, 2–4 Tiles):** `4K @ 60–120 FPS`<br>**Full RTL (`300 MHz`, 2–4 Tiles):** **`4K @ 120–200 FPS`**<br>**UltraScale+ lớn:** **`4K @ 240–400 FPS`** | **2× – 3.3×** (ZCU104) và **4× – 6×** (UltraScale+ lớn) so với IP soft-FPGA 4K60 thương mại. |
| **Thông lượng FPGA Full Inter** | `Gen 3–4` (có Search Window Cache) | **ZCU104 (1–2 nhân Tile):** `4K @ 60–120 FPS`<br>**UltraScale+ lớn:** `4K120+` | Đạt chuẩn xử lý thời gian thực 4K đầy đủ Inter P/B. |
| **Độ trễ & Công suất** | ZCU104 (1-pass CTU streaming) | Độ trễ đầu-cuối **`< 1 ms`**; công suất **`~10–15 W`** | Vượt trội GPU rời (`15–30 ms`, `150–300 W`) về Latency (`15–30×`) và `FPS/Watt`. |

### `NFR-04` — Khả năng bảo trì & Tái lập

| Mã | Yêu cầu | Tiêu chuẩn đạt |
|---|---|---|
| **`NFR-04.1`** | Độc lập & An toàn đa luồng | `0` thư viện ngoài ở lõi mã hóa; toàn bộ bảng tra ROM là `constexpr` (0 heap, 0 lock). |
| **`NFR-04.2`** | Tách sạch phép đo hiệu năng | Thời gian/RAM đo trên Release sạch (`EDABK_ENABLE_BENCH_COUNTERS=OFF`); chỉ số tải phần cứng đo trên bản build tách riêng (`ON`). |
| **`NFR-04.3`** | Vệ sinh kho mã nguồn | Không chứa đường dẫn máy cục bộ hay dấu vết tệp tạm trong mã nguồn và tài liệu. |

---

## 4. Ràng buộc Kiến trúc & Phần cứng (Hardware & Architectural Constraints — `HW`)

### `HW-01` — Ràng buộc mã nguồn Golden Model (`--mode=fast`)

| Mã | Ràng buộc | Quy định cụ thể trong đường nóng xử lý CTU |
|---|---|---|
| **`HW-01.1`** | `0` Heap Allocation | Không `new`, `malloc`, hay cấp phát `std::vector` động; toàn bộ vùng đệm là mảng tĩnh cận cứng theo CTU `64×64` và Line Buffer. |
| **`HW-01.2`** | `0` Đệ quy | Cây CU và RQT chạy vòng lặp phẳng bằng stack mảng tĩnh `kMaxCuDepth = 4`. |
| **`HW-01.3`** | `0` Dấu phẩy động | Không `float`, `double`, `std::pow`, `std::sqrt`; dùng 100% số học nguyên fixed-point và bảng tra `constexpr`. |
| **`HW-01.4`** | `0` CABAC trong vòng RDO | `CABAC_est/CTU = 0` và `CABAC_estBit/CTU = 0` trong pha quyết định CU/TU/Quant/SAO; CABAC chỉ chạy **1 lần** khi xuất bitstream. |
| **`HW-01.5`** | `0` Phụ thuộc liên CTU ở tiền phân tích | Tiền phân tích ảnh gốc chỉ đọc pixel ảnh gốc nội bộ CTU hiện tại, không phụ thuộc CTU trái. |

### `HW-02` — Ràng buộc độ rộng bit dữ liệu (`B ∈ {8, 10}`)

| Dữ liệu | Phạm vi tổng quát (`B`-bit) | Giá trị 8-bit (`Main`) | Kiểu lưu trữ phần cứng |
|---|---|---|---|
| **Sample (`orig`, `pred`, `reco`)** | `[0, 2^B - 1]` | `[0, 255]` | `ap_uint<B>` (`ap_uint<8>`) |
| **Sai phân residual** | `[-(2^B - 1), 2^B - 1]` | `[-255, 255]` | `ap_int<B+1>` (`int16_t` / `ap_int<9>`) |
| **Hệ số trung gian Forward Transform** | Theo chuẩn HEVC | — | `int32_t` (chống tràn cho cả 8-bit & 10-bit) |
| **Hệ số sau lượng tử hóa (`maxLog2TrDynamicRange = 15`)** | `[-32768, 32767]` | `[-32768, 32767]` | `int16_t` (cả Main & Main10) |

> Mọi bất biến dải bit phải được kiểm tra bằng `assert` trong cấu hình Debug ASan/UBSan.

### `HW-03` — Ràng buộc đường ống & Kiểm soát nút thắt FPGA

| Thành phần / Nút thắt | Ràng buộc & Phương án xử lý kiến trúc |
|---|---|
| **1-pass CTU Streaming** | Xử lý lệch pha biên `DBF(-4, -4)` và `SAO(-5, -5)` qua Line Buffer (BRAM/URAM), loại bỏ đọc/ghi khung ảnh tái tạo qua DDR ở chế độ All-Intra. |
| **Ngân sách chu kỳ/CTU** | Để đạt `≤ 2,500 chu kỳ/CTU` ở pha phần cứng All-Intra, bắt buộc thỏa ít nhất một điều kiện: `max TU/CTU ≤ 600–1,000` (cắt `TransformSkip` / siết `4×4 NxN`) hoặc bố trí `2–4` lane Transform-Quant song song. |
| **Vòng phản hồi Intra (`4×4 SIZE_NxN`)** | Hạn chế độ dài vòng lặp phụ thuộc pixel tái tạo trái/trên; cho phép dùng pixel ảnh gốc cho tầng RMD khi ánh xạ phần cứng. |
| **Áp lực cổng BRAM (`ARRAY_PARTITION`)** | Thu hẹp kiểu lưu trữ bộ đệm CTU theo `HW-02`; ưu tiên URAM cho Line Buffer và Search Window Cache. |
| **Đóng timing CABAC (`250–300 MHz`, `II = 1`)** | Ưu tiên viết **RTL tay (SystemVerilog)** cho khối CABAC để vượt giới hạn vòng renormalization của HLS thuần. |
| **Băng thông DDR4 ở Inter (`Gen 3–4`)** | Bắt buộc có Search Window Cache trên URAM/BRAM tái sử dụng vùng tìm kiếm giữa các CTU liền kề. |

---

## 5. Yêu cầu Kiểm chứng & Tiêu chí Nghiệm thu (Verification & Acceptance Criteria — `VER`)

### `VER-01` — Cổng kiểm chứng phần mềm (Software Verification Gates)

| Mã cổng | Phạm vi kiểm chứng | Điều kiện đạt bắt buộc |
|---|---|---|
| **`VER-01.1`** | Hồi quy Build & CLI | Release `ctest` (`ModelTests` + `CliIoRegression`) đạt **100% PASS**. |
| **`VER-01.2`** | An toàn bộ nhớ & Số học | Debug **ASan/UBSan** (`halt_on_error=1:detect_leaks=1`) đạt **100% PASS**, gồm ca biên `QP = 0` và `QP = 51`. |
| **`VER-01.3`** | Bảo toàn `--mode=exact` | Vượt qua toàn bộ đối chiếu HM 20.0 (`verify_standalone_all_intra.py` `6/6` và `verify_hm_matrix.py` `218/218`). |
| **`VER-01.4`** | Tuân thủ chuẩn `--mode=fast` | 100% ca chuẩn (`quick_9f` + `screen_content_9f` × 4 QP) giải mã `TAppDecoderStatic` khớp **100% từng byte `rec.yuv`**; khi đóng mỗi thế hệ (`Gen 1..4`) bắt buộc xác nhận bổ sung trên tập **`full_90f`** (90 frame/clip). |
| **`VER-01.5`** | Đo đạc & Báo cáo minh bạch | Ghi đủ `FPS`, `RAM`, `BD-Y`, `BD-YUV`, `avg/max TU/CTU`, `RDOQ/CTU`, `CABAC_est/CTU`, `estBit/CTU` (kèm đối chứng `x265` / GPU cùng cấu hình khi có thiết bị) vào `docs/reports/`. |

### `VER-02` — Cổng chuyển đổi sang Phần cứng (Hardware Freeze & Cosimulation Gate)

| Mã cổng | Điều kiện khóa trước khi triển khai RTL / Hybrid | Yêu cầu nghiệm thu |
|---|---|---|
| **`VER-02.1`** | Đóng băng Golden Model C++ | Cố định thuật toán, định dạng dữ liệu và vượt qua trọn bộ `VER-01` trên tập `full_90f`. |
| **`VER-02.2`** | Khóa đặc tả giao diện `ARM–PL / DDR` | Hoàn thiện bản đồ thanh ghi điều khiển, định dạng descriptor Y/Cb/Cr, quy tắc stride/alignment, vòng đời phiên và xử lý lỗi/thử lại frame. |
| **`VER-02.3`** | Đồng mô phỏng mức khối (Block-Level Cosimulation) | Xuất bộ golden test vector từ Golden Model C++ theo từng tầng (`PreAnalysis → RMD → Intra/Inter → TQ → DBF → SAO → CABAC`) và xác minh bit-exact trên Verilator / Vivado + `TAppDecoderStatic`. |
