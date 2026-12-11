# Đặc tả Tổng thể Dự án — `edabk-hevc`

## 1. Tầm nhìn & Định vị Sản phẩm

Xây dựng bộ mã hóa video **HEVC / H.265 (ISO/IEC 23008-2)** độc lập bằng C++17 làm **Golden Model** cho triển khai phần cứng **FPGA (RTL / Hybrid)**, tiến hóa theo lộ trình từ lõi **All-Intra** đến **Full Video Codec IP** có đầy đủ các chế độ và chức năng thương mại (`All-Intra → Inter LDP → Inter RA + Rate Control + Main10 + Tiles/WPP + Multi-Slice + VUI/HDR`).

Ba trụ cột định vị của dự án:
1. **Nhẹ & Độc lập:** Codebase gọn, 0 phụ thuộc thư viện ngoài ở lõi mã hóa, mức chiếm dụng RAM thấp hơn rõ rệt so với `libx265`.
2. **Chính xác & Nén tốt:** Tuân thủ chuẩn bitstream HEVC 100% (giải mã khớp từng byte với HM 20.0 `TAppDecoderStatic`); đạt hiệu quả nén (bitrate thấp hơn ở cùng PSNR) **vượt IP FPGA thương mại và GPU chuyên dụng** khi đối chiếu trong cùng chế độ/cấu hình, đồng thời bám ngang hoặc vượt `x265-slow`.
3. **Tối ưu phần cứng tối đa:** Thiết kế ngay từ tầng thuật toán C++ theo kiến trúc dòng dữ liệu FPGA (ZCU104 / UltraScale+), hướng tới thông lượng **nhanh gấp 2–3.3× trên ZCU104 (Full RTL, `4K @ 120–200 FPS`) và 4–6× trên FPGA UltraScale+ lớn** so với IP soft-FPGA HEVC 4K60 thương mại, cùng độ trễ siêu thấp (`< 1 ms`) và hiệu suất năng lượng (`FPS/Watt`) vượt trội GPU rời.

---

## 2. Hợp đồng Hai Chế độ (Dual-Mode Contract)

| Chế độ | Vai trò | Yêu cầu bắt buộc |
|---|---|---|
| **`--mode=exact`** *(mặc định)* | Chuẩn tham chiếu nội bộ & bảo chứng `CommonLib` | **Bit-exact 100%** với HM 20.0 (`ecca89f`) trên cả `str.bin` và `rec.yuv`; giữ làm mốc BD-rate **`0.00%`**. Mọi thay đổi phục vụ `turbo` không được làm sai lệch 1 byte của `exact`. |
| **`--mode=turbo`** | **Golden Model thuật toán cho FPGA (HLS / RTL)** | Bitstream hợp lệ 100% chuẩn HEVC (`TAppDecoderStatic` khớp từng byte `rec.yuv`); tuân thủ toàn bộ quy chuẩn phần cứng tại Mục 4; dùng chung thước đo A/B định lượng trước khi đóng băng xuống RTL/HLS. |

**Nguyên tắc phát triển đa thế hệ:** Mọi tính năng mới qua các thế hệ (kể cả Inter P/B, Main10, Rate Control) đều phải có mốc đối chứng `--mode=exact` / HM 20.0 khóa chuẩn bitstream, sau đó tối ưu sang `--mode=turbo` bằng đo A/B minh bạch.

---

## 3. Kiến trúc Tiến hóa 4 Thế hệ (`Gen 1 → Gen 4`)

| Thế hệ | Giai đoạn / Milestone | Phạm vi chức năng | Đích hoàn thành cốt lõi |
|---|---|---|---|
| **Gen 1** | **M1 (`#1–#13`)** | **HEVC All-Intra Main 8-bit 4:2:0** | Chốt Golden Model mức thuật toán (`0 heap, 0 đệ quy, 0 float, 0 CABAC-RDO`). |
| **Gen 2** | **M2 (`#14, #6, #5, #4`)** | **+ 1-pass CTU Streaming** (`Intra → DBF(-4,-4) → SAO(-5,-5) → CABAC`), **Tiles / WPP / Multi-Slice**, table-driven CLI, **Main10 (10-bit 4:2:0)** | Bản phát hành **IP All-Intra hoàn chỉnh cho FPGA** (0 đệm ảnh DDR, đa nhân Tile). |
| **Gen 3** | **M3 (`#7` + Inter LDP)** | **+ Inter P-slice (Low-Delay P)**: DPB / RPS, IME + FME 1/4-pel, MC, Merge / AMVP (`2Nx2N / 2NxN / Nx2N`), Rate Control (`CBR / VBR / HRD + delta_qp`), Search Window Cache (URAM/BRAM) | **Full Low-Latency Video Codec IP** cho camera, drone, truyền hình thời gian thực. |
| **Gen 4** | **M4 (Pro / Full)** | **+ B-slice (Hierarchical GOP / Random Access)**, Lookahead / Scene-Cut, Intra Refresh (GDR), VUI / HDR SEI, tùy chọn `4:2:2 / 4:4:4` | **Full Production HEVC Codec IP** đầy đủ 100% tính năng thương mại. |

---

## 4. Tiêu chuẩn Kỹ thuật Bắt buộc cho `--mode=turbo` (Hardware-Ready Rules)

Mọi mã nguồn nằm trong đường nóng xử lý CTU của `--mode=turbo` phải đáp ứng **6 ràng buộc cứng**:

1. **0 Heap Allocation:** Không `new`, `malloc`, hay cấp phát `std::vector` động trong vòng lặp CTU/CU/TU/Filter/CABAC; dùng mảng tĩnh cố định kích thước theo CTU `64×64` và Line Buffer.
2. **0 Đệ quy:** Cây CU và RQT phẳng hoàn toàn, stack tĩnh cận cứng `kMaxCuDepth = 4`.
3. **0 Dấu phẩy động (`float` / `double` / `std::pow` / `std::sqrt`):** 100% số học nguyên fixed-point 64-bit / 32-bit và bảng tra `constexpr` ROM.
4. **0 Phụ thuộc CABAC trong vòng RDO:** `CABAC_est/CTU = 0` và `CABAC_estBit/CTU = 0` trong các pha chọn mode/CU/TU/Quant; CABAC chỉ chạy **1 lần duy nhất** khi ghi bitstream đầu ra của CTU.
5. **0 Phụ thuộc liên CTU ở tầng tiền phân tích:** Tiền phân tích ảnh gốc (Min & Cheung 2015) chỉ đọc pixel ảnh gốc nội bộ CTU hiện tại — không tạo phụ thuộc vào CTU trái để giữ trọn khả năng chạy song song Tiles và 1-pass streaming.
6. **Bất biến dải bit phần cứng (Bit-width Invariants):**
   - Khái quát hóa theo độ sâu bit `B ∈ {8, 10}` (Gen 1 `8-bit` và Gen 2 `Main10 10-bit`):
     - Sample (`orig`, `pred`, `reco`): `[0, 2^B - 1]` (cụ thể 8-bit là `[0, 255]` → `ap_uint<8>`)
     - Sai phân residual: `[-(2^B - 1), 2^B - 1]` (cụ thể 8-bit là `[-255, 255]` → `int16_t` / `ap_int<9>`)
   - Hệ số trung gian Forward Transform: `int32_t` (bảo đảm không tràn biên độ cho cả Main và Main10)
   - Hệ số sau lượng tử hóa (Quantized Level, `maxLog2TrDynamicRange = 15`): `[-32768, 32767]` (`int16_t` cho cả Main và Main10)
   - Kiểm tra liên tục bằng `assert` trong cấu hình Debug ASan/UBSan.

---

## 5. Mục tiêu Định lượng & Đối chiếu Công bằng (KPIs)

### A. Mốc tham chiếu nền đã đo (`quick_9f` & `BasketballDrillText` Class F, 1T Release, QP `{22, 27, 32, 37}`)
- **`edabk-hevc exact` (HM 20.0):** BD-Y `0.00%` | 720p `0.43–0.49 FPS` | 1080p `0.19–0.24 FPS` | `avg TU/CTU = 7,295–7,728` | `max TU/CTU = 8,548–9,037`.
- **`x265-slow` (1T, `--tune psnr`, `aq-mode=0`):** BD-Y **`+8.30%`** (YUV `+8.84%`) | 720p `3.16–3.64 FPS` | 1080p `1.21–1.81 FPS` | RAM `87–126 MiB`.
- **`x265-medium` (1T, `--tune psnr`, `aq-mode=0`):** BD-Y **`+13.26%`** (YUV `+13.03%`) | 720p `4.64–4.97 FPS` | 1080p `1.80–2.43 FPS` | RAM `87–126 MiB`.
- **`x265-ultrafast` (1T, `--tune psnr`, `aq-mode=0`):** BD-Y **`+35.25%`** (YUV `+32.90%`).

### B. Ngân sách BD-rate & Tải phần cứng qua từng chặng (`All-Intra`)

| Chặng | BD-Y (`quick_9f` vs `exact`) | BD-Y (`Class F`) | Yêu cầu tải phần cứng | Tốc độ CPU 1T (C++ scalar) |
|---|---:|---:|---|---|
| **Hết `#11`** *(Đã đạt)* | **`+2.96%`** | **`+3.59%`** | `avg TU/CTU = 792–1,604`, `max TU/CTU ≈ 2,030` | `2.4–3.6×` `exact` |
| **Hết `#12`** *(Đang làm)* | **`≤ +5.0%`** *(với `Fast-Int-RDOQ`; mốc lùi `DZQ+SDH`: `+7.92%`)* | **`≤ +5.5%`** | `0 float`, `CABAC_estBit = 0`, `RDOQ_HM = 0` | `3.05–4.02×` (`DZQ`) |
| **Hết M1 (`#13`)** | **`≤ +6.5% .. +7.0%`** *(vượt rõ `x265-slow` `+8.30%`)* | **`≤ +7.5%`** | `CABAC_est = 0` trong RDO, Fixed-point SAO | `6–12×` `exact` |
| **Hết M2 (`#14` + `#6` 2–4 Tiles)** | **`≤ +8.0% .. +8.5%`** *(ngang/vượt `x265-slow`)* | **`≤ +9.0%`** | **1-pass CTU streaming** (0 đệm khung DDR), đa nhân Tile độc lập | Mở khóa đa luồng & đa nhân |

> **Quy tắc chốt `Fast-Int-RDOQ` ở `#12` Nấc 2:** Chỉ giữ `Fast-Int-RDOQ` (1-pass theo CG 4×4 thuần số nguyên, 0 `float`, 0 `CABAC estBit`) nếu gỡ được **≥ `2.0%` BD-Y** so với mốc lùi `DZQ + SDH` (`+7.92%`, kéo tổng `#12` về **`≤ +5.0%`**) mà vẫn dùng chung bảng proxy rate với `#13`.

### C. Đối chiếu FPGA, Soft-FPGA IP & GPU Chuyên dụng (Tách bạch phạm vi)

| Trục so sánh | Đối thủ tham chiếu | Mục tiêu của `edabk-hevc` | Ghi chú & Ràng buộc vật lý |
|---|---|---|---|
| **Chất lượng nén (Bitrate thấp hơn ở cùng PSNR)** | GPU `NVENC / QSV / VCN` All-Intra (`~+10%..+25%`), IP FPGA thương mại, `x265-slow` (`+8.30%`) | Hết M1 `≤ +6.5%..+7.0%`; hết M2 (2–4 Tiles) **`≤ +8.0%..+8.5%`** | So trong **cùng chế độ** (All-Intra vs All-Intra ở Gen 1–2; LDP/RA vs LDP/RA ở Gen 3–4); đo đối chứng trực tiếp trên GPU khi có thiết bị. |
| **Thông lượng All-Intra trên ZCU104** *(230K LUT, 1,728 DSP, 312 BRAM; khai thác ≤ 70–75%, trừ 10–15% lệch tải Tile)* | IP soft-FPGA thương mại (`4K @ 30–60 FPS`) | **Hybrid (`250 MHz`, 2–4 Tiles):** `4K @ 60–120 FPS`<br>**Full RTL (`300 MHz`, 2–4 Tiles):** **`4K @ 120–200 FPS`** (**2× – 3.3× IP 4K60**)<br>**UltraScale+ lớn:** **`4K @ 240–400 FPS`** (**4× – 6×**) | Để chạm ngưỡng `≤ 2,500 chu kỳ/CTU` ở pha phần cứng, bắt buộc thực hiện ít nhất 1 trong 2 điều kiện: hạ `max TU/CTU ≤ 600–1,000` (cắt `TS` / siết `4×4 NxN`) hoặc chạy song song `2–4` lane Transform-Quant. |
| **Thông lượng Full Inter (Gen 3–4)** | IP Codec thương mại đầy đủ & `NVENC` | **ZCU104 (1–2 nhân Tile + Search Cache):** `4K @ 60–120 FPS`<br>**UltraScale+ lớn:** `4K120+` | Băng thông DDR4 tăng `3×–6×` so với All-Intra, bắt buộc có Search Window Cache trên URAM/BRAM. |
| **Độ trễ & Công suất vs GPU ASIC 4nm** | GPU rời (`NVENC` ASIC `>1.5 GHz`: `15–30 ms`, `150–300 W`) | Độ trễ **`< 1 ms`** (sub-frame streaming), công suất **`~10–15 W`** | FPGA soft-logic 16nm không cạnh tranh tốc độ đỉnh ASIC 4nm, nhưng thắng tuyệt đối về **Latency (`15–30×`)** và **`FPS/Watt`**. |

---

## 6. Trạng thái Thực thi, Cổng Chuyển Phần cứng & Rủi ro Trọng yếu

### A. Tiến độ các Issue theo lộ trình
- [x] **`#1`** ([Báo cáo #1](./reports/issue-01-regression-suite.md)): Bộ hồi quy `ctest` (`CliIoRegression`) & ma trận đối chiếu HM 20.0 (`218/218` + `6/6`).
- [x] **`#8`** ([Báo cáo #8](./reports/issue-08-benchmark-baseline.md)): Benchmark chuẩn `quick_9f` vs `libx265`, counter tải phần cứng (`EDABK_ENABLE_BENCH_COUNTERS`).
- [x] **`#2`** ([Báo cáo #2](./reports/issue-02-enclib-init-validation.md)): Kiểm tra cấu hình dùng chung `validateEncCfg` tại `EncLib::init` (Release).
- [x] **`#3`** ([Báo cáo #3](./reports/issue-03-constexpr-rom.md)): Chuyển bảng ROM (`g_aucConvertToBit`, `g_scanOrder`) sang `constexpr` (0 heap, 0 lock).
- [x] **`#11`** ([Nấc 1](./reports/issue-11-turbo-stage1.md) · [Nấc 2](./reports/issue-11-turbo-stage2.md)): `--mode=turbo` Pha 1 (vòng CTU/CU phẳng 0-heap, RQT=1, RMD Top-K, `all-zero CU`, Min & Cheung 2015 nội bộ CTU, tỉa `8×8` + bổ sung `screen_content_9f`).
- [ ] **`#12`** *(đang triển khai)*: Fixed-point 64-bit `RdCost` (`0 float`) + Quant số nguyên (`DZQ + SDH` với `RDOQ_HM = 0`, `CABAC_estBit = 0`) và đánh giá A/B **`Fast-Int-RDOQ`** 1-pass CG 4×4 dùng chung bảng proxy rate với `#13` để kéo BD-Y về `≤ +5.0%`.
- [ ] **`#13`**: Tách hoàn toàn CABAC khỏi vòng RDO (`TurboRateEst` số nguyên thuần) + Fixed-point SAO (**chốt Golden Model Gen 1**).
- [ ] **`#14` → `#6` → `#5` → `#4`** (`M2 / Gen 2`): 1-pass CTU Streaming → Tiles/WPP/Multi-Slice → table-driven CLI → Main10 10-bit.
- [ ] **`#7` + Inter LDP / RA / Rate Control** (`M3 / M4`) và triển khai **RTL / Hybrid trên FPGA**.

### B. Cổng Chuyển sang Phần cứng (C++ → RTL / Hybrid Hardware Freeze Gate)
Chỉ được phép khởi tạo thiết kế **RTL / Hybrid** cho một thế hệ sau khi đáp ứng đủ **3 điều kiện khóa**:
1. **Golden Model C++ đã đóng băng** toàn bộ thuật toán & định dạng dữ liệu cố định (từ `#14` + `#6` trở đi đối với All-Intra).
2. **Hợp đồng giao diện phần cứng (`ARM–PL / DDR`) đã được khóa** rõ thanh ghi điều khiển, định dạng descriptor, stride, trạng thái phiên và cơ chế thử lại khi lỗi.
3. **Xuất đầy đủ vector kiểm chứng mức khối (block-level golden dump)** trực tiếp từ Golden Model C++ theo từng tầng pipeline (`PreAnalysis → RMD → Intra/TQ → DBF → SAO → CABAC`) để cosimulation bit-exact (Verilator / Vivado + `TAppDecoderStatic`).

### C. Bốn rủi ro phần cứng trọng yếu cần kiểm soát từ Golden Model
1. **Vòng phản hồi tái tạo Intra (`4×4 SIZE_NxN`):** Phụ thuộc pixel tái tạo khối trái/trên gây độ trễ vòng lặp; cần kiểm soát chặt số khối `4×4` và có phương án dùng pixel gốc cho RMD ở phần cứng.
2. **Áp lực BRAM khi `ARRAY_PARTITION`:** ZCU104 chỉ có 312 BRAM; cần giữ buffer CTU gọn theo đúng bit-width và dùng URAM cho Line Buffer / Search Window.
3. **Đóng timing CABAC ở `250–300 MHz`:** Vòng renormalization nối tiếp khó đạt `II=1` ở HLS thuần; xác định ưu tiên viết **RTL tay (SystemVerilog)** cho khối CABAC.
4. **Độ trễ biến thiên & biên streaming `(-4,-4)` DBF / `(-5,-5)` SAO:** Phải mô hình hóa và kiểm chứng 1-pass streaming bit-exact ngay trên C++ ở `#14` trước khi ánh xạ xuống RTL/HLS.

---

## 7. Cổng Nghiệm thu Bắt buộc (Definition of Done)

Mỗi Issue hoặc Milestone chỉ được đóng và merge vào `main` khi đạt đủ **6 cổng**:
1. **Build & CLI Regression:** Release `ctest` (`ModelTests` + `CliIoRegression`) **PASS 100%**.
2. **Memory & UB Hygiene:** Debug **ASan/UBSan** (`halt_on_error=1:detect_leaks=1`) **PASS 100%** (bao gồm kiểm biên `QP 0` và `QP 51`).
3. **Exact Parity Gate:** `--mode=exact` qua nguyên `verify_standalone_all_intra.py` (`6/6`) và `verify_hm_matrix.py` (`218/218`).
4. **Turbo Compliance Gate:** 100% ca benchmark (`quick_9f` + `screen_content_9f` × 4 QP = 20 ca) giải mã qua **HM 20.0 `TAppDecoderStatic`** khớp **100% từng byte `rec.yuv`**; riêng khi đóng Milestone (M1, M2, ...) phải chạy xác nhận bổ sung trên tập **`full_90f`** (90 frame/clip).
5. **Clean Metrics & Fair Benchmark:** Đo tốc độ/RAM trên Release sạch (`EDABK_ENABLE_BENCH_COUNTERS=OFF`), đo tải phần cứng trên build tách riêng (`ON`), báo cáo đủ `FPS`, `RAM`, `BD-Y`, `BD-YUV`, `avg/max TU/CTU`, `RDOQ/CTU`, `CABAC_est/CTU`, `estBit/CTU` (kèm đối chứng `x265` / GPU cùng cấu hình khi có phần cứng).
6. **Repo Hygiene:** Không chứa đường dẫn máy cục bộ hay dấu vết tệp tạm; cập nhật báo cáo tổng kết tại `docs/reports/issue-XX-*.md`.
