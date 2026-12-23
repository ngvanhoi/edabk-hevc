# Gen 2.1 — Tách hai tầng Intra của Fast Gradient10

Mốc trước khi tách là [`838abd9`](https://github.com/ngvanhoi/edabk-hevc/commit/838abd922456e4c67f0a4f8ab940e076758c64a9) (B + LUT H, #31). Mục tiêu của #32 là giữ nguyên bitstream và ảnh tái tạo. [Kết quả chọn phương án của #31](issue-31-orig-ref-rmd.md) chỉ dùng để đối chiếu.

## Phân chia trách nhiệm và bàn giao cho #15, #18

| Thành phần | Dữ liệu và trách nhiệm |
|---|---|
| [IntraPreAnalysis](../../source/Lib/EncoderLib/IntraPreAnalysis.cpp#L569-L678) | Luma gốc nội CTU, bốn bản đồ cạnh, cờ cắt nhánh và bảng SATD G7. Khi dùng Full35 chỉ chuẩn bị dữ liệu cạnh. |
| [IntraRdoSearch](../../source/Lib/EncoderLib/IntraRdoSearch.cpp#L341-L445) | MPM thực, SATD bổ sung, xếp hạng ổn định, Full RDO luma/chroma và tái tạo. Dựng [RQT thử](../../source/Lib/EncoderLib/IntraRdoSearch.cpp#L550-L622) tại một nơi. |
| [FlatEncCu](../../source/Lib/EncoderLib/FlatEncCu.cpp#L111-L172) | Duyệt cây CU, so sánh partition, lưu RQT và hệ số thắng trước khi thử tiếp, rollback và commit vào PCS. |

[Giao diện logic](../PROJECT_SPEC.md#L140-L152) giữ 341 vị trí PU, 7 SATD và 5 chỉ số hướng trên mỗi PU, 341 byte cờ PU và 85 byte cờ CU. Tổng cộng 11.679 byte trước padding. Dùng lại scratch dự đoán giữa hai tầng. Chỉ số vector cần phân biệt SATD tính trước với SATD bổ sung. Phần FPGA xuất lại vector sau khi hai bên duyệt mốc. Không thay đổi số học Transform, RDOQ, LUT H, λ, SAO hay Exact.

## Hồi quy

| Kiểm tra | Kết quả |
|---|---|
| Release và Release với `EDABK_ENABLE_BENCH_COUNTERS=ON` | CTest 3/3 trên mỗi bản, gồm CLI 189/189 với HM decoder và kiểm tra không cấp phát trong vòng nóng |
| Debug ASan/UBSan | CTest 3/3 với `-O1`, bật phát hiện leak và dừng khi có lỗi. CLI 189/189 với HM, gồm QP 0 và 51 |
| Exact so với HM 20.0 `ecca89f` | Standalone 6/6, ma trận 234/234 ca hợp lệ. HM từ chối P3-EDGE-06 như dự kiến |
| Fast trước và sau tách | 66/66 ca tổng hợp khớp từng byte cả bitstream và reconstruction giữa bản gốc, Release và bản bật bộ đếm. HM giải mã khớp từng byte |
| [Stage 1 độc lập](../../source/App/ModelTests/ModelTests.cpp#L3359-L3418) | Chạy riêng khi chưa tạo encoder hay PCS. Kiểm tra đổi CTU và stride, đổi dữ liệu ngoài vùng 40×32 và ghi đè scratch trước khi chạy lại |

Để tái lập đối chiếu Fast, dùng `make_yuv_bytes` của [test_cli_io.py](../../test/test_cli_io.py) với seed 17, 30 fps, `cfg/encoder_intra_main.cfg`, `--mode=fast`. So sánh trực tiếp cả hai tệp đầu ra rồi dùng `TAppDecoderStatic` giải mã. Các ca gồm 64×64 một frame ở QP 0–51, 130×98 hai frame có `ConformanceWindowMode=1` ở QP 0/22/27/32/37/51, 512×256 một frame chia tile đều 2×1 và 2×2 LF0 ở QP 22/27/32/37. Ca 130×98 QP 27 lưu hai SHA256 từ bản gốc trong regression test.

## Cận tải và phạm vi nghiệm thu

Với hình học mặc định [#28](issue-28-rmd-tu-counters-orig-view.md#L143-L155), mỗi mức PU phủ tối đa 4.096 mẫu trên CTU 64×64. Năm mức và bảy mode cho cận Stage 1 là 143.360 mẫu. Ba MPM bổ sung cho cận 61.440 mẫu, tổng tối đa 204.800 mẫu SATD, giảm 71,43% so với cận Full35 716.800. Wasted SATD nằm trong Stage 1. Cận lượt thử TU gồm 16 + 112 + 352 + 1.792 = 2.272, đã tính TransformSkip. Đây là cận đếm, chưa chứng minh chu kỳ, diện tích hay 4K60.

[Workflow Cloud trên `f49d198`](https://github.com/ngvanhoi/edabk-hevc/actions/runs/51348838708) dùng QP 22/27/32/37 với 1×1, 2×1 LF0 và 2×2 LF0. Tập nhanh lấy các frame 0, 10, …, 80 của từng clip 90 frame để đo tải. Tập đầy đủ dùng đường cong Exact và x265 từ [baseline Gen 2](data/gen2-baseline-full90f-results.json). Bản Release đo thời gian và RAM, bản bật bộ đếm đo tải riêng.

## Kết quả Cloud trên bốn clip tự nhiên

**Đạt các ngưỡng đo trên clip tự nhiên.** Chờ kiểm tra `screen_content_9f` trên Cloud riêng và duyệt chung trước khi chốt Gen 2.1. Chưa gắn tag.

Cả 5 job thành công. Có 48 điểm Fast mỗi tập (4 clip × 3 cấu hình × 4 QP). HM 20.0 giải mã khớp ảnh tái tạo của Release ở 96/96 điểm, tương ứng 4.752 frame. Bitstream của bản bật bộ đếm khớp Release ở 96/96 điểm. So với dữ liệu B + LUT H đã lưu từ #31, cả bitstream và ảnh tái tạo khớp SHA256 ở 48/48 điểm có đối chứng, gồm 16 điểm nhanh 2×1 và 32 điểm đầy đủ 1×1, 2×1. Các cấu hình còn lại chưa có hash cũ trên clip tự nhiên.

### Hiệu quả nén trên `full_90f`

Các ô BD ghi BD-Y/BD-YUV (%). Tính trực tiếp với từng anchor theo clip rồi lấy trung bình đều trước khi làm tròn. FPS và RAM là số đo CPU Release ở QP 32, có thể khác giữa các runner. Dùng HM 20.0 và x265 CLI 1T ở 1×1, Gen 2 Full35 ở cùng cấu hình tile.

| Tile | Clip | FPS | MiB | HM 20.0 | x265-medium | x265-slow | Gen 2 |
|---|---|---:|---:|---:|---:|---:|---:|
| 1x1 | FourPeople | 1.87 | 15.2 | +5.6253/+4.2022 | +0.9431/−0.3177 | +4.8455/+2.5716 | +0.6086/+0.7273 |
| 1x1 | KristenAndSara | 2.75 | 14.9 | +6.3106/+5.5487 | +0.9323/−0.0218 | +5.3388/+3.3638 | +1.2509/+1.4114 |
| 1x1 | PedestrianArea | 0.66 | 24.5 | +5.5834/+4.0483 | −0.7419/−2.2308 | +5.1945/+2.3658 | +0.4137/+0.6252 |
| 1x1 | Tractor | 0.5 | 24.6 | +2.1592/+2.6114 | −3.7700/−2.9702 | +2.6298/+2.3255 | +0.2367/+0.2750 |
| 1x1 | **TB** | — | — | +4.9196/+4.1026 | −0.6591/−1.3851 | +4.5021/+2.6567 | +0.6275/+0.7597 |
| 2x1-lf0 | FourPeople | 1.88 | 15.2 | +5.9867/+4.5736 | +1.2861/+0.0362 | +5.2081/+2.9402 | +0.5709/+0.6781 |
| 2x1-lf0 | KristenAndSara | 2.74 | 14.9 | +7.1966/+6.5010 | +1.7680/+0.8779 | +6.2233/+4.3019 | +1.2165/+1.3517 |
| 2x1-lf0 | PedestrianArea | 0.65 | 24.5 | +5.8493/+4.3169 | −0.4972/−1.9820 | +5.4634/+2.6327 | +0.4009/+0.6233 |
| 2x1-lf0 | Tractor | 0.5 | 24.6 | +2.4703/+2.9151 | −3.4811/−2.6868 | +2.9457/+2.6328 | +0.2157/+0.2407 |
| 2x1-lf0 | **TB** | — | — | +5.3757/+4.5767 | −0.2310/−0.9387 | +4.9601/+3.1269 | +0.6010/+0.7234 |
| 2x2-lf0 | FourPeople | 1.88 | 15.2 | +6.7778/+5.3658 | +2.0365/+0.7910 | +6.0051/+3.7265 | +0.5229/+0.6314 |
| 2x2-lf0 | KristenAndSara | 2.58 | 14.9 | +8.1058/+7.4260 | +2.6237/+1.7509 | +7.1344/+5.2155 | +1.1364/+1.2480 |
| 2x2-lf0 | PedestrianArea | 0.66 | 24.6 | +6.5053/+4.9486 | +0.1091/−1.3946 | +6.1262/+3.2615 | +0.3576/+0.5658 |
| 2x2-lf0 | Tractor | 0.5 | 24.8 | +2.8328/+3.2733 | −3.1442/−2.3525 | +3.3142/+2.9954 | +0.2149/+0.2449 |
| 2x2-lf0 | **TB** | — | — | +6.0554/+5.2534 | +0.4063/−0.3013 | +5.6450/+3.7997 | +0.5580/+0.6725 |

Mức BD-Y so với HM còn cách trần 5,0% ở 1×1 khoảng 0,0804 điểm phần trăm, trần 5,5% ở 2×1 khoảng 0,1243 và trần 8,5% ở 2×2 khoảng 2,4446. Ở 2×1, BD-Y trung bình so với x265-medium đạt yêu cầu ≤ 0%, nhưng FourPeople và KristenAndSara vẫn tốn bitrate hơn. So với Gen 2, BD-Y tăng ở cả ba cấu hình. Đây là so sánh hai thế hệ, không quy chênh lệch cho việc tách lớp.

**Lưu ý về anchor.** Workflow dùng `edabk-exact (1T)` từ JSON Gen 2. So với kết quả `TAppEncoderStatic` HM 20.0 đã lưu từ #31, 6/16 điểm có số byte khác nhau, chênh tuyệt đối lớn nhất 68 byte. Với Exact lịch sử, BD-Y lần lượt là +4,9182%, +5,3742%, +6,0539%. Bảng trên sử dụng trực tiếp HM 20.0 sau khi kiểm tra SHA256 clip, file cấu hình và QP. Chưa xác định nguyên nhân sai khác giữa hai bộ dữ liệu lịch sử. Kiểm tra Exact trong phần hồi quy không bao gồm chạy lại 16 điểm này.

### Tải trung bình và cực đại

Tính trung bình đều 16 điểm clip–QP mỗi dòng. Cực đại lấy trên toàn bộ CTU. Các cột SATD và TU ghi trung bình / cực đại theo CTU, các cột còn lại ghi trung bình trừ khi ghi rõ. Cả hai bộ đếm CABAC estimation đều bằng 0 ở mọi điểm Fast.

| Tập | Tile | RMD | Stage 1 | Late | Max late | SATD tổng | Lượt TU | Mẫu TU | RDOQ |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|
| quick_9f | 1x1 | 280.7 | 126511 | 11346 | 27696 | 137857 / 171056 | 1233.7 / 2080 | 72341 | 752.8 |
| quick_9f | 2x1-lf0 | 280.7 | 126511 | 11346 | 26448 | 137856 / 169552 | 1234.8 / 2080 | 72367 | 753.5 |
| quick_9f | 2x2-lf0 | 280.7 | 126511 | 11359 | 26448 | 137869 / 169552 | 1236.9 / 2080 | 72422 | 755.2 |
| full_90f | 1x1 | 281.3 | 126688 | 11324 | 28304 | 138011 / 171664 | 1238.5 / 2084 | 72483 | 755.3 |
| full_90f | 2x1-lf0 | 281.3 | 126688 | 11325 | 28304 | 138013 / 171664 | 1239.6 / 2080 | 72511 | 756.2 |
| full_90f | 2x2-lf0 | 281.3 | 126688 | 11336 | 28448 | 138024 / 171808 | 1241.5 / 2080 | 72554 | 757.8 |

Max SATD 171.808 giảm 76,03% so với mốc 716.800 của #28. Max TU 2.084 nằm trong ngân sách 2.272. PedestrianArea QP 22 ở 2×2 LF0 đạt 28.448 mẫu late SATD/CTU. Mốc quan sát 28.304 của #31 chỉ bao phủ 1×1 và 2×1. Cả hai số đều là quan sát trên tập đo.

### Dữ liệu tái lập

[JSON #32](data/issue-32-results.json) lưu kết quả Fast hai tập, hash, bộ đếm và đường cong HM 20.0 đã dùng. [JSON Gen 2](data/gen2-baseline-full90f-results.json) cung cấp các đường cong còn lại. Để tính lại từng cặp, ghép bốn dòng cùng clip và tile với bốn dòng anchor theo QP, gọi `compute_bdrate_vs_anchor(..., round_digits=None)` trong [benchmark_edabk.py](../../test/benchmark_edabk.py), sau đó lấy trung bình bốn clip. Để chạy lại trên Cloud, dùng workflow `benchmark-full90f.yml` tại `f49d198` với `modes=fast`, `configs=1x1,2x1-lf0,2x2-lf0`, `qps=22,27,32,37`, `presets=medium,slow`, `enable_stats=true` và anchor mặc định.
