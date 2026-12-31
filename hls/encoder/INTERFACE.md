# Giao diện PS, PL và DDR của bộ mã hóa All-Intra

Đề xuất v1 cho [#15](https://github.com/ngvanhoi/edabk-hevc/issues/15), chờ duyệt chung. Đã có IP chuyển hình chữ nhật, hàm điều khiển MMIO và mã C kiểm tra descriptor, quản lý phiên và ghép dữ liệu. Chưa có bộ đọc descriptor trên PL. ARM giữ bảng này và lập trình từng lượt chuyển. Mỗi cổng có một chủ sở hữu.

## M2.2 từ bảng PreAnalysis tới quyết định CU

Hai giao diện sau dùng chung quy ước bắt tay ở cạnh lên, reset đồng bộ mức thấp. Chúng được kiểm tra riêng. Bộ điều khiển thử TU ở giữa vẫn nằm trên host.

| Khối | Cách cấp dữ liệu | Kết quả |
|---|---|---|
| [rmd_table](blocks/decision/rmd_table.sv) | Nối `table_we = table_r_we0 && table_r_ce0` của PreAnalysis, cùng địa chỉ và dữ liệu. Ghi xong bảng rồi mới gửi `request && ready`. | `valid && accept` trả 3 MPM và `count` mode. Mỗi giá trị rộng 6 bit, phần tử đầu ở bit thấp. |
| [cu_commit](blocks/decision/cu_commit.sv) | Gửi kích thước khung, nhận đủ 259 từ biên của từng CTU, rồi gửi `job_valid && job_ready`. Bộ nhớ đầu vào đọc đồng bộ sau 1 chu kỳ. | Ghi 85 quyết định vào `tree`. `result_valid` báo chi phí gốc trước sửa bin trong 1 chu kỳ. Pixel qua `out_valid && out_ready` và bộ nhớ biên cùng lúc. |

`rmd_table` lưu 341 dòng × 13 từ. 341 từ cuối bảng 4.774 từ dành cho cờ bỏ chia CU và TransformSkip, cần tách riêng cho bộ điều khiển. Mỗi yêu cầu mang `slot` theo thứ tự 64, 32, 16, 8, 4 rồi theo hàng, cạnh PU, QP, mode trái và trên có dấu (−1 nếu thiếu), ba SATD bổ sung theo MPM và hai giá bit Q15. Không ghi đè bảng khi còn yêu cầu đang chạy.

`cu_commit` hỗ trợ khung 4:2:0 8 bit có chiều rộng và cao chia hết cho 8. Gốc Y/Cb/Cr chiếm 1.536 từ 32 bit, mỗi từ 4 pixel từ thấp lên cao. Bước hàng Y là 16 từ và Cb/Cr là 8. Năm vùng tái tạo cùng kích thước chứa bốn mức 2Nx2N và một phương án NxN của CU 8. Giữ dữ liệu tới `result_valid`. [cu_search.h](blocks/decision/cu_search.h) quy định vị trí nút, cờ đầu vào và quyết định. Hai nửa 32 bit của `rates` lần lượt là 2Nx2N và NxN, của `syntax` là giữ và chia, đều dùng Q15. Cây có cả nhánh đã thử rồi bỏ. Chỉ đi xuống nút có cờ `Split` khi lấy cây thắng.

Nếu `repair_required` bật, host gửi trọn CTU đã sửa bằng `repair_valid/ready/data/last`. Không chuyển pixel chưa sửa. Cả hai đường xuất Y rồi Cb, Cr theo hàng đã cắt mép, kèm `out_last` ở từ cuối. Khi có `error`, reset và bắt đầu lại từ đầu khung.

## Kênh chọn cây CU của một Tile

[partition_axis.sv](blocks/decision/partition_axis.sv) dùng một clock, reset đồng bộ mức thấp và nhận dữ liệu ở cạnh lên có cả `TVALID` lẫn `TREADY`. Giữ nguyên dữ liệu và `TLAST` khi chờ. Reset hủy các gói đang xử lý. Sau reset, nguồn gửi lại từ đầu CTU. Đây là giao diện nội bộ PL trước bước kiểm tra giới hạn bin.

Mỗi CTU có 85 từ vào 192 bit, xếp lần lượt theo các mức 64, 32, 16 và 8 pixel. Trong một mức xếp theo hàng, kể cả vị trí nằm ngoài ảnh. Ví dụ, từ số 0 chứa chi phí của CU gốc và kích thước vùng hợp lệ.

| Bit đầu vào | Ý nghĩa |
|---|---|
| 63..0 và 127..64 | Chi phí bit dạng phân số và tổng bình phương sai số của phương án giữ CU |
| 159..128 | Chi phí báo chia CU theo cùng đơn vị bit phân số |
| 160 và 161 | Bỏ xét chia CU và cờ chia PU NxN |
| 168..162 và 175..169 | Chiều rộng và chiều cao tại từ 0, bội 8 trong khoảng 8–64 |
| 181..176 | QP 0–51 tại từ 0. Ghi 0 cho các bit dự phòng |

Nguồn đặt `TLAST` ở từ 84 khi đếm từ 0. Sai kích thước, QP hoặc độ dài làm `packet_error` lên một nhịp, gói lỗi không có kết quả. Nếu thiếu dấu kết thúc thì bộ nhận bỏ dữ liệu cho tới `TLAST` hoặc reset. Các chi phí và cờ phải có cùng ngữ cảnh với model.

Mỗi từ ra 160 bit mang một TU. Các byte thấp lần lượt chứa x, y, cạnh và chỉ số CU. Bit 95..32 và 159..96 lặp lại tổng chi phí bit và sai số của CTU. `TLAST` đánh dấu TU cuối. Bộ nhớ đầu vào cho phép nạp CTU kế trong lúc trả kết quả trước. Mạch chờ nhận hết kết quả cũ mới chạy chọn cây kế tiếp.

## Thanh ghi AXI4-Lite của transfer

Địa chỉ byte tương đối từ base của từng IP, đọc/ghi 32 bit little-endian. Địa chỉ vật lý khi tích hợp do Address Editor cấp. Dùng polling, tắt ngắt và auto-restart.

| Offset | Quyền | Nội dung |
|---|---|---|
| 0x00 | RW | bit 0 start, 1 done và 3 ready xóa khi đọc, 2 idle, 7 auto-restart, 9 interrupt |
| 0x04 / 0x08 / 0x0C | RW | GIE, IER, ISR theo Vitis HLS. Ghi 1 để đảo bit tương ứng trong ISR |
| 0x10 | R | bit 0 bằng 1 nếu IP chấp nhận vùng nhớ. Trạng thái này chưa phản ánh lỗi AXI |
| 0x18 / 0x1C | RW | địa chỉ byte DDR 64 bit, phần thấp trước |
| 0x24 / 0x2C | RW | capacity từ byte đầu của hình chữ nhật, stride theo byte |
| 0x34 / 0x3C | RW | chiều rộng và cao của lượt chuyển, 1–64 |
| 0x44 | RW | 0 đọc từ DDR, 1 ghi ra DDR |

[dma_status.sv](blocks/dma/dma_status.sv) theo dõi phản hồi R/B của bus 32 bit. Xóa bộ đếm khi không còn giao dịch, trước lệnh mới. Đợi truyền xong rồi kiểm tra cả hai cờ lỗi trước khi sử dụng dữ liệu. Nếu có SLVERR hoặc DECERR, bỏ dữ liệu đích. Bộ đếm đọc tính số nhịp nhận từ 32 bit gồm phần căn hàng. Bộ đếm ghi tính byte theo WSTRB kể cả khi phản hồi sau đó báo lỗi. Hiện các tín hiệu này được kiểm tra ở mô phỏng và chưa ánh xạ vào thanh ghi PS.

Kiểm tra idle trước khi ghi. Khi đọc thấy done, đọc kết quả 0x10. Xem [transfer_driver.h](blocks/dma/transfer_driver.h) và [dma_tb.sv](blocks/dma/dma_tb.sv). Địa chỉ lệnh chuyển là base + y × stride + x, trừ cùng offset khỏi capacity sau khi kiểm tra phạm vi. Vùng cục bộ stride 64 byte. Mapping bao trọn các từ bus 32 bit chạm tới, kể cả từ cuối chưa dùng hết. Clean nguồn và clean/invalidate đích trước DMA. Dùng hàng rào bộ nhớ rồi invalidate đích sau DMA trên cổng không coherent.

## Bảng mô tả frame trên ARM

[frame_driver.h](blocks/dma/frame_driver.h) dùng C11, cấu trúc 160 byte, unsigned little-endian. Offset 0, 4, 8, 12, 16 lần lượt là frame_id, width, height, QP và số cột tile. Byte 20–31 bằng 0. Tại 32, 48, 64 là Y, Cb, Cr. Tại 80, 96, 112, 128 là bốn buffer tile theo thứ tự raster. Tại 144 là AU cuối. Mỗi mục gồm địa chỉ DMA u64, capacity u32 và stride u32. Các vùng hoạt động tách biệt, base căn 64 byte, không tràn địa chỉ. Phần đệm cấp phát cho bus và cache phải thuộc cùng chủ sở hữu.

Main 8 bit 4:2:0, QP 0–51, kích thước chẵn đến 3840×2160. Làm tròn chiều dài mỗi chiều lên bội số 8 bằng lặp biên, rồi chia hai cho chroma. Đặt conformance window để cắt về ảnh hiển thị. Stride byte ≥ chiều rộng sau padding, capacity ≥ (h−1) × stride + w. Stride của Pel trong model đếm theo phần tử. Với 66×66, luma sau padding là 72×72 và bốn CTU nhận 64×64, 8×64, 64×8, 8×8. Đầu ra byte có stride 0. Từ hai cột trở lên, mỗi cột có ít nhất bốn CTU theo cấu hình model đang dùng.

Chế độ đo độ trễ có 1 slice/tile, SliceMode 3, SliceArgument 1, lọc qua biên tile tắt. PS cần tạo VPS/SPS/PPS, header slice và escape RBSP đúng một lần. Hàm edabk_append nhận các đoạn Annex B đã đóng gói theo thứ tự, tính cả header vào dung lượng. Hàm không tạo NAL. Chế độ một slice nhiều tile cần lưu kích thước từng substream để ghi entry-point và xử lý escape qua biên, hiện thuộc model. Giới hạn model 24.576 bin/CTU và mức dự phòng 16.384 byte/CTU không thay thế kiểm tra dung lượng thực tế.

Khởi tạo session bằng 0. IDLE hoặc DONE → RUNNING qua edabk_begin. Mỗi lần thử tăng attempt để loại phản hồi cũ. Đủ đoạn cuối của mọi tile mới chuyển DONE và phát hành AU. Tràn tile, tràn AU, lỗi AXI hoặc timeout đưa về DRAIN, hủy kích thước công bố, giữ mapping. Chỉ gọi edabk_quiesced khi phần cứng đã hết giao dịch, sau đó RETRY với cùng frame_id, buffer đủ lớn và khởi tạo lại context. Khi phát sớm cần đánh dấu hủy frame ở bên nhận nếu phát sinh lỗi. Kiểm thử CPU ở [test_frame.c](blocks/dma/test_frame.c). Chưa xác minh cache, reset hay ngắt trên ZCU104.

## Hai lượt thử TU song song

[tu_dispatch.sv](blocks/tq/tu_dispatch.sv) điều khiển hai bộ intra_tq độc lập. Bên cấp lệnh đặt `request_valid` và `paired`, giữ đến cạnh clock có `request_ready`. Khi nhận lệnh, `lane_start` bằng 01 cho một TU hoặc 11 cho hai TU. Mỗi bộ có cổng riêng đọc ảnh gốc, biên, bảng giá và scan. Giữ các vùng nhớ và cấu hình ổn định đến khi nhận kết quả. Mỗi bộ ghi level và pixel vào vùng riêng, cho phép dừng từng luồng độc lập.

Bộ điều khiển ghi nhận từng xung `lane_done`, giữ `result_valid` đến khi `result_ready` và không nhận lệnh mới trong thời gian chờ. Khi `error` lên cao, hủy cả nhóm và reset đồng bộ cả hai bộ cùng bộ điều khiển. Đọc kết quả bộ 0 trước bộ 1 để giữ thứ tự thử khi bằng chi phí.

Trong replay, host ghi một cờ vào `tu.pairs` cho mỗi bản ghi của `tu.vec`. Cờ 1 ghép bản ghi đó với bản ghi kế tiếp có cờ 0. Chỉ ghép hai mode luma cùng PU một lá hoặc Cb và Cr cùng node trong vòng chọn mode. TU thuộc PU luma nhiều lá, phần dư khi lẻ mode và thử Transform Skip chạy riêng. [pair_tb.sv](blocks/tq/pair_tb.sv) kiểm tra ảnh gốc và biên của hai mode luma trước khi phát lệnh. Dữ liệu đã nạp sẵn, chưa tính thời gian cấp phát vùng nhớ, nạp dữ liệu hay ghi kết quả thắng vào ảnh tham chiếu của CTU.

## Pipeline hai TU dùng chung một bộ tính

[tu_pipe.sv](blocks/tq/tu_pipe.sv) nhận cùng loại nhóm một hoặc hai TU độc lập qua `request_valid`, `request_ready` và `paired`. Giữ hai mô tả và vùng nhớ ổn định từ khi nhận lệnh tới khi `result_valid && result_ready`. Với một TU chỉ dùng slot 0. Mỗi mô tả chứa QP hiệu dụng đã ánh xạ chroma cùng các tham số dự đoán, biến đổi, scan, CBF và context đầu. Reset đồng bộ mức thấp sẽ hủy nhóm. Khi `error` lên cao, bỏ kết quả dở và reset trước khi phát lệnh mới.

- `front_slot` chọn ảnh gốc và biên dự đoán. Hai nửa RAM prediction tách theo bit này. Sau khi gửi hệ số cuối của TU đầu và ghi nhận ap_done, có thể dự đoán và biến đổi TU sau.
- `quant_slot` chọn bảng scan, nhóm và giá của TU đang lượng tử hóa. RAM đồng bộ trả dữ liệu sau một clock. Adapter nạp trước word 276–323 vào gt và 324–335 vào mag, kể cả khi hai QP liên tiếp giống nhau. Nạp xong cả hai bank và đủ hệ số mới khởi động HLS. Giao diện RAM giá bên ngoài vẫn dùng một cổng 32 bit.
- `out_slot` chọn đích của cả hai luồng level và pixel. Lưu abs_sum cùng level hợp lệ vào đúng slot. Mỗi luồng có ready và TLAST riêng. Khi level cuối bị chặn, bộ điều khiển giữ pixel trong đường nghịch đến khi đã giao level. Kết quả ra theo thứ tự 0 rồi 1. Chỉ nhận nhóm mới sau khi đã trả kết quả của toàn nhóm.

Phép đo pipeline dùng một bộ dự đoán, một Transform thuận, một RDOQ và một đường nghịch. Host vẫn xác định các cặp hợp lệ theo cùng quy tắc của tu_dispatch.

## Vector EV01

[golden.py](golden.py) dùng bản sao C++ có điểm ghi dữ liệu. Mỗi ca so sánh bitstream và reconstruction với bản gốc, chạy lại hai lần và so SHA-256 của từng file. manifest.json ghi tag, commit, kích thước, QP, số tile, hash và số bản ghi. Gen 2.1 lấy từ 8ccc66e, Gen 2.2 lấy từ 7400f1b. Không dùng lẫn vector giữa hai bản.

Mỗi file .ev bắt đầu bằng ASCII EV01 + 40 byte ASCII SHA commit. Sau đó lặp type u32, số word u32, payload với đúng số word, tất cả little-endian. Trường có dấu dùng bù hai, giá trị 64 bit ghi word thấp trước. Đọc từng byte với $fgetc rồi ghép little-endian trong SystemVerilog. Xem thêm [replay_vectors.py](replay_vectors.py).

| File, type | Payload theo thứ tự |
|---|---|
| pre, 10 | địa chỉ CTU raster, w, h, QP, stride Pel gốc, w×h luma liên tục, 341 hàng [valid, 5 hướng, 7 SATD], 85 cờ skip, riêng 2.2 thêm 256 cờ TS. Bỏ consumed, zero các ô invalid |
| rdo, 20 / 21 | G7 / late SATD riêng. x, y, cạnh PU, slot, 3 MPM, mode, SATD, bits Q15, cost Q12 u64 |
| rdo, 22 / 23 | thử luma gồm x, y, cạnh, mode, QP, ba u64 cho fracBits, distortion, cost Q16 rồi cờ cải thiện. Bản ghi thắng gồm x, y, cạnh, mode, cost u64 |
| tq, 30 | cạnh, component, QP, QP hiệu dụng, mode, TS, CBF context, absSum, sau đó mỗi mẫu raster là residual vào, level, residual nghịch |
| cu, 40 | CTU, x, y, cạnh, QP, có thử split, ba u64 cho rate/dist/cost lá, hai u64 cho rate/dist split, cờ thắng split, ba u64 kết quả. Ghi trước bước giới hạn bin |
| filter, 50 | x, y, hướng, component, strength, len, QP p/q, offset chroma, beta, tc, sau đó cửa sổ trước và sau DBF. Mỗi dòng 8 mẫu Y hoặc 4 mẫu chroma |
| filter, 51 | loại SAO, mask L/R/T/B/TL/TR/BL/BR từ bit thấp, CTU và subblock mỗi vùng x/y/w/h, 32 offset, nguồn CTU có viền 1, output subblock. Chỉ ghi khi model gọi bộ lọc |
| cabac, 60 / 61 | lệnh bin u64 theo sim/golden/cabac_trace.h, sau đó byte kỳ vọng u32 với bit 8 báo cuối packet |

Kiểm chứng theo tầng gồm kiểm tra hash và cấu trúc, chạy XSim cho pre và CABAC, so từng TU trong replay riêng, kiểm tra host và giải mã HM. Vector ghi MPM và rate từ model, chưa tách mọi trạng thái láng giềng và bộ nhớ của Full RDO thành đầu vào của một DUT độc lập. Cần bổ sung testbench tiêu thụ trực tiếp đủ sáu nhóm khi ghép nhân tile.

## Giao diện tu_tile (#66)

Mỗi TU có một từ cấu hình rồi đến dữ liệu. Chuyển từ tại cạnh lên khi cả VALID và READY bằng 1. Giữ nguyên dữ liệu và TLAST khi bị chặn. Reset đồng bộ mức thấp xóa cả hai yêu cầu đang xử lý và hiệu lực hai bảng giá. Sau reset, nạp từ bank 0 rồi luân phiên 1, 0. Giữ dual_enable ổn định trong suốt phiên.

| Bit đầu vào 80 bit | Từ cấu hình | Từ dữ liệu thứ j, đếm từ 0 |
|---|---|---|
| 2..0, 8..3 | log2(N) từ 2 đến 5, mode 0..34 | 7..0 mẫu gốc |
| 14..9, 20..15 | QP, QP hiệu dụng | 15..8 trên, 23..16 trái |
| 22..21, 24..23, 27..25 | Y/Cb/Cr, kiểu scan, CBF | 33..24 vị trí scan |
| 28, 29, 30, 31 | SDH, TransformSkip, xoay, DST | 39..34 vị trí nhóm |
| 36..32, 37, 38 | first_ctx, độc lập với TU trước, nạp bảng giá | 71..40 giá |

Ghi 0 vào phần không dùng. Số phần tử hợp lệ cho mẫu gốc, mỗi biên, scan, nhóm và giá lần lượt là N², 2N+1, N², N²/16 và 512 nếu nạp giá. Gửi đủ độ dài lớn nhất và chỉ đặt TLAST ở từ cuối. Mỗi bank cần nạp giá lần đầu và mỗi lần bảng của bank đó thay đổi. Sai độ dài, chưa có bảng giá hoặc trường cấu hình ngoài phạm vi kiểm tra sẽ báo error cho tới reset.

Bit 37 do nguồn xác nhận sau khi biết phụ thuộc tham chiếu. Trong phép thử, host chỉ cho phép hai dự đoán Y dùng cùng ảnh gốc và biên, hoặc Cb rồi Cr độc lập, trong cùng CTU. RTL kiểm tra thêm cỡ, QP, thành phần, DST, loại TransformSkip và ngăn ghép chồng ba TU. Đặt bit này bằng 0 khi chưa chứng minh được tính độc lập. Với dual_enable=0, vẫn có thể nạp trước bank còn lại.

Đầu ra theo đúng thứ tự TU, mỗi TU có N² từ 56 bit. Các bit 55..24 là absSum lặp lại, 23..8 là level có dấu và 7..0 là mẫu tái tạo. TLAST đánh dấu mẫu cuối. Hai bank giữ dữ liệu đến khi phía nhận lấy mẫu cuối tương ứng.

## Điều phối CTU và tham chiếu giữa các CTU (#76)

`ctu_refs.sv` xử lý một Tile độc lập, theo thứ tự từ trái qua phải rồi xuống hàng. Tất cả các kênh dùng chung clock. Tại cạnh lên, chỉ truyền khi cả valid và ready bằng 1. Nguồn giữ dữ liệu khi chờ. Reset đồng bộ `rst_n=0` hủy khung đang xử lý. Sau reset phải gửi lại từ CTU đầu. Không cần xóa RAM vì cờ khả dụng chặn dữ liệu cũ.

1. Khi `frame_valid && frame_ready`, nhận chiều rộng và cao **vùng mã hóa** theo mẫu Y. Cả hai là số chẵn trong 2–4096, ảnh 4:2:0 8-bit. Đây là giới hạn bộ nhớ của khối. Cấu hình encoder còn phải hợp lệ theo model. Tọa độ `ctu_x/y` và kích thước `ctu_w/h` đã cắt ở biên có hiệu lực từ `ref_valid` đầu tiên tới `ctu_done`.
2. Mỗi lần thử CTU xuất 259 từ. `ref_comp` lần lượt là Y, Cb và Cr. Với N lần lượt 64, 32, 32, `ref_index` chạy từ 0 tới 2N. Chỉ số 0 lặp mẫu góc trên trái ở cả hai byte. Từ chỉ số 1, byte thấp là hàng trên kể cả phần mở rộng bên phải, byte cao là cột trái đến N. Bit 0 và 1 của `ref_available` báo hiệu lực tương ứng. Mẫu thiếu bằng 0, kể cả byte cao sau N. `ref_last` chỉ ở từ cuối Cr. Đây là biên của vùng làm việc trước bước điền biên dự đoán cho từng TU.
3. Nhận `rec_data` theo hàng trong từng mặt phẳng Y, Cb, Cr của CTU tái tạo trước DBF. Mỗi từ tối đa 4 pixel, pixel đầu ở bit 7..0. Hàng mới luôn bắt đầu ở byte thấp. `rec_keep` là 1, 3, 7 hoặc 15 theo số byte hợp lệ. `rec_last` chỉ ở từ cuối hàng cuối Cr. Nguồn phải sắp xếp kết quả theo hàng và chọn đúng phương án trước khi cấp. Đầu ra 56 bit từng TU của `tu_tile` cần bộ ghép riêng.
4. Sau từ cuối, `decision_valid && decision_ready` chốt `accept_ctu`. Giá trị 0 bỏ cả kết quả tạm rồi gửi lại biên cũ cùng tọa độ. Giá trị 1 cập nhật hàng và cột trong 128 nhịp rồi phát `ctu_done` một nhịp. `frame_done` lên một nhịp sau `ctu_done` cuối. Kích thước sai hoặc sai `rec_keep/rec_last` làm `error` giữ mức 1 tới reset.

Bộ đệm chỉ công bố biên của CTU đã chấp nhận. RAM lưu Y ở địa chỉ 0–4095, Cb ở 4096–6143 và Cr ở 6144–8191. Khi truyền mẫu trên thứ N, mạch giữ lại giá trị cũ làm góc cho CTU bên phải. Phần chọn và khôi phục các nhánh CU bên trong CTU, mặt nạ khả dụng theo TU và vùng nhớ cho DBF thuộc khối khác.
