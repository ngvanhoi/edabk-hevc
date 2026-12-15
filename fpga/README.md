# RTL All-Intra Main 8-bit

Hai khối SystemVerilog đối chiếu với `gen1-golden-model` ở mức khối và `gen2-all-intra-ip` ở mức CTU và frame. Xem [hướng dẫn tạo bitstream tự kiểm tra ZCU104](zcu104/README.md), [kết quả kiểm chứng](../docs/reports/issue-16-17-zcu104.md) và [đánh giá bitrate theo VMAF, SSIM](../docs/reports/issue-17-quality.md).

- [hevc_tq_top](../rtl/transform/hevc_tq_top.sv) nhận residual của một TU, trả level và residual tái tạo để tính chi phí và lưu ứng viên.
- [cabac_tile_top](../rtl/cabac/cabac_tile_top.sv) nhận cú pháp CTU và level của phương án đã chọn sau RDO và SAO, trả các byte CABAC đã căn chỉnh.
- [hevc_rbsp_escape](../rtl/cabac/hevc_rbsp_escape.sv) xử lý RBSP hoàn chỉnh sau khi ghép header và các substream.

Bộ điều phối lưu level trong lúc chọn mode. Chỉ chuyển level của khối thắng có CBF bằng 1 sang CABAC. Hai khối không nối trực tiếp vì TQ chạy cho nhiều ứng viên còn CABAC chỉ mã hóa quyết định cuối.

## Chạy lại từ gốc repo

Cần Git có tag tương ứng, CMake, trình dịch C++17 và Python 3. Chọn một trong hai trình mô phỏng. XSim là mặc định, cần `xvlog`, `xelab`, `xsim` trong PATH. Verilator dùng `--binary --timing` và Make. Đã thử với Vivado 2024.2 và Verilator 5.020. Đặt biến môi trường `HM_DECODER` trỏ tới decoder HM 20.0 đã build.

```bash
python3 sim/rtl/run.py --build build-rtl-verify --hm-decoder "$HM_DECODER"
python3 sim/rtl/run.py --simulator verilator --build build-rtl-verilator --hm-decoder "$HM_DECODER"
python3 sim/rtl/run.py --blocks transform quant tq --seeds 0 17 2026
python3 sim/rtl/run.py --blocks cabac escape --seeds 0
```

Hai lệnh đầu chạy toàn bộ với cùng bộ vector và testbench trên từng trình mô phỏng. Hai lệnh sau chạy riêng từng nhóm. Bỏ `--hm-decoder` vẫn kiểm tra từng byte Annex-B khi chọn `cabac`, nhưng bỏ qua bước giải mã. Thư mục build mặc định là `build-fpga-check`. Trình chạy xuất mã C++ bằng `git archive`, kiểm tra các bảng ROM đã lưu, tạo lại vector hai lần để so SHA-256 và giữ log mô phỏng, vector, bitstream trong thư mục build. Dùng thư mục build riêng khi đổi tag hoặc chạy song song.

Seed 0 luôn cho phép nhận dữ liệu. Seed khác dùng mẫu giả ngẫu nhiên và chặn đầu ra 38 chu kỳ liên tiếp mỗi 211 chu kỳ. Test TQ còn giữ ngẫu nhiên level cuối và chèn khoảng nghỉ ở đầu vào. Mỗi test kiểm dữ liệu và `tlast` khi bị chặn.

## Kiểm tra kết hợp trên Gen 2

Với `--golden gen2-all-intra-ip`, các ca CABAC bổ sung kiểm tra hai substream chung slice và bốn slice độc lập trên ảnh có biên lẻ theo CTU. Tắt WPP. Giao diện hiện chỉ hỗ trợ khởi tạo context độc lập ở đầu mỗi substream. Khi chọn cả `tq` và `cabac`, bộ thử 64×64 QP 32 phát lại mọi TU ứng viên trong quá trình tìm kiếm. Trình chạy chèn điểm ghi dữ liệu vào bản sao của các tệp C++ trong thư mục build.

1. Chạy `EncApp` nguyên bản để lấy Annex-B và ảnh tham chiếu. So cả hai tệp với bản có ghi trace.
2. Phát residual qua `hevc_tq_top`. Kiểm tra từng level, tổng trị tuyệt đối và residual tái tạo. Khi chạy lại `FlatEncCu`, đọc các kết quả RTL từ `rtl.tq` thay cho bước biến đổi và lượng tử hóa C++.
3. Đưa quyết định sau RDO và SAO qua `cabac_tile_top`. So từng byte, vị trí `tlast` và số substream. Thay payload đã căn byte vào `EncSlice` trước khi tính kích thước substream. So sánh toàn bộ Annex-B và ảnh, giải mã HM nếu đã chỉ định decoder.

```bash
python3 sim/rtl/run.py --golden gen2-all-intra-ip --build build-gen2-xsim \
  --blocks cabac tq quant --hm-decoder "$HM_DECODER"

# Tùy chọn chạy toàn bộ ứng viên của frame 720p đầu tiên ở QP 32.
python3 sim/rtl/run.py --golden gen2-all-intra-ip --build build-gen2-verilator \
  --simulator verilator --blocks cabac tq quant --seeds 0 --hm-decoder "$HM_DECODER" \
  --yuv-720p build-metrics/FourPeople_720p60_9f.yuv --joint-720p --profile-720p fast-2x1
```

`--yuv-720p` đọc frame đầu dạng YUV420p 8-bit và mặc định chỉ phát lại CABAC ở 2×1 tile, một slice/tile. Thêm `--joint-720p` để kiểm tra cả TQ, cần khoảng vài trăm MiB dung lượng riêng cho trace. `--profile-720p standard` giữ TS và SAO, `fast-2x1` dùng [tệp cấu hình](zcu104/fast-2x1.cfg) tắt TS, `fast-2x1-no-sao` tắt thêm SAO. Các tùy chọn này chỉ ảnh hưởng tới ca 720p. Dùng [công cụ đo chất lượng](../sim/metrics/quality.py) để tính bitrate theo FPS thật của clip. Các ca replay dùng cùng tham số `-fr 30` và chỉ so dữ liệu.

## Đo tài nguyên và timing riêng từng khối

Để đo trên ZCU104, chạy riêng từng top trong thư mục kết quả trống. Ví dụ cho CABAC và TQ ở chu kỳ 4 ns.

```bash
for top in cabac_tile_top hevc_tq_top
do
    mkdir -p "build-rtl-ooc/$top"
    (
        cd "build-rtl-ooc/$top" || exit 1
        EDABK_CORE_PORT_TIMING=1 vivado -mode batch \
          -source ../../fpga/zcu104/measure_core.tcl -tclargs "$top" 4.0
    ) || exit 1
done
```

[measure_core.tcl](zcu104/measure_core.tcl) hỗ trợ thêm `bac_core`, `hevc_rbsp_escape`, `hevc_transform`, `hevc_quant_rdoq`, `hevc_dequant` và `cabac_timing_probe`. Thêm đối số `synth` sau chu kỳ để dừng sau tổng hợp. Với `EDABK_CORE_PORT_TIMING=1`, Vivado chạy out-of-context (OOC), đặt delay vào và ra bằng 0 ns. Đọc `*_route_timing.rpt` cho tất cả đường, `*_internal_max.rpt` và `*_internal_min.rpt` cho đường thanh ghi đến thanh ghi. `cabac_timing_probe` thêm thanh ghi phát và thu mọi tín hiệu để đo cả hai biên của DUT. Chỉ dùng probe cho phân tích timing, không dùng làm adapter AXI.

## Quy ước giao tiếp

Mọi giao dịch xảy ra ở cạnh lên `clk` khi cả `valid` và `ready` bằng 1. Giữ nguyên `valid`, dữ liệu, `last` và trường đi kèm khi chờ. Reset đồng bộ `rst_n=0` hủy gói đang xử lý. Khi `protocol_error` lên 1, hủy kết quả đang nhận và reset trước gói mới. Producer chịu trách nhiệm tạo cú pháp HEVC hợp lệ và đúng thứ tự. Phần cứng chỉ bắt một số lỗi định dạng.

### TQ

Phát cấu hình qua `cfg_valid/cfg_ready` trước dữ liệu từng TU. Mỗi luồng có đúng N² mẫu theo thứ tự raster, `tlast` trên mẫu cuối. `s_axis` nhận residual có dấu 16 bit trong khoảng −255 đến 255. `m_level` và `m_residual` trả số có dấu 16 bit, mỗi luồng có `tready` riêng. Cần tiêu thụ cả hai để bắt đầu TU tiếp theo. `abs_sum` hợp lệ cùng level và là tổng trị tuyệt đối trước điều chỉnh giấu dấu theo `quantIntRdoq`.

| Trường | Ý nghĩa |
|---|---|
| `cfg_log2_size` | log₂N từ 2 đến 5 |
| `cfg_dst`, `cfg_skip`, `cfg_rotate` | Mặc định DCT-II. DST-VII chỉ cho Y 4×4. Skip loại trừ DST. Rotate chỉ dùng cùng skip |
| `cfg_component` | 0 Y, 1 Cb, 2 Cr |
| `cfg_scan` | 0 chéo, 1 ngang, 2 dọc, theo cách chọn scan của Golden Model |
| `cfg_qp` | QP slice từ 0 đến 51 để khởi tạo bảng giá bit tĩnh |
| `cfg_effective_qp` | QP sau ánh xạ kênh và offset theo `QpParam::Qp`, từ 0 đến 51 |
| `cfg_cbf_context` | Chỉ số CBF cục bộ của kênh từ 0 đến 4, chưa cộng offset chroma |
| `cfg_sign_hiding` | Bật giấu dấu hệ số (SDH) |

Dùng [gen_vectors.cpp](../sim/golden/gen_vectors.cpp) để xem cách xác định QP hiệu dụng, cấu hình scan và trình tự tham chiếu C++. Khi dùng riêng `hevc_transform`, chọn chiều qua `cfg_inverse`. Khi dùng riêng `hevc_quant_rdoq`, đầu vào là hệ số có dấu 32 bit. `hevc_dequant` nhận `s_log2_size` và `s_effective_qp` cùng từng level.

### CABAC

Mỗi lệnh rộng 64 bit, mã loại ở `[63:60]` theo hệ hex, các bit dự trữ bằng 0. Đầu ra rộng 8 bit với `tlast` trên byte cuối substream. Bắt đầu bằng `INIT`, phát SAO nếu dùng rồi cây CU. Gửi `TRM(0)` sau CTU chưa kết thúc và `TRM(1)`, `FINISH` cho CTU cuối. [ctu_trace.h](../sim/golden/ctu_trace.h) là ví dụ tạo lệnh từ cây đã chọn, gồm thông tin lân cận và danh sách MPM.

| Loại | Nội dung |
|---|---|
| 0 | Lệnh `bac_core` ở 16 bit thấp, xem bảng dưới |
| 6 | Cờ chia CU khi cần báo hiệu. Depth hiện tại `[2:0]`, trái `[5:3]`, trên `[8:6]` (vắng dùng 0), split `[9]` |
| E | Ở CU nhỏ nhất, `[0]` bằng 1 cho 2Nx2N, 0 cho NxN |
| 7 | Một hoặc bốn PU luma. Mode `[5:0]`, ba MPM lần lượt `[11:6]`, `[17:12]`, `[23:18]`, PU cuối `[24]` |
| 8 | Mode chroma `[5:0]` (36 cho DM), mode luma PU đầu `[11:6]` |
| 9 | Nút RQT. log₂N luma `[2:0]`, trDepth `[5:3]`, có báo hiệu split `[6]`, split `[7]`, CBF cha Cb/Cr `[8]`/`[9]` (gốc dùng 1), CBF hiệu dụng Cb/Cr `[10]`/`[11]`, CBF Y `[12]` |
| A | Mở TB có hệ số khác 0. log₂N `[2:0]`, chroma `[3]`, hướng đã phân giải `[9:4]`, có báo hiệu TS `[10]`, TS `[11]`, SDH `[12]` |
| B | Một level có dấu `[15:0]`. Gửi N² lệnh liên tiếp sau A, kể cả các số 0 |
| C | SAO có láng giềng trái/trên `[0]`/`[1]`, merge trái/trên `[2]`/`[3]` |
| D | Nếu không merge, mỗi thành phần SAO bật gửi một lệnh. `[1:0]` bằng 0 tắt, 1 BO, 2 EO. Cờ Cr `[2]`, band đầu hoặc hướng EO `[7:3]`, bốn offset có dấu 4 bit từ thấp lên cao trong `[23:8]`, bỏ lớp plain của EO |

Duyệt nút RQT trước các con. Sau khi duyệt các con, gửi các TB hiện diện với CBF bằng 1 của nút đó theo thứ tự Y, Cb, Cr. Không gửi split suy diễn dưới dạng lệnh 6. Các loại 1 đến 5 là lệnh trung gian phục vụ binarizer và test độc lập (chuỗi EP, context theo nhóm, unary cắt ngắn, Rice và loại SAO). Loại F dự trữ.

| `[15:13]` | Các trường của lệnh loại 0 |
|---|---|
| 0 INIT | `[5:0]` là QP slice 0 đến 51. Chờ handshake trong lúc lõi khởi tạo 202 context |
| 1 CTX | Chỉ số context `[7:0]` từ 0 đến 201, bin `[8]` |
| 2 EP, 3 TRM | Bin `[8]` |
| 4 ALIGN, 5 FINISH | Không có tham số |

Bước đóng gói nối slice header và dữ liệu CABAC trước khi chèn `0x03`. Đưa toàn bộ RBSP qua `hevc_rbsp_escape` một lần. Cùng byte vào có `tlast=1`, cấp `pad_words` là số lần cần thêm bộ ba `00 00 03` theo tính toán của lớp NAL. Header NAL và start code nằm ngoài RBSP.

Xem [kết quả CABAC](../docs/reports/issue-16-cabac-rtl.md) và [kết quả TQ](../docs/reports/issue-17-transform-quant.md).
