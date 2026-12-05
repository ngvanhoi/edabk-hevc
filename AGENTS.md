# AGENTS.md — Hướng dẫn cho dự án EDABK HEVC

## 1. Mục tiêu và phạm vi

- **EDABK HEVC** tổ chức lại mã nguồn HM 20.0 theo phong cách C++17 hiện đại để người đọc dễ hiểu thuật toán HEVC, theo dõi luồng mã hóa và thấy rõ quan hệ giữa CU, PU và TU.
- Phạm vi ưu tiên hiện tại: **All Intra Main** (`cfg/encoder_intra_main.cfg`), định dạng **YUV 4:2:0 8-bit**.

## 2. Mã nguồn và bản tham chiếu

- Thực hiện mọi chỉnh sửa trong `edabk-hevc/`.
- Giữ `../HM/` sạch tại tag `HM-20.0` (`ecca89f`). Dùng binary chuẩn đã xác minh hoặc build từ một checkout riêng tại đúng commit này.
- Dùng `../VVCSoftware_VTM/` để tham khảo cách tổ chức dữ liệu tọa độ 2D, buffer view và đơn vị mã hóa, có chọn lọc theo đúng chuẩn HEVC (giữ rõ cả CU, PU và TU).

### Tổ chức mã nguồn

Dùng bố cục thư viện của VTM làm mẫu cho mã mới trong `source/Lib/`. Giữ cấu trúc CU/PU/TU và cú pháp đúng với HEVC.

| File hoặc module | Trách nhiệm |
| --- | --- |
| `CommonLib/CommonDef.h`, `TypeDef.h` | Kiểu và hằng số dùng chung. Mã mới include `CommonDef.h` để dùng các định nghĩa này. |
| `CommonLib/Area.h`, `Buffer.h` | `Area.h` định nghĩa tọa độ, kích thước và vùng block. `Buffer.h` định nghĩa view cho mẫu và hệ số cùng bộ nhớ lưu mẫu. |
| `CommonLib/Unit.h` | Mô tả CU, PU và cây TU, gồm quan hệ giữa các đơn vị và thông tin khối biến đổi. |
| `CommonLib/PictureCodingStructure` | Quản lý CU/PU/TU và kho hệ số theo ảnh, cung cấp tra cứu theo tọa độ và bộ duyệt cây CU. `preFilterRec` lưu ảnh chụp mẫu trước lọc để đối chiếu. |
| `CommonLib/UnitTools` | Các phép tra cứu trên CU/PU/TU và lân cận, gồm MPM và context cờ chia CU. |
| `CommonLib/IntraPrediction` | Chuẩn bị, lọc mẫu tham chiếu và dự đoán Intra (Planar, DC, Angular). |
| `CommonLib/Transform` | Kernel biến đổi DCT-II/DST-VII 2D và TransformSkip bằng C++ scalar thuần. |
| `CommonLib/Quant` | `QpParam`, scaling list, lượng tử hóa/giải lượng tử hóa scalar và Sign Bit Hiding. |
| `CommonLib/QuantRDOQ` | Chọn hệ số phía encoder theo chi phí rate–distortion. Vị trí trong `CommonLib/` theo bố cục VTM. |
| `CommonLib/TrQuant` | Điều phối biến đổi và lượng tử hóa khối TU. `Quant`/`QuantRDOQ` và `TrQuant::forwardBlock`/`inverseBlock` dùng `TuQuantParams` không làm biến đổi CBF trên CU. |
| `CommonLib/RdCost` | Tính SSE/SAD/Hadamard SATD bằng C++ scalar thuần, cài đặt lambda và chi phí rate–distortion (`calcRdCost`, `calcDistPart`). |
| `CommonLib/ContextModelling` | Suy diễn hướng quét Intra và context cho cờ significant / nhóm hệ số. |
| `CommonLib/Contexts` | Mô hình xác suất CABAC (`BinProbModel`), bảng chuyển trạng thái/LPS/entropy bit, tập context HEVC (`ContextSetCfg`, 202 context) và trạng thái `Ctx` dùng chung. |
| `CommonLib/DeblockingFilter`, `DeblockingPicture` | `DeblockingFilter` chứa kernel lọc mẫu cạnh; `DeblockingPicture` duyệt cạnh hai lượt dọc rồi ngang trên toàn ảnh All Intra. |
| `CommonLib/SampleAdaptiveOffset` | Khôi phục tham số merge/dequantize và bộ lọc mẫu SAO scalar thuần (`EO_0`, `EO_90`, `EO_135`, `EO_45`, `BO`) trên `SaoPaddedPlane`/`PelBuf`. |
| `CommonLib/BitStream` | Bộ đệm ghi bit `OutputBitstream` độc lập (`write`, `writeByteAlignment`, `appendBytes`, `addSubstream`). |
| `CommonLib/ParameterSets`, `Slice` | `ParameterSets.h` định nghĩa tham số VPS/SPS/PPS (`ProfileTierLevelParams`, `VPSParams`, `SequenceParams`, `PictureParams`); `Slice.h` định nghĩa trạng thái slice (`Slice`) dùng chung cho encoder. |
| `CommonLib/Picture` | Sở hữu dữ liệu cấp ảnh (`orgPlanes`, `recPlanes`, `PictureCodingStructure`, `saoBlkParams`, `slices`, bản đồ tile/CTU) và tra cứu biên CTU/SAO. |
| `EncoderLib/BinEncoder` | Giao diện `BinEncIf`, bộ mã hóa số học `BinEncoder`, bộ ước lượng bit phân số `BitEstimator` (giữ đúng phần dư 15-bit `m_fracBits`) và ngăn xếp trạng thái RDO `CabacRdState`. |
| `EncoderLib/CABACWriter` | Bọc trực tiếp `BinEncIf` xử lý xuất cú pháp CTU/SAO, ước lượng bit RDO (`estimateIntraSubtreeBits`, `estimateIntraChromaBlockBits`, `estimateIntraCuBits`, `estimateLumaModeBits`) và `estBit` cho RDOQ. |
| `EncoderLib/EncSampleAdaptiveOffset` | Thu thập thống kê pre-DBF/post-DBF, chọn tham số SAO bằng RDO dùng `BitEstimator` + `CABACWriter` và lọc mẫu ảnh tái tạo. |
| `EncoderLib/VLCWriter`, `NALWriter` | Ghi cú pháp VPS/SPS/PPS/PTL/slice header lên `OutputBitstream`, đóng gói NAL header, anti-emulation RBSP (`0x03`), `cabac_zero_word` và Annex B. |
| `EncoderLib/EncSlice` | Đếm bit CTU (`countCtuBits`) và xuất luồng bit thực (`encodeSlice`) trực tiếp từ `Picture` và `Slice` qua `CABACWriter` + `BinEncoder`. |
| `EncoderLib/EncGOP` | Điều phối quy trình cấp ảnh (`runPreDbfSaoStats`, `runSaoFilter`, `runInLoopFilters`: Deblocking → SAO, và `encodeSliceBitstream`). |
| `EncoderLib/EncLib` | Điểm vào `EncLib` cho encoder All-Intra (`init`/`encodePicture`/`destroy`), điều phối vòng đời frame tới Annex B + recon YUV. |
| `EncoderLib/EncCu` | Điều phối đệ quy quadtree CU, sở hữu `CuSubtree`, trộn sub-CU, xử lý rollback và công bố trực tiếp CU/hệ số/mẫu thắng vào `PictureCodingStructure`. |
| `EncoderLib/IntraSearch` | Sở hữu ứng viên RDO theo cấp TU lá → cây TU → `CuCandidate`, thử mode Intra/TransformSkip, tra láng giềng qua `UnitTools`, và ước lượng bit trực tiếp qua `CABACWriter`. |
| `source/App/EncApp` | Ứng dụng CLI `EncApp` tối giản đọc `.cfg` All-Intra Main 4:2:0 8-bit (bỏ qua an toàn khóa Inter vô hại, từ chối tính năng ngoài phạm vi đang bật), đọc/ghi YUV 8-bit 4:2:0 (`YuvIO`). |
| `source/App/ModelTests` | Unit test C++17 độc lập (`ModelTests`) kiểm tra `PictureCodingStructure`, `UnitTools`, `Contexts`/`BitEstimator`/`BinEncoder`, `VLCWriter`/`NALWriter`, `EncLib` và kiểm tra phạm vi `EncAppCfg`. |

- Mã refactor cho HEVC All-Intra Main 4:2:0 8-bit chỉ dùng C++17 scalar thuần, với các bước tính toán viết tường minh, dễ đối chiếu với HM. Không thêm SIMD hoặc intrinsic. Khi tham khảo VTM, chỉ lấy các thành phần cần thiết cho phạm vi này.
- Đặt các thuật toán dùng chung cho encoder và decoder như dự đoán Intra, biến đổi, giải lượng tử hóa, suy dẫn context và lọc Deblocking vào `CommonLib/`.
- Đặt `CABACWriter`, tìm kiếm RDO (`IntraSearch`), điều phối CU/Slice/GOP và `EncLib` ở `EncoderLib/`.
- Mỗi dữ liệu có một nơi sở hữu trong mô hình. Dùng ID, offset hoặc buffer view để tham chiếu. Đặt hàm mới vào module đã chịu trách nhiệm về dữ liệu đó. Tạo module riêng khi có trách nhiệm rõ ràng.
- Từ mốc M9, `edabk-hevc/` đã gỡ bỏ hoàn toàn các thư mục kế thừa (`TLib*`, `TApp*`, `Utilities`, `libmd5`); đối chiếu bit-exact được thực hiện bằng binary `HM-20.0` bên ngoài thông qua `test/verify_standalone_all_intra.py`.
- Include file cùng thư mục bằng tên file, ví dụ `"CommonDef.h"`. Với header từ thư viện khác, ghi rõ tên thư viện, ví dụ `"CommonLib/Unit.h"`.

#### Luồng All Intra

1. App nhận cấu hình và đọc YUV. Encoder cấp cao và GOP điều phối từng ảnh.
2. Slice gọi tìm kiếm CU/PU/TU cho từng CTU. Kết quả thắng được công bố vào mô hình theo ảnh trước lượt CABAC đếm bit và cập nhật context cho CTU kế tiếp.
3. Sau khi chốt các CTU, GOP chạy Deblocking theo hai lượt cạnh dọc rồi cạnh ngang trên toàn ảnh, sau đó chạy SAO. Các bộ lọc cập nhật vùng mẫu tái tạo của ảnh.
4. Slice xuất cú pháp CTU từ cùng mô hình đã chốt. GOP đóng gói access unit và trả kết quả cho App ghi tệp.

## 3. Quy ước đặt tên

- **Repo và thư mục:** `edabk-hevc`
- **Tên dự án trong tài liệu:** `EDABK HEVC`
- **Các target build:** `CommonLib`, `EncoderLib`, `EncApp`, `ModelTests` (bố cục theo VTM; tùy chọn/macro riêng của dự án nếu có dùng tiền tố `EDABK_HEVC_`).
- Giữ tên `HM` ở những chỗ mô tả nguồn gốc hoặc bản đối chiếu `HM-20.0`.

## 4. Build và kiểm chứng

Cấu hình, build `EncApp` + `ModelTests` và chạy kiểm tra bằng CMake + Ninja từ gốc `edabk-hevc/`:

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build -j4
ctest --test-dir build --output-on-failure
```

Binary đầu ra nằm trong `build/bin/`. Để đối chiếu bit-exact với binary `HM-20.0` bên ngoài, chạy `python3 test/verify_standalone_all_intra.py --encoder <EncApp> --hm-encoder <TAppEncoder> --hm-decoder <TAppDecoder>`. Khi báo kết quả, ghi rõ các test đã chạy.

Quy tắc kiểm chứng cho mọi thay đổi ảnh hưởng đến encoder:

- Đối chiếu với bản build sạch từ `../HM/` (`ecca89f`) trên cùng trình biên dịch, cùng tùy chọn build, cùng chuỗi đầu vào và cùng file cấu hình, chạy ở các thư mục đầu ra riêng.
- Kiểm tra `str.bin` và `rec.yuv` trùng từng byte (`sha256sum` hoặc `cmp`), đồng thời giải mã lại `str.bin` bằng `TAppDecoder` của HM gốc để xác nhận khớp `rec.yuv`.
- Khi báo cáo kết quả, ghi rõ chuỗi thử nghiệm (độ phân giải, số frame), các mức QP, các bản build/cờ đã chạy, và nêu rõ phần hoặc cấu hình còn chưa kiểm chứng.
