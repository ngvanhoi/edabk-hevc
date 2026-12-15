# Tự kiểm tra CABAC và TQ trên ZCU104

Thiết kế `zcu104_bist` chạy độc lập trên PL của `xczu7ev-ffvc1156-2-e`. ROM cấp dữ liệu đã biết cho hai khối chạy song song. Thiết kế này dùng để kiểm tra phần cứng trước khi tích hợp Tile, không có cổng nhận video, PS, DDR hay DMA. Không cần firmware.

## Tạo bitstream

Dùng Vivado 2024.2, XSim, tag `gen2-all-intra-ip`, CMake, Python 3 và C++17. Nạp môi trường Vivado và đặt `HM_DECODER` trỏ tới `TAppDecoderStatic` HM 20.0. Chạy trong Bash từ gốc repo. Dùng thư mục build riêng cho mỗi lần đo để tránh dùng nhầm bitstream cũ.

```bash
set -euo pipefail
python3 sim/rtl/run.py --golden gen2-all-intra-ip --blocks cabac tq \
  --build build-gen2-xsim --seeds 0 --hm-decoder "${HM_DECODER:?}"
python3 fpga/zcu104/bist_vectors.py build-gen2-xsim/replay-64x64-qp32 build-board
(
  cd build-board
  xvlog --sv -i . -i ../rtl/cabac -i ../rtl/common -i ../rtl/transform \
    ../sim/rtl/tb_bist.sv ../sim/rtl/tb_zcu104_bist.sv \
    ../fpga/zcu104/{hevc_bist,zcu104_bist}.sv ../rtl/cabac/*.sv ../rtl/transform/*.sv \
    "$XILINX_VIVADO/data/verilog/src/glbl.v"
  xelab --timescale 1ns/1ps tb_bist -s test_bist
  xsim test_bist -runall | tee core.log
  grep '^PASS BIST' core.log
  xelab -L unisims_ver -L secureip --timescale 1ns/1ps tb_zcu104_bist glbl -s board_check
  xsim board_check -runall | tee board.log
  grep '^PASS ZCU104' board.log
  vivado -mode batch -source ../fpga/zcu104/build_bist.tcl -tclargs 250
  sha256sum zcu104_bist_250.bit
)
```

[bist_vectors.py](bist_vectors.py) giữ một TU cho mỗi tổ hợp quan sát được của kích thước, thành phần, TransformSkip, DST và cờ tổng trị tuyệt đối khác 0. Từ ca 64×64 QP 32, bộ thử chọn 17 TU với 2.144 mẫu đầu vào. [hevc_bist.sv](hevc_bist.sv) so từng level, tổng trị tuyệt đối trước SDH, từng residual và các cờ kết thúc. CABAC nhận độc lập 6.619 lệnh từ cây CTU đã chốt và so 1.426 byte cùng cờ kết thúc. Ghi nhận lỗi dữ liệu, lỗi giao thức và quá thời gian sau 2²⁰ chu kỳ.

[build_bist.tcl](build_bist.tcl) chấp nhận 250 hoặc 200 MHz. Sau route, script kiểm tra slack setup và hold rồi [mô phỏng netlist chức năng bằng XSim](verify_bist.tcl) trong thư mục riêng. Chỉ xuất `.bit` khi testbench báo cả hai khối đạt. Xem `*_timing.rpt`, `*_util.rpt`, `*_route.rpt`, `*_drc.rpt` và `*_postroute/gate.log`. Mô phỏng này dùng các primitive sau route, không có trễ SDF. Chạy lại từ ROM khi thay RTL hoặc vector.

## Kiểm tra phát hiện lỗi

Thử thay lần lượt byte đầu của payload và level đầu của TU 32×32. Dùng bản sao trong thư mục riêng. Lệnh dưới đây áp dụng cho bộ vector 64×64 QP 32 đã tạo ở trên và Verilator 5.020.

```bash
(
  set -euo pipefail
  mkdir build-bist-negative
  cp build-board/*.mem build-board/bist_sizes.svh build-bist-negative/
  cd build-bist-negative
  verilator --binary --timing --top-module tb_bist -j 2 \
    -I. -I../rtl/common -I../rtl/transform -I../rtl/cabac \
    ../sim/rtl/tb_bist.sv ../fpga/zcu104/hevc_bist.sv ../rtl/cabac/*.sv ../rtl/transform/*.sv
  ./obj_dir/Vtb_bist
  sed -i '1s/.*/100/' payload.mem
  ./obj_dir/Vtb_bist +EXPECT_ERROR
  cp ../build-board/payload.mem .
  sed -i '1s/.*/00000/' level.mem
  ./obj_dir/Vtb_bist +EXPECT_TQ_ERROR
)
```

## Thử trên bo

1. Kiểm tra đúng ZCU104 và nguồn clock vi sai `CLK_300` ở 300 MHz. [XDC](bist.xdc) dùng AH18/AH17, DIFF_SSTL12 và LED active-high D5/D6/A5/B5, LVCMOS33 theo [bảng chân của Xilinx](https://github.com/Xilinx/XilinxBoardStore/blob/2022.2/boards/Xilinx/zcu104/1.1/part0_pins.xml) và [mô tả giao diện](https://github.com/Xilinx/XilinxBoardStore/blob/2022.2/boards/Xilinx/zcu104/1.1/board.xml). MMCM tạo clock lõi theo hệ số 10/(3 × 4) cho 250 MHz.
2. Khi có bo, dùng Vivado Hardware Manager, kết nối JTAG, chọn đúng thiết bị ZU7EV và dùng **Program Device** với bitstream vừa tạo. Thao tác nạp thay cấu hình PL đang chạy. Không cần ghi flash.
3. Sau khi khóa clock, chờ ít nhất một giây để quan sát LED. Khi đạt, LED0 nhấp nháy, LED1 và LED2 sáng ổn định, LED3 tắt. Nạp lại để chạy lại.

| LED | Chân | Ý nghĩa |
|---|---|---|
| 0 | D5 | Bit 26 của bộ đếm clock lõi, khoảng 1,86 Hz ở 250 MHz |
| 1 | D6 | TQ khớp toàn bộ mẫu đã chọn |
| 2 | A5 | CABAC khớp toàn bộ payload |
| 3 | B5 | Có lỗi hoặc hết thời gian, giữ trạng thái đến reset |

Nếu LED0 không đổi, kiểm tra đúng thiết bị, clock và bitstream trước khi đọc kết quả. LED3 sáng luôn có nghĩa là phép thử thất bại. Chỉ báo trên LED thể hiện so sánh với các vector trong ROM. Xem [phạm vi và kết quả](../../docs/reports/issue-16-17-zcu104.md) để phân biệt với mô phỏng encoder trên máy.
