# Issue 17 — Đo bitrate theo VMAF, SSIM và tải Transform/Quant

## Kết quả trên bốn clip, mỗi clip 90 frame

**Tắt đồng thời SAO và TransformSkip (TS) giúp giảm trung bình 6,03% bitrate ở cùng VMAF.** Ở cùng SSIM, mức thay đổi trung bình gần 0. Ở cùng PSNR-Y, bitrate tăng 0,78%. Tất cả kết quả đến từ mô hình C++ All-Intra, chưa đo hiệu năng hoặc chất lượng trên board.

Hai cấu hình đều dùng `--mode=fast`, hai tile 2×1, mỗi tile một slice độc lập và tắt WPP. Mốc so sánh `fast-2x1-slices` bật cả SAO và TS. Cấu hình thử `fast-2x1-slices-no-sao-no-ts` tắt cả hai bằng `--SAO=0 --TransformSkip=0`. Bảng ghi **BD-rate (%)** tại cùng chất lượng, tính từ QP 22, 27, 32, 37. Dấu âm biểu thị tiết kiệm bitrate. Mỗi clip có trọng số như nhau khi tính trung bình từ số chưa làm tròn.

| Clip | Theo VMAF | Theo SSIM | Theo PSNR-Y |
|:---|---:|---:|---:|
| FourPeople | −4,8784 | +0,2630 | +0,8659 |
| KristenAndSara | −4,9288 | −0,4341 | +0,4796 |
| PedestrianArea | −5,8649 | −0,0300 | +1,1410 |
| Tractor | −8,4567 | +0,1498 | +0,6520 |
| **Trung bình** | **−6,0322** | **−0,0128** | **+0,7846** |

**Ở QP 32 cố định**, bitrate thực giảm trung bình 0,815%. Các cột chất lượng bên dưới là hiệu giữa điểm của cấu hình thử và mốc so sánh. Cả bốn clip đều có VMAF cao hơn, SSIM và PSNR-Y thấp hơn một chút.

| Clip | Δ bitrate (%) | Δ VMAF | Δ SSIM | Δ PSNR-Y (dB) |
|:---|---:|---:|---:|---:|
| FourPeople | −0,788 | +0,478 | −0,000181 | −0,107 |
| KristenAndSara | −1,250 | +0,362 | −0,000140 | −0,096 |
| PedestrianArea | −0,945 | +0,545 | −0,000149 | −0,079 |
| Tractor | −0,275 | +0,235 | −0,000068 | −0,048 |
| **Trung bình** | **−0,815** | **+0,405** | **−0,0001345** | **−0,083** |

Tractor có VMAF trên 99,90 ở cả QP 22 và 27 cho hai cấu hình. Gần trần 100, phép biến đổi log làm kết quả nhạy với sai khác nhỏ. Nếu bỏ riêng Tractor để kiểm tra độ nhạy, ba clip còn lại có BD-rate trung bình theo VMAF là −5,22%. Trên đủ bốn clip, 9 frame đầu cho −3,44% và 90 frame cho −6,03%. Chỉ có hai cấu hình được đo trên 90 frame nên chưa thể tách riêng tác động của SAO và TS trên toàn clip hay kết luận so với `exact`.

## Khảo sát 7 cấu hình trên 9 frame đầu mỗi clip

Đề xuất kiểm tra đường phát sớm với **hai tile, mỗi tile một slice độc lập**. So với hai tile chung slice, thay đổi này chỉ làm tăng trung bình **0,03%** bitrate theo VMAF và **0,02%** theo SSIM trên bốn đoạn thử. Khi tắt WPP, bộ ghi header không cần chờ kích thước substream của tile kia. Muốn đo độ trễ thực vẫn phải triển khai đường xuất byte ngay từ CTU đầu theo [mục tiêu thiết kế](../DESIGN_TARGETS.md).

[Cấu hình thử nghiệm ZCU104](../../fpga/zcu104/fast-2x1.cfg) giữ SAO và tắt TransformSkip (TS) để giảm số TU phải xét. Trong [công cụ đo](../../sim/metrics/quality.py), cấu hình này tương ứng với `fast-2x1-slices-no-ts`. Thêm `--SAO=0` để chạy cấu hình tắt cả hai công cụ trong phép đo 90 frame ở trên. Nếu ưu tiên PSNR-Y, nên thử cấu hình giữ SAO. Đã kiểm tra cả hai cách gọi dùng tệp cấu hình và truyền từng cờ CLI trên FourPeople QP 32, thu được cùng bitstream và ảnh tái tạo khi bật hoặc tắt SAO tương ứng.

```bash
build-integration/bin/EncApp -c cfg/encoder_intra_main.cfg -c fpga/zcu104/fast-2x1.cfg \
    -i build-metrics/FourPeople_720p60_9f.yuv -wdt 1280 -hgt 720 -fr 60 -f 9 -q 32 \
    --ConformanceWindowMode=1 --mode=fast -b build-metrics/profile.hevc -o build-metrics/profile.yuv
```

Bảng dưới ghi BD-rate (%) so với `exact` một tile. Tất cả cấu hình trong bảng đều bật TS và SAO để tách ảnh hưởng của tile và slice. Mỗi ô lần lượt là **VMAF / SSIM / PSNR-Y**. Trung bình cộng tính trên kết quả chưa làm tròn của từng clip, mỗi clip có cùng trọng số.

| Clip | Fast 1×1 | Fast 2×1 chung slice | Fast 2×1 tách slice |
|:---|---:|---:|---:|
| FourPeople | +2,94 / +5,79 / +4,94 | +3,48 / +6,11 / +5,30 | +3,50 / +6,13 / +5,32 |
| KristenAndSara | +3,50 / +5,45 / +5,10 | +4,54 / +6,36 / +5,99 | +4,58 / +6,40 / +6,03 |
| PedestrianArea | +3,32 / +5,27 / +4,70 | +3,54 / +5,39 / +4,98 | +3,57 / +5,42 / +5,01 |
| Tractor | +0,43 / +2,20 / +1,67 | +0,32 / +2,43 / +1,98 | +0,33 / +2,43 / +1,99 |
| **Trung bình** | **+2,55 / +4,68 / +4,10** | **+2,97 / +5,07 / +4,56** | **+3,00 / +5,10 / +4,59** |

Bảng sau ghi các điểm đo ở QP 32 với cấu hình 2×1 tách slice, bật SAO và TS.

| Clip | kbit/s | VMAF | SSIM | PSNR-Y (dB) |
|:---|---:|---:|---:|---:|
| FourPeople | 11.859,2 | 88,626 | 0,989429 | 38,255 |
| KristenAndSara | 8.280,1 | 89,781 | 0,987799 | 39,441 |
| PedestrianArea | 4.701,7 | 94,632 | 0,991390 | 40,101 |
| Tractor | 13.099,3 | 98,421 | 0,992154 | 37,719 |

### Đánh đổi khi tắt TransformSkip hoặc SAO trên 9 frame

Mốc so sánh trực tiếp là `fast-2x1-slices` ở bảng trên. Bảng giữ thứ tự **BD-rate (%) theo VMAF / SSIM / PSNR-Y**. Hai cột đầu tắt riêng từng công cụ. Cột cuối tắt cả TS và SAO.

| Clip | `--TransformSkip=0` | `--SAO=0` | Tắt cả hai |
|:---|---:|---:|---:|
| FourPeople | +0,08 / −0,04 / −0,14 | −4,78 / +0,49 / +1,10 | −4,58 / +0,39 / +0,91 |
| KristenAndSara | −0,34 / −0,38 / −0,23 | −4,44 / −0,12 / +0,76 | −4,80 / −0,52 / +0,52 |
| PedestrianArea | −0,10 / +0,05 / −0,12 | −4,08 / +0,24 / +1,24 | −4,05 / +0,27 / +1,07 |
| Tractor | +1,88 / +0,15 / −0,01 | −1,66 / +0,10 / +0,64 | −0,31 / +0,24 / +0,61 |
| **Trung bình** | **+0,38 / −0,05 / −0,12** | **−3,74 / +0,18 / +0,93** | **−3,44 / +0,09 / +0,78** |

Tắt riêng SAO giúp giảm bitrate ở cùng VMAF trên cả bốn clip, đồng thời tăng bitrate ở cùng PSNR-Y. Tắt cả hai công cụ giúp tiết kiệm bitrate ở cùng VMAF từ 0,31% đến 4,80%, tùy clip. Khi **so trực tiếp với `exact` một tile** trên từng clip rồi lấy trung bình, cấu hình ZCU104 giữ SAO, tắt TS cho **+3,38 / +5,04 / +4,45%**. Tắt cả hai cho **−0,59 / +5,19 / +5,40%**. Các giá trị này được tính lại từ đường cong từng cặp, không cộng các mức BD-rate.

### Tải TQ ở QP 32 trên 9 frame, SAO bật

Mỗi ô có hai giá trị dùng thứ tự **TS bật → TS tắt**. Bộ đếm TU tính cả các ứng viên bị loại trong tìm kiếm mode. [FixedPointQuant](../../source/Lib/CommonLib/FixedPointQuant.cpp) chỉ tăng bộ đếm RDOQ sau khi vượt qua bước kiểm tra hệ số toàn 0.

| Clip | TU/CTU trung bình | Thay đổi | Max TU/CTU | Mẫu vào TQ/CTU trung bình | Thay đổi |
|:---|---:|---:|---:|---:|---:|
| FourPeople | 1.025,59 → 819,95 | −20,05% | 2.032 → 1.504 | 66.833 → 63.572 | −4,88% |
| KristenAndSara | 774,88 → 631,01 | −18,57% | 2.036 → 1.504 | 58.786 → 56.493 | −3,90% |
| PedestrianArea | 872,84 → 721,06 | −17,39% | 2.016 → 1.504 | 64.303 → 61.897 | −3,74% |
| Tractor | 1.572,21 → 1.209,70 | −23,06% | 2.028 → 1.504 | 81.500 → 75.710 | −7,10% |

Khi TS đã tắt, tắt thêm SAO cho cùng số đếm TQ ở cả bốn clip. **Tắt TS giảm 17,39–23,06% số TU thử** nhưng chỉ giảm 3,74–7,10% số mẫu vì phần lớn lượt được cắt là khối 4×4. Cấu hình này phù hợp để thử giảm tải trên clip tự nhiên. Cần kiểm tra riêng chữ, đồ họa và nội dung màn hình trước khi thay đổi mặc định.

**Giới hạn thông lượng** vẫn nằm ở đường TQ. Nếu toàn bộ TU thử đều đi qua [hevc_tq_top](../../rtl/transform/hevc_tq_top.sv), riêng nạp mẫu với TS tắt và một lane nhận một mẫu/chu kỳ đã cần trung bình 56.493–75.710 chu kỳ/CTU. Với ngân sách 2.500 chu kỳ/CTU, cần tổng cộng ít nhất 23–31 mẫu/chu kỳ mỗi nhân, ngay cả khi bỏ qua thời gian tính toán và chờ. Bốn lane, mỗi lane một mẫu/chu kỳ, vẫn thiếu băng thông. Cần cắt số mẫu phải xét, mở rộng số mẫu mỗi chu kỳ và chồng lấp các TU. Đây là cận dưới theo số mẫu của mô hình C++, chưa phải số chu kỳ đo trên nhân Tile.

## Phạm vi và giới hạn

**HM 20.0 (`ecca89f`) giải mã khớp từng byte với ảnh tái tạo trong 32/32 ca 90 frame và 112/112 ca 9 frame.** Mỗi ca là một tổ hợp clip, độ dài, QP và cấu hình. Chỉ đếm một lần các ca được dùng lại làm mốc. [CSV gồm 144 điểm đo](data/issue-17-quality.csv) lưu số byte Annex-B, bitrate (kbit/s), điểm chất lượng và kết quả xác minh HM. Các cột bộ đếm từ `ctus` tới `rdoq_calls` để trống nếu không đo. Các ca 90 frame không bật bộ đếm.

Để chốt cấu hình cho FPGA, cần so sánh thêm từng công cụ riêng biệt trên 90 frame, bổ sung nội dung màn hình và tăng mật độ QP giữa 22–37, đặc biệt khi VMAF gần 100 hoặc chênh lệch nhỏ. Phép đo hiện tại chưa đánh giá tốc độ mã hóa hay công suất.

Phép đo dùng `EncApp` tại `949fc9c`, Release C++17 GCC 13.3.0, `cfg/encoder_intra_main.cfg`, `ConformanceWindowMode=1`, All-Intra Main 8-bit 4:2:0. Bản đo chất lượng tắt bộ đếm. Bản lấy tải phần cứng bật `EDABK_ENABLE_BENCH_COUNTERS` trong thư mục build khác. Đây là số đo của mô hình C++ để chọn cấu hình cho FPGA. RTL khớp từng byte với một cấu hình sẽ giữ nguyên bitrate và chất lượng của cấu hình đó.

Dùng 90 frame và 9 frame đầu của cùng bốn clip trong [datasets-full90f](https://github.com/ngvanhoi/edabk-hevc/releases/tag/datasets-full90f), tại QP 22, 27, 32, 37. Đã đối chiếu SHA-256 YUV 90 frame với [manifest CI](../../.github/workflows/benchmark-full90f.yml). Hai clip hội thoại dùng 1280×720, 60 fps. PedestrianArea và Tractor dùng 1920×1080, 25 fps. Đo ở kích thước gốc bằng [libvmaf CLI v3.0.0](https://github.com/Netflix/vmaf/releases/tag/v3.0.0), bản `17a67b2`, mô hình `vmaf_v0.6.1`. Điểm VMAF, SSIM (`float_ssim`) và PSNR-Y lấy trung bình theo frame. Đếm toàn bộ byte Annex-B, kể cả header, nhân với 8 và chia cho thời lượng clip.

[quality.py](../../sim/metrics/quality.py) tích phân log bitrate theo chất lượng bằng nội suy Akima trên miền giao của từng cặp đường cong. Theo [Herglotz và cộng sự, IEEE TIP 2024](https://pubmed.ncbi.nlm.nih.gov/38231816/), dùng `−10 log10(1 − VMAF/100)` và `−10 log10(1 − SSIM)` để xử lý vùng gần bão hòa. PSNR-Y giữ đơn vị dB. BD-rate âm nghĩa là tiết kiệm bitrate ở cùng chất lượng. Báo `null` khi có dưới 4 điểm, điểm chạm trần, đường cong không tăng nghiêm ngặt hoặc không có miền giao. Kết quả BD-PSNR-Y có thể khác [benchmark chuẩn](../../test/benchmark_edabk.py) do cách gộp PSNR và nội suy.

## Tái lập

Từ gốc repo, dùng Bash trên Linux, Python 3.12, FFmpeg 6.1.1, GitHub CLI và đặt `HM_DECODER` trỏ tới `TAppDecoderStatic` HM 20.0. Tải CLI libvmaf Linux x86-64 từ release đã dẫn. CLI, dữ liệu và kết quả JSON được lưu trong thư mục build.

```bash
set -e
mkdir -p build-metrics/full
cmake -S . -B build-integration -G Ninja -DCMAKE_BUILD_TYPE=Release -DEDABK_ENABLE_BENCH_COUNTERS=OFF
cmake --build build-integration --target EncApp -j4
cmake -S . -B build-metrics/stats -G Ninja -DCMAKE_BUILD_TYPE=Release -DEDABK_ENABLE_BENCH_COUNTERS=ON
cmake --build build-metrics/stats --target EncApp -j4
python3 -m pip install --target build-metrics/deps scipy==1.15.3 numpy==2.2.6
export PYTHONPATH=build-metrics/deps OPENBLAS_NUM_THREADS=1
python3 -m unittest discover -s sim/metrics
gh release download v3.0.0 --repo Netflix/vmaf --pattern vmaf --dir build-metrics --skip-existing
echo 'cf36d5c2abf61d3492aaff585a2af74c9782dd06b6e791b4b979ebf1bd39e329  build-metrics/vmaf' | sha256sum -c -
chmod u+x build-metrics/vmaf
for clip in FourPeople_720p60 KristenAndSara_720p60 PedestrianArea_1080p25 Tractor_1080p25
do
    gh release download datasets-full90f --repo ngvanhoi/edabk-hevc --pattern "$clip.ffv1.mkv" --dir build-metrics --skip-existing
    full="build-metrics/full/$clip.yuv"
    if [[ ! -e "$full" ]]; then
        ffmpeg -v error -i "build-metrics/$clip.ffv1.mkv" -frames:v 90 -pix_fmt yuv420p "$full"
    fi
    hash90=$(awk -v name="$clip" '$2 == "name:" && $3 == name {found=1} found && $1 == "sha256:" {print $2; exit}' .github/workflows/benchmark-full90f.yml)
    echo "$hash90  $full" | sha256sum -c -
    if [[ ! -e "build-metrics/${clip}_9f.yuv" ]]; then
        head -c "$(( $(stat -c%s "$full") / 10 ))" "$full" > "build-metrics/${clip}_9f.yuv"
    fi
    case "$clip" in
        FourPeople*) hash=d0a4c70036370253bf1b47430ec4344b64f8ae9e4aaf75b19cde95e1d960895b ;;
        KristenAndSara*) hash=8807a43afed170a08c7d08fb551bb016bc3d16287df8dce9bfa3321d433c182f ;;
        PedestrianArea*) hash=cd6eeb4d7b2591448fe0b81b942c2db0141c0307b4735ca292cc8e4f45e55a74 ;;
        Tractor*) hash=22b7c4c44c8c784d2b4cdda7b0d682fb55bc04788f80b7681ef027eee6f05d39 ;;
    esac
    echo "$hash  build-metrics/${clip}_9f.yuv" | sha256sum -c -
    case "$clip" in
        *720p60) size=(--width 1280 --height 720 --fps 60) ;;
        *1080p25) size=(--width 1920 --height 1080 --fps 25) ;;
    esac
    common=("${size[@]}" --encoder build-integration/bin/EncApp --vmaf build-metrics/vmaf
            --hm-decoder "${HM_DECODER:?}" --jobs 4 --qps 22 27 32 37)
    python3 sim/metrics/quality.py "$full" "${common[@]}" \
        --configs fast-2x1-slices fast-2x1-slices-no-sao-no-ts > "build-metrics/full/$clip.json"
    args=("build-metrics/${clip}_9f.yuv" "${common[@]}")
    python3 sim/metrics/quality.py "${args[@]}" --configs exact fast fast-2x1 fast-2x1-slices fast-2x1-slices-no-sao > "build-metrics/$clip.json"
    python3 sim/metrics/quality.py "${args[@]}" --stats-encoder build-metrics/stats/bin/EncApp \
        --configs fast-2x1-slices fast-2x1-slices-no-ts > "build-metrics/$clip-ts.json"
    python3 sim/metrics/quality.py "${args[@]}" --stats-encoder build-metrics/stats/bin/EncApp \
        --configs fast-2x1-slices fast-2x1-slices-no-sao-no-ts > "build-metrics/$clip-both.json"
done
```

Bốn tệp `build-metrics/full/*.json` chứa kết quả 90 frame. Các tệp `build-metrics/*.json` chứa kết quả 9 frame. Kết quả JSON lưu số đo từng QP, SHA-256 clip, BD-rate theo cấu hình đầu tiên và giữa các cấu hình liên tiếp. Bỏ `--hm-decoder` sẽ bỏ qua đối chiếu decoder. Với `--stats-encoder`, chạy lại QP 32 và yêu cầu cùng bitstream với bản tắt bộ đếm.
