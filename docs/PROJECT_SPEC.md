# Đặc tả hệ thống `edabk-hevc`

## 1. Tổng quan và phạm vi

### 1.1 Mô tả hệ thống
`edabk-hevc` là bộ mã hóa video chuẩn HEVC/H.265 (ISO/IEC 23008-2) viết bằng C++17 độc lập, dùng làm Golden Model cho triển khai phần cứng FPGA (RTL hoặc Hybrid). Hệ thống phát triển theo từng thế hệ, từ lõi All-Intra lên bộ mã hóa đầy đủ tính năng (Inter P/B, điều khiển tốc độ bit, 10-bit, đa nhân).

### 1.2 Mục tiêu thiết kế

| Mã | Mục tiêu | Yêu cầu cụ thể |
|---|---|---|
| `DG-01` | Nhẹ và độc lập | Không phụ thuộc thư viện ngoài ở lõi mã hóa; dung lượng RAM đỉnh thấp hơn `libx265`. |
| `DG-02` | Đúng chuẩn HEVC | Bitstream đầu ra tuân thủ chuẩn HEVC, giải mã bằng HM 20.0 (`TAppDecoderStatic`) khớp từng byte với `rec.yuv`. |
| `DG-03` | Hiệu quả nén (BD-rate) | Đạt bitrate thấp hơn ở cùng PSNR so với các IP FPGA thương mại và bộ mã hóa GPU trong cùng chế độ, ngang hoặc tốt hơn `x265-slow`. |
| `DG-04` | Tối ưu cho FPGA | Đường dữ liệu hướng tới triển khai trên ZCU104 và UltraScale+, cho thông lượng cao hơn IP soft-FPGA 4K60 thương mại, độ trễ dưới 1 ms và hiệu suất `FPS/Watt` cao hơn GPU rời. |

### 1.3 Phạm vi và ranh giới đối chiếu

| Trục ranh giới | Quy tắc áp dụng |
|---|---|
| Tiến hóa theo thế hệ | Chia thành 4 thế hệ kế thừa (`Gen 1` đến `Gen 4`). Phần cứng của mỗi thế hệ chỉ bắt đầu sau khi Golden Model C++ của thế hệ đó đã đóng băng. |
| Đối chiếu hiệu quả nén | Luôn so trong cùng chế độ mã hóa: All-Intra với All-Intra ở `Gen 1` và `Gen 2`; Inter LDP/RA với Inter LDP/RA ở `Gen 3` và `Gen 4`. |
| Đối chiếu phần cứng | Tách riêng IP soft-FPGA cùng phân khúc chip và GPU ASIC 4nm (`NVENC`, `QSV`, `VCN`). FPGA soft-logic 16nm có tốc độ đỉnh đơn chip thấp hơn ASIC 4nm, nên tiêu chí cạnh tranh với GPU nằm ở hiệu quả nén (cùng chế độ), độ trễ đầu-cuối và `FPS/Watt`. |

## 2. Yêu cầu chức năng (`FR`)

### `FR-01`: Hợp đồng hai chế độ vận hành

| Chế độ CLI | Vai trò | Yêu cầu bắt buộc |
|---|---|---|
| `--mode=exact` (mặc định) | Chuẩn tham chiếu nội bộ và kiểm chứng `CommonLib` | Khớp từng byte với HM 20.0 (`ecca89f`) trên cả `str.bin` và `rec.yuv`; làm mốc BD-rate `0.00%`. Mọi tối ưu cho `fast` không được làm thay đổi 1 byte nào của `exact`. |
| `--mode=fast` | Golden Model cho FPGA (HLS hoặc RTL) | Sinh bitstream HEVC hợp lệ (`TAppDecoderStatic` khớp từng byte `rec.yuv`); tuân thủ đầy đủ ràng buộc phần cứng tại Mục 4. |

Mọi tính năng mới qua các thế hệ đều phải có mốc đối chứng `--mode=exact` với HM 20.0 để khóa chuẩn bitstream trước khi tối ưu sang `--mode=fast`.

### `FR-02`: Giao diện đầu vào, đầu ra và cấu hình

| Hạng mục | Yêu cầu |
|---|---|
| Đầu vào | Chuỗi ảnh YUV raw planar (`4:2:0` ở `Gen 1` đến `Gen 3`, mở rộng tùy chọn `4:2:2` và `4:4:4` ở `Gen 4`). |
| Đầu ra | Bitstream HEVC chuẩn Annex-B (`VPS`, `SPS`, `PPS`, `Slice`, `NAL`) và ảnh tái tạo `rec.yuv` (tùy chọn). |
| Cấu hình và kiểm tra | Hỗ trợ tệp `.cfg` và cờ CLI; hàm kiểm tra tham số dùng chung tại API lõi (`EncLib::init`) chạy trên cả bản Release và Debug. |

### `FR-03`: Năng lực mã hóa theo 4 thế hệ sản phẩm

| Thế hệ | Phạm vi chức năng HEVC (ISO/IEC 23008-2) | Đầu ra của thế hệ |
|---|---|---|
| `Gen 1` | Core All-Intra Main (8-bit, 4:2:0): 35 chế độ Intra, cây CU Quadtree (`64x64` đến `8x8`), RQT, DCT/DST, Quant, Deblocking Filter (DBF), SAO, CABAC. | Golden Model mức thuật toán thỏa ràng buộc phần cứng. |
| `Gen 2` | Streaming, đa nhân và 10-bit: 1-pass CTU streaming (`Intra -> DBF(-4,-4) -> SAO(-5,-5) -> CABAC`), Tiles, WPP, Multi-Slice, Main10 (10-bit 4:2:0). | IP All-Intra cho FPGA (không đệm khung DDR, hỗ trợ đa nhân Tile). |
| `Gen 3` | Inter Low-Delay P và Rate Control: DPB/RPS, P-slice, IME và FME 1/4-pel, Motion Compensation (MC), Merge/AMVP (`2Nx2N`, `2NxN`, `Nx2N`), Rate Control (`CBR`, `VBR`, `HRD` kèm `delta_qp`). | Video Codec IP độ trễ thấp cho camera, drone và truyền dẫn thời gian thực. |
| `Gen 4` | Full Codec / Random Access và Pro-Video: B-slice (Hierarchical GOP), Lookahead, Scene-Cut, Intra Refresh (GDR), VUI/HDR SEI, tùy chọn `4:2:2` và `4:4:4`. | HEVC Codec IP đầy đủ tính năng thương mại. |

## 3. Yêu cầu phi chức năng (`NFR`)

### `NFR-01`: Tuân thủ chuẩn và độ tin cậy

| Mã | Yêu cầu | Tiêu chuẩn đạt |
|---|---|---|
| `NFR-01.1` | Tương thích giải mã `--mode=fast` | Giải mã bằng HM 20.0 `TAppDecoderStatic` khớp 100% từng byte với `rec.yuv`. |
| `NFR-01.2` | Bảo toàn bit-exact `--mode=exact` | Khớp 100% từng byte với HM 20.0 trên cả bitstream và ảnh tái tạo. |
| `NFR-01.3` | An toàn bộ nhớ và số học | Không có lỗi bộ nhớ, rò rỉ hoặc tràn số dưới ASan/UBSan trên toàn dải `QP` từ `0` đến `51`. |

### `NFR-02`: Hiệu quả nén (BD-rate)

Mốc tham chiếu ngoài cố định đo trên 4 clip tự nhiên 720p/1080p (`quick_9f`) và chuỗi Screen Content Class F (`BasketballDrillText`), với 4 mức QP `{22, 27, 32, 37}`, All-Intra 1 luồng (Release):

| Bộ mã hóa tham chiếu | Cấu hình đối chiếu | BD-Y (`quick_9f`) | BD-YUV (`quick_9f`) |
|---|---|---:|---:|
| `HM 20.0` / `edabk-hevc exact` | All-Intra Main 8-bit | `0.00%` | `0.00%` |
| `x265-slow` (1T) | `--tune psnr`, `aq-mode=0`, `keyint=1` | `+8.30%` | `+8.84%` |
| `x265-medium` (1T) | `--tune psnr`, `aq-mode=0`, `keyint=1` | `+13.26%` | `+13.03%` |
| `x265-ultrafast` (1T) | `--tune psnr`, `aq-mode=0`, `keyint=1` | `+35.25%` | `+32.90%` |

Ngưỡng BD-rate mục tiêu của `--mode=fast` theo từng thế hệ:

| Thế hệ | Ngưỡng BD-Y (tập tự nhiên) | Ngưỡng BD-Y (Screen Content Class F) | Mức đối chiếu |
|---|---:|---:|---|
| `Gen 1` (All-Intra Golden Model) | `<= +6.5%` đến `+7.0%` vs HM 20.0 | `<= +7.5%` vs HM 20.0 | Tốt hơn `x265-slow`, `x265-medium` và GPU All-Intra. |
| `Gen 2` (All-Intra Streaming, 2-4 Tiles) | `<= +8.0%` đến `+8.5%` vs HM 20.0 | `<= +9.0%` vs HM 20.0 | Ngang hoặc tốt hơn `x265-slow`; tốt hơn GPU All-Intra (`~+10%` đến `+25%`) và IP thương mại. |
| `Gen 3` (Inter LDP và Rate Control) | Ngang hoặc tốt hơn `x265-medium`/`slow` LDP | Ngang hoặc tốt hơn `x265-medium`/`slow` LDP | Tốt hơn GPU `NVENC` Low-Latency trong cùng cấu hình. |
| `Gen 4` (Inter RA / Full Codec) | Ngang hoặc tốt hơn `x265-slow` RA | Ngang hoặc tốt hơn `x265-slow` RA | Tốt hơn GPU `NVENC` và IP thương mại trong cùng cấu hình. |

### `NFR-03`: Thông lượng, độ trễ, công suất và bộ nhớ

| Hạng mục | Nền tảng / Cấu hình | Mục tiêu | Đối chiếu |
|---|---|---|---|
| Tốc độ và RAM Golden Model CPU | `Gen 1`, C++ scalar 1T thuần (không SIMD để giữ ánh xạ 1-1 sang phần cứng) | Nhanh khoảng `3x` đến `4x` so với `exact`; RAM đỉnh khoảng `48-50 MiB` (720p) và `98-105 MiB` (1080p) | Thấp hơn RAM của `libx265` (`87-126 MiB` ở `quick_9f`). |
| Thông lượng FPGA All-Intra | ZCU104 (`230K` LUT, `1,728` DSP, `312` BRAM; khai thác `<= 70-75%`, trừ `10-15%` lệch tải Tile) | Hybrid (`250 MHz`, 2-4 Tiles): `4K @ 60-120 FPS`<br>Full RTL (`300 MHz`, 2-4 Tiles): `4K @ 120-200 FPS`<br>UltraScale+ lớn: `4K @ 240-400 FPS` | Gấp `2x` đến `3.3x` (ZCU104) và `4x` đến `6x` (UltraScale+ lớn) so với IP soft-FPGA 4K60 thương mại. |
| Thông lượng FPGA Full Inter | `Gen 3` và `Gen 4` (có Search Window Cache) | ZCU104 (1-2 nhân Tile): `4K @ 60-120 FPS`<br>UltraScale+ lớn: `4K @ 120+ FPS` | Đạt xử lý thời gian thực 4K đầy đủ Inter P/B. |
| Độ trễ và công suất | ZCU104 (1-pass CTU streaming) | Độ trễ đầu-cuối `< 1 ms`; công suất khoảng `10-15 W` | Thấp hơn GPU rời (`15-30 ms`, `150-300 W`) từ `15x` đến `30x` về độ trễ và cao hơn về `FPS/Watt`. |

### `NFR-04`: Khả năng bảo trì và tái lập

| Mã | Yêu cầu | Tiêu chuẩn đạt |
|---|---|---|
| `NFR-04.1` | Độc lập và an toàn đa luồng | Không dùng thư viện ngoài ở lõi mã hóa; toàn bộ bảng tra ROM là `constexpr` (0 heap, 0 lock). |
| `NFR-04.2` | Tách biệt phép đo hiệu năng | Thời gian và RAM đo trên bản Release sạch (`EDABK_ENABLE_BENCH_COUNTERS=OFF`); chỉ số tải phần cứng đo trên bản build riêng (`ON`). |
| `NFR-04.3` | Vệ sinh kho mã nguồn | Không chứa đường dẫn máy cục bộ hoặc tệp tạm trong mã nguồn và tài liệu. |

## 4. Ràng buộc kiến trúc và phần cứng (`HW`)

### `HW-01`: Ràng buộc mã nguồn Golden Model (`--mode=fast`)

| Mã | Ràng buộc | Quy định trong đường nóng xử lý CTU |
|---|---|---|
| `HW-01.1` | 0 Heap Allocation | Không `new`, `malloc` hay cấp phát `std::vector` động; toàn bộ vùng đệm là mảng tĩnh cận cứng theo CTU `64x64` và Line Buffer. |
| `HW-01.2` | 0 Đệ quy | Cây CU và RQT chạy vòng lặp phẳng bằng stack mảng tĩnh `kMaxCuDepth = 4`. |
| `HW-01.3` | 0 Dấu phẩy động | Không dùng `float`, `double`, `std::pow`, `std::sqrt`; dùng số học nguyên fixed-point và bảng tra `constexpr`. |
| `HW-01.4` | 0 CABAC trong vòng RDO | `CABAC_est/CTU = 0` và `CABAC_estBit/CTU = 0` trong pha quyết định CU, TU, Quant và SAO; CABAC chỉ chạy 1 lần khi xuất bitstream. |
| `HW-01.5` | 0 Phụ thuộc liên CTU ở tiền phân tích | Tiền phân tích ảnh gốc chỉ đọc pixel ảnh gốc nội bộ CTU hiện tại, không phụ thuộc CTU trái. |

### `HW-02`: Ràng buộc độ rộng bit dữ liệu (`B` thuộc `{8, 10}`)

| Dữ liệu | Phạm vi tổng quát (`B`-bit) | Giá trị 8-bit (`Main`) | Kiểu lưu trữ phần cứng |
|---|---|---|---|
| Sample (`orig`, `pred`, `reco`) | `[0, 2^B - 1]` | `[0, 255]` | `ap_uint<B>` (`ap_uint<8>`) |
| Sai phân residual | `[-(2^B - 1), 2^B - 1]` | `[-255, 255]` | `ap_int<B+1>` (`int16_t` hoặc `ap_int<9>`) |
| Hệ số trung gian Forward Transform | Theo chuẩn HEVC | Theo chuẩn HEVC | `int32_t` (chống tràn cho cả 8-bit và 10-bit) |
| Hệ số sau lượng tử hóa (`maxLog2TrDynamicRange = 15`) | `[-32768, 32767]` | `[-32768, 32767]` | `int16_t` (cho cả Main và Main10) |

Các bất biến dải bit này được kiểm tra bằng `assert` trong cấu hình Debug ASan/UBSan.

### `HW-03`: Ràng buộc đường ống và nút thắt FPGA

| Thành phần / Nút thắt | Ràng buộc và hướng xử lý |
|---|---|
| 1-pass CTU Streaming | Xử lý lệch pha biên `DBF(-4, -4)` và `SAO(-5, -5)` qua Line Buffer (BRAM/URAM), bỏ đọc/ghi khung ảnh tái tạo qua DDR ở chế độ All-Intra. |
| Ngân sách chu kỳ/CTU | Để đạt `<= 2,500 chu kỳ/CTU` ở pha phần cứng All-Intra, thiết kế phải đạt ít nhất một trong hai điều kiện: giới hạn `max TU/CTU <= 600-1,000` (cắt `TransformSkip` hoặc siết `4x4 NxN`) hoặc chạy song song `2-4` lane Transform-Quant. |
| Vòng phản hồi Intra (`4x4 SIZE_NxN`) | Hạn chế độ dài vòng lặp phụ thuộc pixel tái tạo trái/trên; cho phép dùng pixel ảnh gốc cho tầng RMD khi ánh xạ phần cứng. |
| Áp lực cổng BRAM (`ARRAY_PARTITION`) | Thu hẹp kiểu lưu trữ bộ đệm CTU theo `HW-02`; ưu tiên URAM cho Line Buffer và Search Window Cache. |
| Đóng timing CABAC (`250-300 MHz`, `II = 1`) | Viết RTL tay (SystemVerilog) cho khối CABAC để tránh giới hạn vòng renormalization của HLS. |
| Băng thông DDR4 ở Inter (`Gen 3` và `Gen 4`) | Dùng Search Window Cache trên URAM/BRAM để tái sử dụng vùng tìm kiếm giữa các CTU liền kề. |

## 5. Yêu cầu kiểm chứng và nghiệm thu (`VER`)

### `VER-01`: Cổng kiểm chứng phần mềm

| Mã cổng | Phạm vi | Điều kiện đạt |
|---|---|---|
| `VER-01.1` | Hồi quy Build và CLI | Release `ctest` (`ModelTests` và `CliIoRegression`) đạt 100% PASS. |
| `VER-01.2` | An toàn bộ nhớ và số học | Debug ASan/UBSan (`halt_on_error=1:detect_leaks=1`) đạt 100% PASS, gồm ca biên `QP = 0` và `QP = 51`. |
| `VER-01.3` | Bảo toàn `--mode=exact` | Vượt qua đối chiếu HM 20.0 (`verify_standalone_all_intra.py` 6/6 và `verify_hm_matrix.py` 218/218). |
| `VER-01.4` | Tuân thủ chuẩn `--mode=fast` | 100% ca chuẩn (`quick_9f` và `screen_content_9f` trên 4 QP) giải mã bằng HM 20.0 `TAppDecoderStatic` khớp từng byte `rec.yuv`. Khi đóng mỗi thế hệ (`Gen 1` đến `Gen 4`), phải xác nhận thêm trên tập `full_90f` (90 frame/clip). |
| `VER-01.5` | Báo cáo đo đạc | Ghi đủ `FPS`, `RAM`, `BD-Y`, `BD-YUV`, `avg/max TU/CTU`, `RDOQ/CTU`, `CABAC_est/CTU`, `estBit/CTU` (kèm đối chứng `x265` hoặc GPU cùng cấu hình khi có thiết bị) vào `docs/reports/`. |

### `VER-02`: Cổng chuyển đổi sang phần cứng

| Mã cổng | Điều kiện khóa trước khi triển khai RTL/Hybrid | Yêu cầu nghiệm thu |
|---|---|---|
| `VER-02.1` | Đóng băng Golden Model C++ | Cố định thuật toán, định dạng dữ liệu và vượt qua trọn bộ `VER-01` trên tập `full_90f`. |
| `VER-02.2` | Khóa đặc tả giao diện `ARM-PL/DDR` | Hoàn thiện bản đồ thanh ghi điều khiển, định dạng descriptor Y/Cb/Cr, quy tắc stride/alignment, vòng đời phiên và xử lý lỗi/thử lại frame. |
| `VER-02.3` | Đồng mô phỏng mức khối | Xuất bộ golden test vector từ Golden Model C++ theo từng tầng (`PreAnalysis -> RMD -> Intra/Inter -> TQ -> DBF -> SAO -> CABAC`) và xác minh bit-exact trên Verilator/Vivado kết hợp `TAppDecoderStatic`. |
