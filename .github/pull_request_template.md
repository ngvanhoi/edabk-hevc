## Tóm tắt và Issue liên kết
- Issue: Closes #
- Loại thay đổi: `[ ] C++ --mode=exact` | `[ ] C++ --mode=fast` | `[ ] RTL / FPGA` | `[ ] Docs / CI`
- Phạm vi thay đổi chính:
  -

## Kiểm chứng PR C++ (`VER-01`, bỏ qua nếu chỉ sửa Docs hoặc RTL)
- [ ] Release `ctest` (`ModelTests` và `CliIoRegression`) PASS 100%
- [ ] Debug ASan/UBSan (`QP = 0` và `QP = 51`) PASS 100%
- [ ] `--mode=exact` qua `verify_standalone_all_intra.py` (6/6) và `verify_hm_matrix.py` (100% ca hợp lệ)
- [ ] `--mode=fast` giải mã bằng HM 20.0 `TAppDecoderStatic` khớp 100% từng byte `rec.yuv`
- [ ] Tuân thủ `HW-01` và `HW-02` (không cấp phát động trong vòng xử lý CTU, không đệ quy, không `float`/`double`, không gọi CABAC trong vòng RDO/SAO)
- [ ] Báo cáo đo đạc lưu tại `docs/reports/` (nếu thay đổi thuật toán hoặc hiệu năng)

## Kiểm chứng PR RTL / FPGA (`VER-02`, bỏ qua nếu chỉ sửa C++)
- [ ] Tag Golden Model đối chiếu: `gen1-golden-model` / `gen2-all-intra-ip`
- [ ] Mô phỏng đối chiếu trên QuestaSim / Vivado khớp 100% từng byte hoặc hệ số với golden test vector (gồm backpressure `tready = 0/1`)
- [ ] Đính kèm báo cáo tổng hợp và P&R ZCU104 (`Fmax`, `LUT`, `DSP`, `BRAM`, `URAM`, `cycles/CTU`)
- [ ] Bitstream giải mã bằng `TAppDecoderStatic` khớp 100% `rec.yuv` (áp dụng từ mức 1 nhân Tile trở lên)

## Kiểm tra phạm vi sửa đổi và tệp thừa
- [ ] Chỉ sửa các tệp thuộc phạm vi Issue (không sửa chéo vùng được bảo vệ ngoài phạm vi)
- [ ] Không chứa đường dẫn tuyệt đối trên máy cá nhân (`/home/...`, `/tmp/...`) hay tệp tạm/build