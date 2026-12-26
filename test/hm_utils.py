"""Shared repository root and HM 20.0 reference binary lookup helpers."""

import os
from pathlib import Path

EDABK_ROOT = Path(__file__).resolve().parent.parent


def find_default_hm_bin(name: str, env_var: str) -> str:
    """Locate an external HM 20.0 static binary from env var or sibling checkout."""
    env_val = os.environ.get(env_var, "")
    if env_val and os.path.isfile(env_val):
        return env_val
    for cand in (
        EDABK_ROOT.parent / "HM/bin" / f"{name}Static",
        EDABK_ROOT.parent / "HEVC_reference_software/bin" / f"{name}Static",
    ):
        if cand.is_file():
            return str(cand)
    return ""


def find_default_hm_decoder() -> str:
    """Locate HM 20.0 TAppDecoderStatic via HM_DECODER or sibling checkout."""
    return find_default_hm_bin("TAppDecoder", "HM_DECODER")
