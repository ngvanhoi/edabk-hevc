# Đặc tả hệ thống `edabk-hevc`

## 1. Tổng quan và phạm vi

### 1.1 Mô tả hệ thống
`edabk-hevc` là bộ mã hóa video chuẩn HEVC/H.265 (ISO/IEC 23008-2) viết bằng C++17 độc lập, dùng làm Golden Model cho triển khai phần cứng FPGA (RTL hoặc Hybrid). Hệ thống được xây dựng theo từng giai đoạn, bắt đầu từ lõi All-Intra rồi mở rộng dần sang bộ mã hóa đầy đủ tính năng (Inter P/B, điều khiển tốc độ bit, 10-bit và đa nhân).

### 1.2 Mục tiêu thiết kế

| Mã | Mục tiêu | Nội dung |
|---|---|---|
| `DG-01` | Nhẹ và độc lập | Không phụ thuộc thư viện ngoài ở lõi mã hóa; dung lượng RAM sử dụng thấp hơn `libx265`. |
| `DG-02` | Đúng chuẩn HEVC | Bitstream đầu ra tuân thủ chuẩn ISO/IEC 23008-2 và giải mã khớp hoàn toàn với ảnh tái tạo. |
| `DG-03` | Hiệu quả nén (BD-rate) | Ngang hoặc hơn `x265-medium` ở mốc kiểm chứng ban đầu, tiệm cận `x265-slow` ở mức phát triển, và vượt `x265-slow` cùng các bộ mã hóa phần cứng được đo trực tiếp trong cùng điều kiện ở mục tiêu nghiên cứu (xem [DESIGN_TARGETS.md](DESIGN_TARGETS.md)). |
| `DG-04` | Sẵn sàng cho phần cứng FPGA | Thiết kế kiến trúc hướng mở rộng từ `ZCU104` lên FPGA hiệu năng cao, đa FPGA và đánh giá triển khai ASIC; hướng tới độ trễ `< 1 ms` ở chế độ độ trễ thấp và tối ưu `FPS/Watt`. |

### 1.3 Phạm vi và nguyên tắc đối chiếu

| Hạng mục | Quy tắc áp dụng |
|---|---|
| Lộ trình theo giai đoạn | Chia thành 4 thế hệ kế thừa (`Gen 1` đến `Gen 4`). Các khối tính toán lõi đã ổn định thuật toán và giao diện có thể khởi tạo RTL song song; việc tích hợp toàn nhân và đối chứng bit-exact của mỗi thế hệ khóa theo Golden Model C++ đã vượt qua `VER-02.1`. Kết quả tổng hợp phần cứng (`RTL → Golden Model`) được dùng để rà soát và điều chỉnh thuật toán, kiến trúc trên Golden Model trước khi đóng băng RTL. |
| Đối chiếu hiệu quả nén | Đo riêng từng cấu hình theo [lộ trình thiết kế](DESIGN_TARGETS.md) **AI → LDP → LDB → RA**. Đối chiếu với từng bộ mã hóa ở cùng cấu hình và GOP. |
| Đối chiếu phần cứng | Phân biệt rõ hai nhóm đối chứng: IP chạy trên logic FPGA (cùng phân khúc chip) và khối mã hóa phần cứng chuyên dụng trên GPU (`NVENC`, `QSV`, `VCN`). Logic lập trình FPGA thường có xung nhịp và tốc độ đỉnh đơn chip thấp hơn khối cứng chuyên dụng, nên tiêu chí so với GPU tập trung vào hiệu quả nén (cùng chế độ), độ trễ từ đầu vào tới đầu ra và `FPS/Watt`. |

### 1.4 Phân định trách nhiệm tài liệu

| Tài liệu | Trách nhiệm |
|---|---|
| `docs/PROJECT_SPEC.md` | Yêu cầu hệ thống, ràng buộc kỹ thuật, tiêu chí hoàn thành và điều kiện kiểm chứng. |
| `docs/DESIGN_TARGETS.md` | Đối thủ tham chiếu, mục tiêu nghiên cứu/nâng cao và lộ trình phát triển. |
| `docs/reports/` | Kết quả thực nghiệm, benchmark và bằng chứng kiểm chứng. |
| GitHub Issues | Công việc triển khai, phụ thuộc và tiêu chí đóng từng hạng mục. |

Không sao chép cùng một bảng thông số vào nhiều tệp; tham chiếu bằng liên kết về nguồn chuẩn tương ứng.

## 2. Yêu cầu chức năng (`FR`)

### `FR-01`: Hai chế độ vận hành

| Chế độ CLI | Vai trò | Yêu cầu chức năng |
|---|---|---|
| `--mode=exact` (mặc định) | Chuẩn tham chiếu nội bộ và kiểm chứng `CommonLib` | Đối chiếu từng byte bitstream và ảnh tái tạo với HM 20.0 (`ecca89f`) theo `NFR-01.2`, làm mốc BD-rate `0.00%`. Các thay đổi cho `fast` không được làm lệch bất kỳ byte nào của `exact`. |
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
| `Gen 1` | Lõi All-Intra (AI) Main (8-bit, 4:2:0): 35 chế độ Intra, cây CU Quadtree (`64x64` đến `8x8`), RQT, DCT/DST, Quant, Deblocking Filter (DBF), SAO, CABAC. | Golden Model mức thuật toán đạt yêu cầu triển khai phần cứng. |
| `Gen 2` | Streaming và đa nhân (All-Intra, Main 8-bit, 4:2:0): 1-pass CTU streaming (`Intra -> DBF(-4,-4) -> SAO decision + CABAC -> SAO recon(-5,-5)`), Tiles, WPP, Multi-Slice. | IP All-Intra 8-bit cho FPGA (không đệm khung DDR, chạy đa nhân Tile). |
| `Gen 3.1` | Low-Delay P (LDP). P-slice dùng L0, DPB/RPS, IME, FME 1/4 mẫu, bù chuyển động, Merge/AMVP (`2Nx2N`, `2NxN`, `Nx2N`), RDO và lọc biên Inter. | Kiểm chứng LDP ở QP cố định trước khi bổ sung CBR, VBR và HRD với `delta_qp`. |
| `Gen 3.2` | Low-Delay B (LDB). B-slice hỗ trợ dự đoán hai chiều. Cả L0 và L1 chỉ chứa ảnh quá khứ theo thứ tự hiển thị. | Kiểm chứng L0/L1 và dự đoán hai chiều. Thứ tự mã hóa trùng thứ tự hiển thị. |
| `Gen 4` | Random Access (RA) và `Main 10`. GOP phân cấp, tham chiếu ảnh tương lai và sắp xếp lại khung hình. Bổ sung lookahead, phát hiện chuyển cảnh, GDR, VUI/HDR SEI và tùy chọn `4:2:2`, `4:4:4`. | Kiểm chứng truy cập ngẫu nhiên và thứ tự hiển thị sau giải mã. |

Mở rộng độ sâu màu `Main 10` (10-bit 4:2:0) được triển khai tại `Gen 4`, độc lập với lõi 8-bit ban đầu để không chặn tiến độ lên phần cứng.

## 3. Yêu cầu phi chức năng (`NFR`)

### `NFR-01`: Tuân thủ chuẩn và độ tin cậy

| Mã | Yêu cầu | Tiêu chuẩn đạt |
|---|---|---|
| `NFR-01.1` | Tương thích chuẩn bitstream (`--mode=fast`) | Bitstream giải mã được bằng bộ giải mã chuẩn HEVC và khớp 100% từng byte với ảnh tái tạo. |
| `NFR-01.2` | Giữ nguyên bit-exact (`--mode=exact`) | Bitstream luôn khớp từng byte với HM 20.0 Encoder. Ảnh tái tạo cũng phải khớp từng byte với HM Encoder, trừ khi `TestSAODisableAtPictureLevel=1` và HM tắt SAO cho cả ảnh nhưng vẫn giữ các offset đã loại trong ảnh tái tạo. Riêng ảnh đó phải khớp từng byte với kết quả HM 20.0 Decoder giải mã chính bitstream ấy (hồi quy [`MODE-07`](../test/test_cli_io.py)). |
| `NFR-01.3` | An toàn bộ nhớ và số học | Không có lỗi truy cập bộ nhớ, rò rỉ hoặc tràn số nguyên trên toàn dải `QP` từ `0` đến `51`. |

### `NFR-02`: Hiệu quả nén (BD-rate)

Phân tầng 3 cấp dữ liệu đánh giá (nguồn chuẩn duy nhất):
- **Cấp 1 — Phát triển và đo A/B:** `quick_9f` + `screen_content_9f` (Class F `BasketballDrillText`) cho **All-Intra**; tập nhanh gồm các **frame liên tiếp** cho **Inter** (*dự kiến bổ sung* — không dùng chuỗi lấy mẫu cách quãng của All-Intra để đánh giá Motion Estimation).
- **Cấp 2 — Hồi quy và chốt giai đoạn:** `full_90f` (chuỗi 90 frame liên tiếp mỗi clip) cho cả All-Intra và Inter.
- **Cấp 3 — Đánh giá phần cứng:** `4k_evaluation` (chuỗi `3840×2160` liên tiếp trong `test/benchmark_edabk.py`; ở `Gen 2.2` bước đầu kiểm chứng thông lượng, Peak RAM, CTU biên `64×48`, Tile imbalance và giải mã HM 20.0 trên mosaic `2×2` từ `Tractor` + `PedestrianArea`, chưa thay thế BD-rate trên JVET Class A 4K gốc).

Phép đo chuẩn dùng 4 mức QP `{22, 27, 32, 37}`, đơn luồng (`1T`); mốc ngoài là `HM 20.0` (`0.00%`) và `libx265` / `x265` CLI cấu hình công bằng (`--tune psnr`, `aq-mode=0`, `keyint=1` cho All-Intra). `BD-Y` và `BD-YUV` phải tính **trực tiếp** với từng đối thủ cùng cấu hình (không suy ra từ hiệu hai BD-rate so với HM 20.0). Mốc chính thức hiện tại được ghi tại [docs/reports/gen2-baseline-x265cli-full90f.md](./reports/gen2-baseline-x265cli-full90f.md).

| Thế hệ | BD-Y trung bình 4 clip tự nhiên (`full_90f`) | Ngưỡng BD-Y (Screen Content Class F) | Mục tiêu so với đối thủ |
|---|---:|---:|---|
| `Gen 1` (All-Intra Golden Model) | `1x1` `<= +6.5%` so với HM 20.0 | `<= +7.5%` vs HM 20.0 | Ngang hoặc hơn `x265-medium` (mốc kiểm chứng ban đầu). |
| `Gen 2` (All-Intra Streaming, 2 hoặc 4 tile) | 2 tile `<= +8.0%`, 4 tile `<= +8.5%` so với HM 20.0 | `<= +9.0%` vs HM 20.0 | Ngang hoặc hơn `x265-medium` ở cấu hình All-Intra. |
| `Gen 3.1` (LDP) | Ngang hoặc hơn `x265-medium` LDP | Ngang hoặc hơn `x265-medium` LDP | Tiệm cận `x265-slow` và vượt encoder phần cứng đo trực tiếp cùng chế độ LDP. |
| `Gen 3.2` (LDB) | Ngang hoặc hơn `x265-medium` LDB | Ngang hoặc hơn `x265-medium` LDB | Tiệm cận `x265-slow` và vượt encoder phần cứng đo trực tiếp cùng chế độ LDB. |
| `Gen 4` (Inter RA / Full Codec) | Vượt `x265-slow` RA | Vượt `x265-slow` RA | Vượt `x265-slow` và các bộ mã hóa phần cứng đo trực tiếp cùng điều kiện. |

Các ngưỡng All-Intra và bảng tiêu chí hoàn thành `Gen 2.1` dưới đây là điều kiện bắt buộc của giai đoạn tương ứng. Toàn bộ các dòng `Gen 3.1`, `Gen 3.2` và `Gen 4` (cả hai cột ngưỡng lẫn cột mục tiêu so với đối thủ) là định hướng phát triển và nghiên cứu; ngưỡng đóng cụ thể sẽ khóa sau khi hoàn tất mốc `exact` và baseline Inter.

#### Tiêu chí hoàn thành Gen 2.1 (All-Intra `--mode=fast`)

Giao thức đo cực đại (`SATD` và lượt thử `TU`): trên `quick_9f`, `screen_content_9f` và `full_90f`, 4 mức QP `{22, 27, 32, 37}`, các cấu hình `1x1`, `2x1-lf0`, `2x2-lf0`, kèm kiểm tra cận trên lý thuyết ở cấu hình mặc định.

| Chỉ tiêu | Điều kiện hoàn thành | Ghi chú phạm vi |
|---|---:|---|
| `Max SATD samples/CTU` | `<= 250,000` | Giảm `>= 65%` so với mốc `716,800` tại [issue-28-rmd-tu-counters-orig-view.md](./reports/issue-28-rmd-tu-counters-orig-view.md). |
| `max TU/CTU` (lượt thử TU) | `<= 2,272` | Chỉ áp dụng cho cấu hình hình học mặc định đã xác minh tại Issue `#28` (`MaxCUWidth=64`, `MaxCUHeight=64`, `MaxPartitionDepth=4`, `QuadtreeTULog2MinSize=2`, `QuadtreeTULog2MaxSize=5`, `QuadtreeTUMaxDepthIntra=1`, `TransformSkip=1`, `TransformSkipLog2MaxSize=2`, `TransformSkipFast=1`); không áp dụng chung cho mọi cấu hình HEVC. |
| `BD-Y` 1 tile (`1x1`) vs HM 20.0 | `<= +5.0%` | Trung bình 4 clip trên `full_90f`. |
| `BD-Y` 2 tile độc lập (`2x1-lf0`) vs HM 20.0 | `<= +5.5%` | Trung bình 4 clip trên `full_90f`. |
| `BD-Y` trực tiếp vs `x265-medium` (`2x1-lf0`) | `<= 0.0%` | Trung bình 4 clip trên `full_90f`, anchor là `x265-medium (1T)`. |

#### Tiêu chí hoàn thành Gen 2.2 (Parallel-RDOQ, TQ-opt & Worst-Case Safety Valve)

Bảng `Gen 2.1` phía trên được giữ nguyên làm mốc lịch sử đã khóa tại tag `gen2.1-rmd-opt` (`+4.92% / +5.38%` so với HM 20.0). Ở `Gen 2.2`, hệ thống đánh đổi minh bạch `+0.13–0.14 pp` BD-Y để phá vòng phụ thuộc tuần tự trong CG `4×4` của RDOQ (`16-wide Parallel-RDOQ`), giảm `-21.3%` `avg TU/CTU` / `-25.3%` `max TU/CTU` / `-17.8%` `avg RDOQ/CTU`, cắt `-12 KiB/lane` scratch SDH và vẫn bảo toàn `HW-01.5` (không mượn biên `orgFrame`).

| Chỉ tiêu | Điều kiện hoàn thành | Ghi chú phạm vi |
|---|---:|---|
| `BD-Y` 1 tile (`1x1`) vs HM 20.0 | `<= +5.1%` | Trung bình 4 clip trên `full_90f`. |
| `BD-Y` 2 tile độc lập (`2x1-lf0`) vs HM 20.0 | `<= +5.6%` | Trung bình 4 clip trên `full_90f`. |
| `BD-Y` trực tiếp vs `x265-medium` (`2x1-lf0`) | `<= 0.0%` | Trung bình 4 clip trên `full_90f`, anchor là `x265-medium (1T)`. |
| `BD-Y` Screen Content Class F (`screen_content_9f`) | `<= +8.0%` | So với HM 20.0 (`BasketballDrillText_832x480_50`). |
| `Max SATD samples/CTU` | `<= 250,000` | Kế thừa từ `Gen 2.1`. |
| `avg TU/CTU` (video tự nhiên `full_90f`) | `<= 1,000` | Trung bình 4 clip × 4 QP `{22, 27, 32, 37}`. |
| `max TU/CTU` (video tự nhiên `full_90f`) | `<= 1,600` | Cực đại đơn CTU trên tập tự nhiên `full_90f` (hình học mặc định + winner-only `TS 4×4`). |
| Cận trên `max TU/CTU` (Class F / stress / lý thuyết) | `<= 2,016` | Kiểm tra bởi `Case 4a` trên hình học mặc định (`TS 4×4` winner-only), không thay đổi trần của `Gen 2.1` (`2,272`). |
| Van an toàn CABAC worst-case (`#47`) | Đạt trước tag `gen2.2-tq-opt` | Nhiễu trắng `QP=0..51` không vượt `kMaxBinsPerCtu` và `16 KiB/CTU`; `0` drift `rec.yuv` vs HM `TAppDecoderStatic`. |

Các mục tiêu nâng cao và nghiên cứu dài hạn được duy trì tại [DESIGN_TARGETS.md](DESIGN_TARGETS.md).

### `NFR-03`: Thông lượng, độ trễ, công suất và bộ nhớ

Mốc hoàn thành bắt buộc cho **Gen 2 FPGA** là `4K60` trên `ZCU104` với 2 nhân RTL và tài nguyên LUT, DSP, BRAM mỗi loại `<= 75%` (Post-Route). Các mốc `4K120–240` và `>= 4K480` trên một luồng video duy nhất là mục tiêu phát triển và nghiên cứu đề xuất tại [DESIGN_TARGETS.md](DESIGN_TARGETS.md).

| Hạng mục | Nền tảng / Cấu hình | Mục tiêu | Ghi chú đối chiếu |
|---|---|---|---|
| Tốc độ và RAM Golden Model CPU | `Gen 1`, C++ scalar 1T (không SIMD để giữ ánh xạ 1-1 sang phần cứng) | Tốc độ gấp khoảng `3x` đến `4x` so với `exact`; Peak RAM `<= Peak RAM (--mode=exact)` và `<= 60%` Peak RAM của `x265-slow` (1T) ở cùng độ phân giải | Ngưỡng tương đối độc lập với máy đo. |
| Tài nguyên FPGA | ZCU104 (`230K` LUT, `1,728` DSP, `312` BRAM) | LUT, DSP và BRAM mỗi loại `<= 75%` (tính dự phòng lệch tải giữa các Tile) | Kiểm chứng sau đặt và định tuyến (Post-Route). |
| Độ trễ và công suất | Chế độ độ trễ thấp trên FPGA | Độ trễ `< 1 ms` (từ mẫu đầu vào đầu tiên đến byte dữ liệu CTU đầu tiên sau slice header); tối ưu `FPS/Watt` | Ghi riêng thời gian hoàn tất cả khung hình và đo công suất toàn bo. |

### `NFR-04`: Khả năng bảo trì và tái lập

| Mã | Yêu cầu | Tiêu chuẩn đạt |
|---|---|---|
| `NFR-04.1` | Độc lập và an toàn đa luồng | Không dùng thư viện ngoài ở lõi mã hóa; toàn bộ bảng tra ROM là bất biến (`constexpr` hoặc `extern const`, không cấp phát động, không dùng khóa đồng bộ). |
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

#### Giao diện Intra giữa hai tầng của Fast Gradient10

[IntraPreAnalysis](../source/Lib/EncoderLib/IntraPreAnalysis.h) nhận luma gốc và stride, kích thước CTU và vùng hợp lệ, độ sâu CU, kích thước TU tối thiểu, bit depth, chroma format, QP và hai cờ smoothing. Tầng này tính bốn bản đồ cạnh, quyết định cắt nhánh theo cạnh và đánh giá bảy mode cơ sở (G7) trên reference gốc nội CTU. Không đọc ảnh tái tạo, PCS hay MPM thực.

| Dữ liệu trong `CtuPreAnalysisTable` | Quy ước Golden Model |
|---|---|
| Vị trí PU | Tọa độ luma nội CTU `lx, ly` và cạnh `s` dùng `uint32_t`. Với `s = 64, 32, 16, 8, 4`, chỉ số bằng `base + (ly / s) × (64 / s) + lx / s`, với `base = 0, 1, 5, 21, 85` tương ứng. Tổng cộng 341 vị trí. |
| `puFlags` và `skipCuSplitByEdge` | Mỗi phần tử là `uint8_t`. Bit 0 của cờ PU cho biết dữ liệu hợp lệ. Bit 1 chỉ ghi nhận việc sử dụng khi bật bộ đếm. Chỉ đọc mode và SATD tại vị trí hợp lệ. Cờ cắt nhánh có 85 vị trí cho CU từ 64 đến 8. |
| `angModes` và `satd` | Mỗi PU lưu 5 hướng góc `uint8_t` từ 2 đến 34 và 7 SATD thô `uint32_t` theo thứ tự Planar, DC rồi 5 hướng đã chọn. Bảng và luma gốc còn hiệu lực đến khi bắt đầu CTU kế tiếp. |
| `allowTs4x4[256]` | Cờ `uint8_t` cho từng ô `4×4` nội CTU (`ts4x4SlotIndex`, `HW-01.5`), bật `1` khi bước nhảy luma liền kề cực đại đạt `kTsMaxJumpThresh = 64` để gác cổng `TransformSkip 4×4` winner-only ở tầng 2. |

[IntraRdoSearch](../source/Lib/EncoderLib/IntraRdoSearch.cpp) lấy MPM thực, xếp hạng lại G7 rồi xét tối đa ba MPM còn thiếu theo thứ tự danh sách. Chỉ các MPM bổ sung cần SATD muộn, dùng lại luma gốc và quy tắc biên của tầng đầu. Chi phí RMD dùng `uint64_t` (Q12). Khi bằng điểm, mode xét trước đứng trước. Full RDO dùng reference tái tạo và thử 3 mode cho PU 8×8, 2 mode cho các cỡ khác.

`IntraRdoSearch` là nơi duy nhất dựng RQT thử và quyết định TU cho từng partition. `FlatEncCu` điều phối cây CU, so sánh chi phí, lưu kết quả thắng trước lượt thử kế tiếp, khôi phục trạng thái và công bố kết quả vào PCS. Hai tầng dùng chung bộ đệm dự đoán theo thứ tự tuần tự trong C++. Giao diện này quy định dữ liệu logic, không ấn định cách đóng gói hay lịch chạy RTL.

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
| Giới hạn chu kỳ/CTU | Để đạt ngân sách chu kỳ/CTU ở pha phần cứng All-Intra (mục tiêu tham khảo `<= 2,500 chu kỳ/CTU` cần kiểm chứng bằng mô hình chu kỳ và tổng hợp RTL), các phương án kiến trúc dự kiến gồm giới hạn lượt thử `max TU/CTU` (cắt `TransformSkip` hoặc giới hạn `4x4 NxN`) hoặc bố trí nhiều lane Transform-Quant song song. Mọi thay đổi rút gọn thuật toán (nếu áp dụng) phải được cập nhật ngay trong Golden Model C++ trước khi chuyển sang RTL để giữ khớp bit-exact. |
| Tải RMD | Tách SATD tính trước và SATD muộn theo MPM thực. Tổng gồm cả hai phần. SATD đã tính cho PU bị loại là tập con của phần tính trước. |
| Tải TQ và vòng phản hồi Intra | Đếm lượt thử và số mẫu TU theo kích thước, kể cả TransformSkip, cùng lượt RDOQ. Mặc định `--mode=fast` dùng `quantIntParallelRdoq()` (3-stage `16-wide` combinational prefix context trong CG `4×4` + 1-pass rate-aware `HDQ-SDH`, `28 KiB/lane` scratch hệ số + `768 B` mảng phụ CG); hàm tuần tự `quantIntRdoq()` và `quantCbpBits` vẫn được bảo toàn nguyên vẹn cho đối chiếu bit-exact RTL `#17`. Full RDO vẫn phụ thuộc biên tái tạo và mode PU trước; cần đo II và chu kỳ chờ trên RTL để suy ra thông lượng. |
| Thống kê SAO streaming | `EncSampleAdaptiveOffset::StreamingCtuSaoStats` (`864 B/CTU`, `288 B/component`, bỏ slot `EO_PLAIN`), tối ưu offset vòng lặp cố định 7 bước `k = 7..1` không phép chia động. |
| Cấu hình độ trễ thấp & Tile | Chế độ streaming mặc định khuyến nghị `2x1-lf0-s3` (`TileUniformSpacing=1`, `NumTileColumnsMinus1=1`, `LFCrossTileBoundaryFlag=0`, `SliceMode=3`, `SliceArgument=1`) để phát sớm từng slice độc lập với `0` phụ thuộc lọc vòng xuyên Tile. |
| Van an toàn worst-case CABAC | Khóa cận cứng tại `FlatEncCu`: `kMaxBinsPerCtu = 24,576` (`kSaoHeaderHeadroomBins = 128`, `kMaxIntraBinsPerCtu = 24,448`); `CtuStreamPipeline::kMaxCabacBytesPerCtu8Bit = 16,384 B` là ngân sách bộ đệm dự trữ trước / ngưỡng kiểm chứng mỗi CTU (kích thước byte thực tế được chặn gián tiếp qua `kMaxBinsPerCtu`, trong khi backpressure/FIFO vật lý do RTL `#16` đảm nhiệm). Khi vượt trần (cực biên `QP=0..10` / nhiễu trắng), chạy 2 tầng nhân quả không gọi `forwardBlockFixedPoint`: (1) cắt hệ số tần số cao theo thứ tự scan ngược + sửa chẵn-lẻ `repairSdhParityMonotonic()` + tái tạo `inverseBlock` đồng bộ cả `m_bestRec[0]` và `m_ctuRecCanvas`; (2) backstop chia nhỏ tối thiểu `CBF = 0` (`DC_IDX`). Đảm bảo `0` drift `rec.yuv` và `0` đổi SHA256 ở `QP 22..37`. |
| Áp lực cổng BRAM (`ARRAY_PARTITION`) | Thu hẹp kiểu lưu trữ bộ đệm CTU theo `HW-02`; ưu tiên URAM cho Line Buffer và Search Window Cache. |
| Đạt timing CABAC (`250-300 MHz`, `II = 1`) | Viết RTL tay (SystemVerilog) cho khối CABAC để tránh giới hạn vòng renormalization của HLS. |
| Băng thông DDR4 cho LDP, LDB và RA | Dùng Search Window Cache trên URAM/BRAM để tái sử dụng vùng tìm kiếm giữa các CTU liền kề. |

## 5. Yêu cầu kiểm chứng và đánh giá (`VER`)

### `VER-01`: Tiêu chí kiểm chứng phần mềm

| Mã tiêu chí | Phạm vi | Công cụ và điều kiện đạt |
|---|---|---|
| `VER-01.1` | Hồi quy Build và CLI | Release `ctest` (`ModelTests`, `CliIoRegression` và `BenchmarkUtilsTest`) PASS 100%. |
| `VER-01.2` | An toàn bộ nhớ và số học | Debug ASan/UBSan (`halt_on_error=1:detect_leaks=1`) PASS 100%, gồm ca biên `QP = 0` và `QP = 51`. |
| `VER-01.3` | Giữ nguyên `--mode=exact` | Đối chiếu HM 20.0 đạt `6/6` ở `verify_standalone_all_intra.py` và 100% ca hợp lệ ở `verify_hm_matrix.py`. |
| `VER-01.4` | Tuân thủ chuẩn `--mode=fast` | 100% ca chuẩn giải mã bằng HM 20.0 `TAppDecoderStatic` khớp từng byte `rec.yuv` theo phân tầng 3 cấp dữ liệu tại `NFR-02` (`quick_9f` + `screen_content_9f` cho All-Intra; tập nhanh frame liên tiếp dự kiến bổ sung cho Inter; `full_90f` khi đóng từng thế hệ; `4k_evaluation` đã hỗ trợ trong `benchmark_edabk.py`, mosaic 4K đã xác minh ở `Gen 2.2`, JVET Class A 4K gốc dự kiến bổ sung). |
| `VER-01.5` | Báo cáo đo đạc | Ghi đủ `FPS`, `RAM`, `BD-Y`, `BD-YUV`, `BD-SSIM` (kèm BD-rate tính trực tiếp với đối thủ như `x265-medium`, `x265-slow` hoặc bộ mã hóa phần cứng đo cùng điều kiện), `RMD/CTU`, `avg/max SATD_pels/CTU`, `avg/max TU/CTU`, `TU_pels/CTU`, `RDOQ/CTU`, `CABAC_bins/CTU`, `max_CABAC_bytes/CTU`, `Tile_*_imbalance`, `CABAC_est/CTU`, `estBit/CTU` vào `docs/reports/`. |
| `VER-01.6` | Hồi quy Inter ở QP cố định | So sánh từng byte bitstream và ảnh tái tạo của `exact` với HM 20.0 trên chuỗi frame liên tiếp dùng `encoder_lowdelay_P_main.cfg` (LDP), `encoder_lowdelay_main.cfg` (LDB), `encoder_randomaccess_main.cfg` (RA Main) và `encoder_randomaccess_main10.cfg` (RA Main 10 ở `Gen 4`). Với RA, dùng ít nhất `effectiveIntraPeriod + GOPSize + 1` khung hình. HM quy đổi `IntraPeriod = -32` theo tốc độ khung hình. Giải mã lại từ điểm truy cập ngẫu nhiên thứ hai và đối chiếu ảnh tại điểm đó cùng một GOP tiếp theo với kết quả giải mã từ đầu theo thứ tự hiển thị. |

### `VER-02`: Điều kiện chuyển sang phần cứng

| Mã điều kiện | Điều kiện tiên quyết trước khi triển khai RTL/Hybrid | Tiêu chí đạt |
|---|---|---|
| `VER-02.1` | Chốt Golden Model C++ | Cố định thuật toán, độ rộng bit và vượt qua các tiêu chí `VER-01` thuộc phạm vi thế hệ tương ứng (mỗi tiêu chí chạy theo bộ ca riêng; `full_90f` áp dụng cho các phép đo và hồi quy cần tập đó; `VER-01.1` đến `VER-01.5` cho All-Intra `Gen 2`, bổ sung `VER-01.6` khi sang Inter `Gen 3` và `Gen 4`). |
| `VER-02.2` | Hoàn thiện đặc tả giao diện `ARM-PL/DDR` | Hoàn thiện bản đồ thanh ghi điều khiển, định dạng descriptor Y/Cb/Cr, quy tắc stride/alignment, trạng thái phiên làm việc và xử lý lỗi/thử lại frame. |
| `VER-02.3` | Mô phỏng đối chiếu từng khối (cosim) | Xuất bộ golden test vector từ Golden Model C++ theo từng tầng (`PreAnalysis -> RMD -> Intra/Inter -> TQ -> DBF -> SAO -> CABAC`) và xác minh khớp từng bit/byte trên QuestaSim / Vivado kết hợp `TAppDecoderStatic`. |

Các khối tính toán lõi đã ổn định giao diện được phép triển khai RTL song song trước khi hoàn tất toàn bộ thế hệ. Kết quả tổng hợp phần cứng (`Fmax`, chu kỳ/CTU, LUT/DSP/BRAM) được phản hồi lại Golden Model C++ để điều chỉnh thuật toán và kiến trúc trước khi chốt tích hợp toàn nhân.
