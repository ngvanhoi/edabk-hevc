# Đặc tả hệ thống `edabk-hevc`

## 1. Tổng quan và phạm vi

### 1.1 Mô tả hệ thống
`edabk-hevc` là bộ mã hóa video chuẩn HEVC/H.265 (ISO/IEC 23008-2) viết bằng C++17 độc lập, dùng làm Golden Model cho triển khai phần cứng FPGA (RTL hoặc Hybrid). Hệ thống được xây dựng theo từng giai đoạn, bắt đầu từ lõi All-Intra rồi mở rộng dần sang bộ mã hóa đầy đủ tính năng (Inter P/B, điều khiển tốc độ bit, 10-bit và đa nhân).

### 1.2 Mục tiêu thiết kế

| Mã | Mục tiêu | Nội dung |
|---|---|---|
| `DG-01` | Nhẹ và độc lập | Không phụ thuộc thư viện ngoài ở lõi mã hóa; dung lượng RAM sử dụng thấp hơn `libx265`. |
| `DG-02` | Đúng chuẩn HEVC | Bitstream đầu ra tuân thủ chuẩn ISO/IEC 23008-2 và giải mã khớp hoàn toàn với ảnh tái tạo. |
| `DG-03` | Hiệu quả nén (BD-rate) | Đạt bitrate thấp hơn ở cùng mức PSNR so với các IP FPGA thương mại và bộ mã hóa GPU trong cùng chế độ, ngang hoặc tốt hơn `x265-slow`. |
| `DG-04` | Sẵn sàng cho phần cứng FPGA | Thiết kế kiến trúc dữ liệu cho ZCU104 và UltraScale+, cho thông lượng cao hơn IP soft-FPGA 4K60 thương mại, độ trễ dưới 1 ms và hiệu suất năng lượng (`FPS/Watt`) cao hơn GPU rời. |

### 1.3 Phạm vi và nguyên tắc đối chiếu

| Hạng mục | Quy tắc áp dụng |
|---|---|
| Lộ trình theo giai đoạn | Chia thành 4 thế hệ kế thừa (`Gen 1` đến `Gen 4`). Phần cứng của mỗi thế hệ chỉ khởi tạo sau khi Golden Model C++ của thế hệ đó đã hoàn tất. |
| Đối chiếu hiệu quả nén | Luôn so trong cùng chế độ mã hóa: All-Intra với All-Intra ở `Gen 1` và `Gen 2`; Inter LDP/RA với Inter LDP/RA ở `Gen 3` và `Gen 4`. |
| Đối chiếu phần cứng | Phân biệt rõ hai nhóm đối chứng: IP chạy trên logic FPGA (cùng phân khúc chip) và nhân mã hóa chuyên dụng (ASIC 4nm) trên GPU (`NVENC`, `QSV`, `VCN`). FPGA soft-logic 16nm có tốc độ đỉnh đơn chip thấp hơn ASIC 4nm, nên tiêu chí so với GPU tập trung vào hiệu quả nén (cùng chế độ), độ trễ từ đầu vào tới đầu ra và `FPS/Watt`. |

## 2. Yêu cầu chức năng (`FR`)

### `FR-01`: Hai chế độ vận hành

| Chế độ CLI | Vai trò | Yêu cầu chức năng |
|---|---|---|
| `--mode=exact` (mặc định) | Chuẩn tham chiếu nội bộ và kiểm chứng `CommonLib` | Cho bitstream và ảnh tái tạo giống hệt HM 20.0 (`ecca89f`); làm mốc BD-rate `0.00%`. Các thay đổi cho `fast` không được làm lệch bất kỳ byte nào của `exact`. |
| `--mode=fast` | Golden Model cho FPGA (HLS hoặc RTL) | Sinh bitstream HEVC hợp lệ, giải mã khớp ảnh tái tạo; đáp ứng đầy đủ ràng buộc phần cứng tại Mục 4. |

Mọi tính năng mới qua các thế hệ đều cần mốc đối chứng `--mode=exact` với HM 20.0 để khóa chuẩn cú pháp trước khi tối ưu sang `--mode=fast`.

### `FR-02`: Giao diện đầu vào, đầu ra và cấu hình

| Hạng mục | Yêu cầu |
|---|---|
| Đầu vào | Chuỗi ảnh YUV raw planar (`4:2:0`, mở rộng tùy chọn `4:2:2` và `4:4:4` ở `Gen 4`). |
| Đầu ra | Bitstream HEVC chuẩn Annex-B (`VPS`, `SPS`, `PPS`, `Slice`, `NAL`) và ảnh tái tạo `rec.yuv` (tùy chọn). |
| Cấu hình và kiểm tra | Hỗ trợ tệp `.cfg` và cờ CLI; hàm kiểm tra tham số dùng chung tại API lõi (`EncLib::init`) chạy trên cả bản Release và Debug. |

### `FR-03`: Năng lực mã hóa theo 4 thế hệ sản phẩm

| Thế hệ | Phạm vi chức năng HEVC (ISO/IEC 23008-2) | Sản phẩm bàn giao |
|---|---|---|
| `Gen 1` | Core All-Intra Main (8-bit, 4:2:0): 35 chế độ Intra, cây CU Quadtree (`64x64` đến `8x8`), RQT, DCT/DST, Quant, Deblocking Filter (DBF), SAO, CABAC. | Golden Model mức thuật toán đạt yêu cầu triển khai phần cứng. |
| `Gen 2` | Streaming và đa nhân (All-Intra Main 8-bit, 4:2:0): 1-pass CTU streaming (`Intra -> DBF(-4,-4) -> SAO(-5,-5) -> CABAC`), Tiles, WPP, Multi-Slice. | IP All-Intra 8-bit cho FPGA (không đệm khung DDR, chạy đa nhân Tile). |
| `Gen 3` | Inter Low-Delay P và Rate Control: DPB/RPS, P-slice, IME và FME 1/4-pel, Motion Compensation (MC), Merge/AMVP (`2Nx2N`, `2NxN`, `Nx2N`), Rate Control (`CBR`, `VBR`, `HRD` kèm `delta_qp`). | Video Codec IP độ trễ thấp cho camera, drone và truyền dẫn thời gian thực. |
| `Gen 4` | Full Codec / Random Access và Pro-Video: B-slice (Hierarchical GOP), Lookahead, Scene-Cut, Intra Refresh (GDR), VUI/HDR SEI, tùy chọn `4:2:2` và `4:4:4`. | Bộ mã hóa HEVC đầy đủ tính năng thương mại. |

Mở rộng độ sâu màu `Main10` (10-bit 4:2:0) là hạng mục độc lập với lõi 8-bit, được triển khai sau khi hoàn thành IP FPGA All-Intra 8-bit ở `Gen 2` để không chặn tiến độ lên phần cứng.

## 3. Yêu cầu phi chức năng (`NFR`)

### `NFR-01`: Tuân thủ chuẩn và độ tin cậy

| Mã | Yêu cầu | Tiêu chuẩn đạt |
|---|---|---|
| `NFR-01.1` | Tương thích chuẩn bitstream (`--mode=fast`) | Bitstream giải mã được bằng bộ giải mã chuẩn HEVC và khớp 100% từng byte với ảnh tái tạo. |
| `NFR-01.2` | Giữ nguyên bit-exact (`--mode=exact`) | Khớp 100% từng byte với HM 20.0 trên cả bitstream và ảnh tái tạo. |
| `NFR-01.3` | An toàn bộ nhớ và số học | Không có lỗi truy cập bộ nhớ, rò rỉ hoặc tràn số nguyên trên toàn dải `QP` từ `0` đến `51`. |

### `NFR-02`: Hiệu quả nén (BD-rate)

Hiệu quả nén được đo trên bộ dữ liệu chuẩn gồm 4 clip tự nhiên 720p/1080p và 1 clip Screen Content Class F (`BasketballDrillText`), ở 4 mức QP `{22, 27, 32, 37}`, chạy đơn luồng (`1T`). Mốc đối chiếu ngoài là `HM 20.0` (`0.00%`) và `libx265` với cấu hình công bằng (`--tune psnr`, `aq-mode=0`, `keyint=1` cho All-Intra). Số liệu đo cụ thể của các bộ mã hóa tham chiếu theo từng môi trường được ghi nhận trong `docs/reports/` (xem mốc chính thức tại [docs/reports/gen1-full90f-signoff.md](./reports/gen1-full90f-signoff.md)).

| Thế hệ | Ngưỡng BD-Y (4 clip tự nhiên) | Ngưỡng BD-Y (Screen Content Class F) | Mục tiêu so với đối thủ |
|---|---:|---:|---|
| `Gen 1` (All-Intra Golden Model) | `<= +6.5%` đến `+7.0%` vs HM 20.0 | `<= +7.5%` vs HM 20.0 | Tốt hơn `x265-slow`, `x265-medium` và GPU All-Intra. |
| `Gen 2` (All-Intra Streaming, 2-4 Tiles) | `<= +8.0%` đến `+8.5%` vs HM 20.0 | `<= +9.0%` vs HM 20.0 | Ngang hoặc tốt hơn `x265-slow`; tốt hơn GPU All-Intra và IP thương mại. |
| `Gen 3` (Inter LDP và Rate Control) | Ngang hoặc tốt hơn `x265-medium`/`slow` LDP | Ngang hoặc tốt hơn `x265-medium`/`slow` LDP | Tốt hơn GPU `NVENC` Low-Latency trong cùng cấu hình. |
| `Gen 4` (Inter RA / Full Codec) | Ngang hoặc tốt hơn `x265-slow` RA | Ngang hoặc tốt hơn `x265-slow` RA | Tốt hơn GPU `NVENC` và IP thương mại trong cùng cấu hình. |

### `NFR-03`: Thông lượng, độ trễ, công suất và bộ nhớ

| Hạng mục | Nền tảng / Cấu hình | Mục tiêu | Ghi chú đối chiếu |
|---|---|---|---|
| Tốc độ và RAM Golden Model CPU | `Gen 1`, C++ scalar 1T (không SIMD để giữ ánh xạ 1-1 sang phần cứng) | Tốc độ gấp khoảng `3x` đến `4x` so với `exact`; Peak RAM `<= Peak RAM (--mode=exact)` và `<= 60%` Peak RAM của `x265-slow` (1T) ở cùng độ phân giải | Ngưỡng tương đối độc lập với máy đo. |
| Thông lượng FPGA All-Intra | ZCU104 (`230K` LUT, `1,728` DSP, `312` BRAM; sử dụng `<= 70-75%`, trừ `10-15%` lệch tải giữa các Tile) | Hybrid (`250 MHz`, 2-4 Tiles): `4K @ 60-120 FPS`<br>Full RTL (`300 MHz`, 2-4 Tiles): `4K @ 100-200 FPS` (`120-200 FPS` với 4 Tiles)<br>UltraScale+ lớn: `4K @ 240-400 FPS` | Gấp `2x` đến `3.3x` (ZCU104, 4 Tiles Full RTL) và `4x` đến `6x` (UltraScale+ lớn) so với IP soft-FPGA 4K60 thương mại. |
| Thông lượng FPGA Full Inter | `Gen 3` và `Gen 4` (có Search Window Cache) | ZCU104 (1-2 nhân Tile): `4K @ 60-120 FPS`<br>UltraScale+ lớn: `4K @ 120+ FPS` | Xử lý thời gian thực 4K đầy đủ Inter P/B. |
| Độ trễ và công suất | ZCU104 (1-pass CTU streaming) | Độ trễ từ đầu vào tới đầu ra `< 1 ms`; công suất khoảng `10-15 W` | Thấp hơn GPU rời (`15-30 ms`, `150-300 W`) từ `15x` đến `30x` về độ trễ và cao hơn về `FPS/Watt`. |

### `NFR-04`: Khả năng bảo trì và tái lập

| Mã | Yêu cầu | Tiêu chuẩn đạt |
|---|---|---|
| `NFR-04.1` | Độc lập và an toàn đa luồng | Không dùng thư viện ngoài ở lõi mã hóa; toàn bộ bảng tra ROM là `constexpr` (không cấp phát động, không dùng khóa đồng bộ). |
| `NFR-04.2` | Tách biệt phép đo hiệu năng | Thời gian và RAM đo trên bản Release mặc định (`EDABK_ENABLE_BENCH_COUNTERS=OFF`); chỉ số tải phần cứng đo trên bản build tách riêng (`ON`). |
| `NFR-04.3` | Quy chuẩn tệp trong kho mã nguồn | Không chứa đường dẫn tuyệt đối trên máy cá nhân hoặc tệp tạm trong mã nguồn và tài liệu. |

## 4. Ràng buộc kiến trúc và phần cứng (`HW`)

### `HW-01`: Ràng buộc mã nguồn Golden Model (`--mode=fast`)

| Mã | Ràng buộc | Quy định trong vòng xử lý chính theo CTU |
|---|---|---|
| `HW-01.1` | Không cấp phát động | Không dùng `new`, `malloc` hay mở rộng `std::vector` động; toàn bộ vùng đệm là mảng tĩnh kích thước cố định theo CTU `64x64` và Line Buffer. |
| `HW-01.2` | Không đệ quy | Cây CU và RQT chạy vòng lặp phẳng bằng ngăn xếp mảng tĩnh (`kMaxCuDepth = 4`). |
| `HW-01.3` | Không dùng số thực dấu phẩy động | Không dùng `float`, `double`, `std::pow`, `std::sqrt`; dùng số học nguyên fixed-point và bảng tra `constexpr`. |
| `HW-01.4` | Tách CABAC khỏi vòng RDO | `CABAC_est/CTU = 0` và `CABAC_estBit/CTU = 0` trong pha chọn CU, TU, Quant và SAO; CABAC chỉ chạy 1 lần khi xuất bitstream. |
| `HW-01.5` | Không phụ thuộc liên CTU ở tiền phân tích | Tầng tiền phân tích ảnh gốc chỉ đọc pixel bên trong CTU hiện tại, không phụ thuộc CTU bên trái. |

### `HW-02`: Miền giá trị và độ rộng bit dữ liệu (`B` thuộc `{8, 10}`)

| Dữ liệu | Phạm vi tổng quát (`B`-bit) | Giá trị 8-bit (`Main`) | Kiểu lưu trữ phần cứng |
|---|---|---|---|
| Mẫu điểm ảnh (`orig`, `pred`, `reco`) | `[0, 2^B - 1]` | `[0, 255]` | `ap_uint<B>` (`ap_uint<8>`) |
| Sai phân residual | `[-(2^B - 1), 2^B - 1]` | `[-255, 255]` | `ap_int<B+1>` (`int16_t` hoặc `ap_int<9>`) |
| Hệ số trung gian Forward Transform | Theo chuẩn HEVC | Theo chuẩn HEVC | `int32_t` (chống tràn cho cả 8-bit và 10-bit) |
| Hệ số sau lượng tử hóa (`maxLog2TrDynamicRange = 15`) | `[-32768, 32767]` | `[-32768, 32767]` | `int16_t` (cho cả Main và Main10) |

Giới hạn độ rộng bit được kiểm tra bằng `assert` trong cấu hình Debug.

### `HW-03`: Ràng buộc đường ống và nút thắt FPGA

| Thành phần / Nút thắt | Ràng buộc và hướng xử lý |
|---|---|
| 1-pass CTU Streaming | Xử lý lệch pha biên `DBF(-4, -4)` và `SAO(-5, -5)` qua Line Buffer (BRAM/URAM), bỏ đọc/ghi khung ảnh tái tạo qua DDR ở chế độ All-Intra. |
| Giới hạn chu kỳ/CTU | Để đạt `<= 2,500 chu kỳ/CTU` ở pha phần cứng All-Intra, thiết kế cần giới hạn `max TU/CTU <= 600-1,000` (cắt `TransformSkip` hoặc giới hạn `4x4 NxN`) hoặc bố trí `2-4` lane Transform-Quant song song. Mọi thay đổi rút gọn thuật toán (nếu áp dụng) phải được cập nhật ngay trong Golden Model C++ trước khi chuyển sang RTL để giữ khớp bit-exact. |
| Vòng phản hồi Intra (`4x4 SIZE_NxN`) | Hạn chế độ dài vòng lặp phụ thuộc điểm ảnh tái tạo trái/trên; nếu dùng điểm ảnh gốc cho tầng RMD để phá vòng lặp, cần đồng bộ trước ở Golden Model. |
| Áp lực cổng BRAM (`ARRAY_PARTITION`) | Thu hẹp kiểu lưu trữ bộ đệm CTU theo `HW-02`; ưu tiên URAM cho Line Buffer và Search Window Cache. |
| Đạt timing CABAC (`250-300 MHz`, `II = 1`) | Viết RTL tay (SystemVerilog) cho khối CABAC để tránh giới hạn vòng renormalization của HLS. |
| Băng thông DDR4 ở Inter (`Gen 3` và `Gen 4`) | Dùng Search Window Cache trên URAM/BRAM để tái sử dụng vùng tìm kiếm giữa các CTU liền kề. |

## 5. Yêu cầu kiểm chứng và đánh giá (`VER`)

### `VER-01`: Tiêu chí kiểm chứng phần mềm

| Mã tiêu chí | Phạm vi | Công cụ và điều kiện đạt |
|---|---|---|
| `VER-01.1` | Hồi quy Build và CLI | Release `ctest` (`ModelTests` và `CliIoRegression`) PASS 100%. |
| `VER-01.2` | An toàn bộ nhớ và số học | Debug ASan/UBSan (`halt_on_error=1:detect_leaks=1`) PASS 100%, gồm ca biên `QP = 0` và `QP = 51`. |
| `VER-01.3` | Giữ nguyên `--mode=exact` | Đối chiếu HM 20.0 đạt `6/6` ở `verify_standalone_all_intra.py` và 100% ca hợp lệ ở `verify_hm_matrix.py`. |
| `VER-01.4` | Tuân thủ chuẩn `--mode=fast` | 100% ca chuẩn (`quick_9f` và `screen_content_9f` trên 4 QP) giải mã bằng HM 20.0 `TAppDecoderStatic` khớp từng byte `rec.yuv`. Khi đóng mỗi thế hệ (`Gen 1` đến `Gen 4`), phải chạy xác nhận thêm trên tập `full_90f` (90 frame/clip). |
| `VER-01.5` | Báo cáo đo đạc | Ghi đủ `FPS`, `RAM`, `BD-Y`, `BD-YUV`, `avg/max TU/CTU`, `RDOQ/CTU`, `CABAC_est/CTU`, `estBit/CTU` (kèm đối chứng `x265` hoặc GPU cùng cấu hình khi có thiết bị) vào `docs/reports/`. |

### `VER-02`: Điều kiện chuyển sang phần cứng

| Mã điều kiện | Điều kiện tiên quyết trước khi triển khai RTL/Hybrid | Tiêu chí đạt |
|---|---|---|
| `VER-02.1` | Chốt Golden Model C++ | Cố định thuật toán, độ rộng bit và vượt qua trọn bộ `VER-01` trên tập `full_90f`. |
| `VER-02.2` | Hoàn thiện đặc tả giao diện `ARM-PL/DDR` | Hoàn thiện bản đồ thanh ghi điều khiển, định dạng descriptor Y/Cb/Cr, quy tắc stride/alignment, trạng thái phiên làm việc và xử lý lỗi/thử lại frame. |
| `VER-02.3` | Mô phỏng đối chiếu từng khối (cosim) | Xuất bộ golden test vector từ Golden Model C++ theo từng tầng (`PreAnalysis -> RMD -> Intra/Inter -> TQ -> DBF -> SAO -> CABAC`) và xác minh khớp từng bit/byte trên QuestaSim / Vivado kết hợp `TAppDecoderStatic`. |
