## Tóm tắt & Issue liên kết
- **Issue:** Closes #
- **Loại thay đổi:** `[ ] C++ --mode=exact` · `[ ] C++ --mode=fast` · `[ ] RTL / FPGA` · `[ ] Docs / CI`
- **Phạm vi thay đổi chính:**
  -

## Kiểm chứng PR C++ (`VER-01` — bỏ qua nếu chỉ là PR Docs/RTL thuần)
- [ ] Release `ctest` (`ModelTests` + `CliIoRegression`) PASS 100%
- [ ] Debug `ASan/UBSan` PASS 100% (bao gồm ca biên `QP = 0` và `QP = 51`)
- [ ] `--mode=exact` qua `verify_standalone_all_intra.py` (`6/6`) và `verify_hm_matrix.py` (`218/218`)
- [ ] `--mode=fast` giải mã bằng HM 20.0 `TAppDecoderStatic` khớp 100% từng byte `rec.yuv`
- [ ] Bảo toàn `HW-01`/`HW-02` (`0` heap hot-path, `0` đệ quy, `0` `float`/`double`, `0` CABAC trong RDO/SAO)
- [ ] Báo cáo đo đạc lưu tại `docs/reports/` (nếu thay đổi thuật toán/hiệu năng)

## Kiểm chứng PR RTL / FPGA (`VER-02` — bỏ qua nếu là PR C++ thuần)
- [ ] Tag Golden Model đối chiếu: `gen1-golden-model` / `gen2-all-intra-ip`
- [ ] Cosim Verilator / Vivado khớp 100% từng byte/hệ số với golden test vector (gồm backpressure `tready = 0/1`)
- [ ] Đính kèm báo cáo Vivado ZCU104 (`Fmax`, `LUT`, `DSP`, `BRAM`, `URAM`, `cycles/CTU`)
- [ ] *(Nếu là PR ghép nhân Tile / hệ thống)* Bitstream giải mã bằng `TAppDecoderStatic` khớp 100% `rec.yuv`

## Vệ sinh & Ranh giới sở hữu
- [ ] Chỉ sửa các tệp thuộc phạm vi Issue (không sửa ngược vùng bảo vệ ngoài phạm vi)
- [ ] Không chứa đường dẫn máy cục bộ (`/home/...`, `/tmp/...`) hay tệp tạm/build
