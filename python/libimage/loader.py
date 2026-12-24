"""Finds the shared library, which `make shared` leaves in bin/."""

import ctypes
import os
from pathlib import Path


def load(path: str | Path | None = None) -> ctypes.CDLL:
    if path is None:
        path = Path(__file__).resolve().parents[2] / "bin" / "libimage.so"
        if os.name == "nt" and path.with_suffix(".dll").exists():
            path = path.with_suffix(".dll")
    path = Path(path)
    if not path.exists():
        raise FileNotFoundError(f"{path.name} not found at {path}. Build it with: make shared")
    return ctypes.CDLL(str(path))
