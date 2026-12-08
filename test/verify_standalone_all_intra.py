#!/usr/bin/env python3
"""
Standalone All-Intra Main 4:2:0 8-bit Verification Suite for edabk-hevc.

Compares standalone EncApp against an external HM 20.0 reference TAppEncoder + TAppDecoder
across RaceHorses (416x240, 2 frames) and synthetic screen_mixed (128x128, 2 frames)
at QP 22, 32, 37 (6 cases):
  - Byte-for-byte SHA-256 match of str.bin between EncApp and HM TAppEncoder
  - Byte-for-byte SHA-256 match of rec.yuv between EncApp and HM TAppEncoder
  - External HM TAppDecoder decodes EncApp's str.bin to byte-exact rec.yuv
"""

import argparse
import hashlib
import os
import subprocess
import sys
import tempfile


EDABK_ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
def find_default_hm_bin(name: str, env_var: str, fallback: str) -> str:
    env_val = os.environ.get(env_var, "")
    if env_val and os.path.isfile(env_val):
        return env_val
    parent = os.path.dirname(EDABK_ROOT)
    for cand in (
        os.path.join(parent, "HM", "bin", f"{name}Static"),
        os.path.join(parent, "HEVC_reference_software", "bin", f"{name}Static"),
        fallback,
    ):
        if os.path.isfile(cand):
            return cand
    return fallback


DEFAULT_CFG = os.path.join(EDABK_ROOT, "cfg", "encoder_intra_main.cfg")
DEFAULT_ENCODER = os.path.join(EDABK_ROOT, "build", "bin", "EncApp")
DEFAULT_HM_ENC = find_default_hm_bin("TAppEncoder", "HM_ENCODER", "/tmp/hm20_ref_src/bin/ninja/gcc-15.2/x86_64/release/TAppEncoder")
DEFAULT_HM_DEC = find_default_hm_bin("TAppDecoder", "HM_DECODER", "/tmp/hm20_ref_src/bin/ninja/gcc-15.2/x86_64/release/TAppDecoder")


def sha256_file(path: str) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as f:
        while True:
            chunk = f.read(1 << 20)
            if not chunk:
                break
            h.update(chunk)
    return h.hexdigest()


def run_checked(cmd, cwd):
    proc = subprocess.run(cmd, cwd=cwd, capture_output=True, text=True)
    if proc.returncode != 0:
        raise RuntimeError(
            f"Command failed (rc={proc.returncode}): {' '.join(cmd)}\n"
            f"STDOUT:\n{proc.stdout}\nSTDERR:\n{proc.stderr}"
        )
    return proc.stdout + proc.stderr


def find_racehorses_png(explicit_path: str) -> str:
    if explicit_path:
        return explicit_path
    candidates = [
        os.path.join(os.path.dirname(EDABK_ROOT), "RaceHorses_416x240.png"),
        os.path.join(EDABK_ROOT, "RaceHorses_416x240.png"),
        "/home/hoinguyen/Documents/Video_Compression/RaceHorses_416x240.png",
    ]
    for p in candidates:
        if os.path.isfile(p):
            return p
    raise FileNotFoundError(f"Missing RaceHorses_416x240.png in {candidates}")


def generate_racehorses_416x240(png_path: str, out_yuv: str):
    with tempfile.TemporaryDirectory() as tmp:
        f0 = os.path.join(tmp, "f0.yuv")
        f1 = os.path.join(tmp, "f1.yuv")
        run_checked(["ffmpeg", "-y", "-i", png_path, "-pix_fmt", "yuv420p", f0], tmp)
        run_checked(["ffmpeg", "-y", "-i", png_path, "-vf", "hflip", "-pix_fmt", "yuv420p", f1], tmp)
        with open(out_yuv, "wb") as dst:
            for src in (f0, f1):
                with open(src, "rb") as s:
                    dst.write(s.read())


def generate_screen_mixed_128x128(out_yuv: str):
    w, h = 128, 128
    cw, ch = w // 2, h // 2
    with open(out_yuv, "wb") as f:
        for fr in range(2):
            y_plane = bytearray(w * h)
            u_plane = bytearray(cw * ch)
            v_plane = bytearray(cw * ch)
            shift = fr * 12
            for y in range(h):
                for x in range(w):
                    if x < 64 and y < 64:
                        val = 128 + shift
                        if ((x % 32) in range(16, 24)) and ((y % 32) in range(16, 24)):
                            val += 24
                    elif x >= 64 and y >= 64:
                        lx, ly = x - 64, y - 64
                        if lx < 32 and ly < 32:
                            val = 230 if ((lx % 4 == 0) or (ly % 4 == 0)) else 25
                        else:
                            val = 210 if ((lx + ly + fr) % 2 == 0) else 40
                    else:
                        val = (40 + (x * 5 + y * 3 + fr * 19)) % 220
                    y_plane[y * w + x] = max(0, min(255, val))

            for cy in range(ch):
                for cx in range(cw):
                    if cx < 32 and cy < 32:
                        u_val = 128 + ((cx + cy) // 8)
                        v_val = 128 - ((cx + cy) // 8)
                    elif cx >= 32 and cy >= 32:
                        u_val = 200 if ((cx + cy + fr) % 2 == 0) else 60
                        v_val = 70 if (cx % 3 == 0) else 190
                    else:
                        u_val = (96 + cx * 3 + cy * 2 + fr * 7) % 256
                        v_val = (160 - cx * 2 + cy * 3 + fr * 5) % 256
                    u_plane[cy * cw + cx] = max(0, min(255, u_val))
                    v_plane[cy * cw + cx] = max(0, min(255, v_val))

            f.write(y_plane)
            f.write(u_plane)
            f.write(v_plane)


def main():
    parser = argparse.ArgumentParser(description="Verify standalone EncApp bit-exact parity against HM 20.0.")
    parser.add_argument("--encoder", default=DEFAULT_ENCODER)
    parser.add_argument("--hm-encoder", default=DEFAULT_HM_ENC)
    parser.add_argument("--hm-decoder", default=DEFAULT_HM_DEC)
    parser.add_argument("--cfg", default=DEFAULT_CFG)
    parser.add_argument("--racehorses-png", default="")
    args = parser.parse_args()
    args.encoder = os.path.abspath(args.encoder)
    args.hm_encoder = os.path.abspath(args.hm_encoder)
    args.hm_decoder = os.path.abspath(args.hm_decoder)
    args.cfg = os.path.abspath(args.cfg)

    for label, p in (("encoder", args.encoder), ("hm-encoder", args.hm_encoder), ("hm-decoder", args.hm_decoder), ("cfg", args.cfg)):
        if not os.path.isfile(p):
            raise FileNotFoundError(f"Missing {label}: {p}")

    png_path = find_racehorses_png(args.racehorses_png)

    with tempfile.TemporaryDirectory() as tmp:
        rh_yuv = os.path.join(tmp, "racehorses_416x240_2f.yuv")
        sc_yuv = os.path.join(tmp, "screen_mixed_128x128_2f.yuv")
        generate_racehorses_416x240(png_path, rh_yuv)
        generate_screen_mixed_128x128(sc_yuv)

        cases = []
        for seq_name, yuv, w, h in (
            ("racehorses_416x240", rh_yuv, 416, 240),
            ("screen_mixed_128x128", sc_yuv, 128, 128),
        ):
            for qp in (22, 32, 37):
                cases.append((seq_name, yuv, w, h, qp))

        passed = 0
        for seq_name, yuv, w, h, qp in cases:
            case_dir = os.path.join(tmp, f"{seq_name}_qp{qp}")
            os.makedirs(case_dir, exist_ok=True)
            ed_bin = os.path.join(case_dir, "ed.bin")
            ed_rec = os.path.join(case_dir, "ed_rec.yuv")
            hm_bin = os.path.join(case_dir, "hm.bin")
            hm_rec = os.path.join(case_dir, "hm_rec.yuv")
            dec_rec = os.path.join(case_dir, "dec_rec.yuv")

            common_args = [
                "-c", args.cfg,
                "-i", yuv,
                "-wdt", str(w),
                "-hgt", str(h),
                "-fr", "30",
                "-f", "2",
                "-q", str(qp),
            ]
            run_checked([args.encoder] + common_args + ["-b", ed_bin, "-o", ed_rec], case_dir)
            run_checked([args.hm_encoder] + common_args + ["-b", hm_bin, "-o", hm_rec], case_dir)
            run_checked([args.hm_decoder, "-b", ed_bin, "-o", dec_rec], case_dir)

            ed_bin_sha = sha256_file(ed_bin)
            hm_bin_sha = sha256_file(hm_bin)
            ed_rec_sha = sha256_file(ed_rec)
            hm_rec_sha = sha256_file(hm_rec)
            dec_rec_sha = sha256_file(dec_rec)

            bin_match = (ed_bin_sha == hm_bin_sha)
            rec_match = (ed_rec_sha == hm_rec_sha)
            dec_match = (dec_rec_sha == ed_rec_sha)

            if not (bin_match and rec_match and dec_match):
                print(
                    f"[FAIL] {seq_name} QP={qp}: "
                    f"bin_match={bin_match} ({ed_bin_sha[:12]} vs {hm_bin_sha[:12]}), "
                    f"rec_match={rec_match} ({ed_rec_sha[:12]} vs {hm_rec_sha[:12]}), "
                    f"dec_match={dec_match} ({dec_rec_sha[:12]} vs {ed_rec_sha[:12]})",
                    file=sys.stderr,
                )
                return 1

            passed += 1
            print(
                f"[PASS] {seq_name} QP={qp}: "
                f"str.bin={ed_bin_sha[:16]} ({os.path.getsize(ed_bin)} B) "
                f"rec.yuv={ed_rec_sha[:16]} HM decode=EXACT"
            )

        print(f"Summary: {passed}/{len(cases)} cases byte-exact against external HM 20.0.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
