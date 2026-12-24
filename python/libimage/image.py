"""The wrapper of the image codec."""

import ctypes
from pathlib import Path

import numpy as np

from .coefficients import Coefficients
from .constants import *  # noqa: F403
from .frames import Frames
from .jpeg import Jpeg
from .loader import load
from .structures import _Image, _Params, _quant_tables, declare


class LibImage(Coefficients, Jpeg, Frames):
    """High-level wrapper around the C libimage shared library."""

    def __init__(self, lib_path: str | Path | None = None):
        self._lib = load(lib_path)
        declare(self._lib)

    def version(self) -> str:
        return self._lib.limg_version().decode()

    def _check(self, err: int, function: str) -> None:
        if err != LIMG_SUCCESS:
            message = self._lib.limg_error_string(err).decode()
            raise RuntimeError(f"{function} failed: {message} (code {err})")

    def _params(self, quality_factor, dct_method, subsampling, quality, tables, coefficients, flags=0):
        if subsampling not in (LIMG_SUBSAMP_444, LIMG_SUBSAMP_422, LIMG_SUBSAMP_420, LIMG_SUBSAMP_400):
            raise ValueError("Invalid chroma subsampling")
        if quality is not None and not 1 <= quality <= 100:
            raise ValueError("quality goes from 1 to 100")
        tables = _quant_tables(tables)
        return _Params(quality_factor, self._resolve_method(dct_method), subsampling, flags,
                       quality or 0, ctypes.pointer(tables) if tables else None, coefficients)

    @staticmethod
    def _image(pixels):
        """Describe an (h, w) or (h, w, 3) uint8 array. Keep the array alive."""
        pixels = np.ascontiguousarray(pixels)
        if pixels.dtype != np.uint8 or not (
                pixels.ndim == 2 or (pixels.ndim == 3 and pixels.shape[2] == 3)):
            raise ValueError("Expected a uint8 array of shape (h, w) or (h, w, 3)")
        image = _Image(pixels.shape[1], pixels.shape[0],
                       LIMG_FORMAT_GRAY8 if pixels.ndim == 2 else LIMG_FORMAT_RGB888,
                       pixels.ctypes.data_as(ctypes.POINTER(ctypes.c_uint8)), 0)
        return pixels, image

    @staticmethod
    def _resolve_method(name: str) -> int:
        if isinstance(name, int) and name in DCT_METHOD_MAP.values():
            return name
        m = DCT_METHOD_MAP.get(name)
        if m is None:
            raise ValueError(
                f"Unknown DCT method '{name}'. "
                f"Valid: {list(DCT_METHOD_MAP.keys())}"
            )
        return m
