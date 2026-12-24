"""Standard .jpg output."""

import ctypes

import numpy as np

from .constants import *  # noqa: F403
from .structures import _WriteFn


class Jpeg:
    def encode_jpeg(self, pixels: np.ndarray, quality_factor: float = 0.5,
                    dct_method: str = "loeffler",
                    subsampling: int = LIMG_SUBSAMP_420, *,
                    quality: int | None = None, tables=None, coefficients: int = 0,
                    optimize: bool = False, omit_app0: bool = False,
                    omit_huffman_tables: bool = False, omit_quant_tables: bool = False) -> bytes:
        """Return the contents of a standard .jpg file.

        quality (1 to 100) overrides quality_factor. tables is a (luma, chroma)
        pair of 64 steps. Files made with omit_..._tables need jpeg_tables().
        """
        pixels, image = self._image(pixels)
        flags = (LIMG_FLAG_JPG_OPTIMIZE_HUFFMAN * bool(optimize) |
                 LIMG_FLAG_JPG_OMIT_APP0 * bool(omit_app0) |
                 LIMG_FLAG_JPG_OMIT_HUFFMAN_TABLES * bool(omit_huffman_tables) |
                 LIMG_FLAG_JPG_OMIT_QUANT_TABLES * bool(omit_quant_tables))
        params = self._params(quality_factor, dct_method, subsampling, quality, tables, coefficients, flags)
        length = ctypes.c_size_t()
        err = self._lib.limg_jfif_encode_buffer(
            ctypes.byref(image), ctypes.byref(params), None, 0, ctypes.byref(length))
        if err != LIMG_ERROR_BUFFER_TOO_SMALL:
            self._check(err, "limg_jfif_encode_buffer")
        buf = (ctypes.c_uint8 * length.value)()
        self._check(self._lib.limg_jfif_encode_buffer(
            ctypes.byref(image), ctypes.byref(params), buf, length, ctypes.byref(length)),
            "limg_jfif_encode_buffer")
        return bytes(buf)

    def jpeg_tables(self, quality_factor: float = 0.5, *, quality: int | None = None,
                    tables=None) -> bytes:
        """Tables for files made with omit_huffman_tables and omit_quant_tables.

        jpeg_tables(...)[:-2] + file[2:] is a complete .jpg.
        """
        params = self._params(quality_factor, "loeffler", LIMG_SUBSAMP_444, quality, tables, 0)
        out = bytearray()

        def write(_context, data, length):
            out.extend(ctypes.string_at(data, length))
            return 0

        self._check(self._lib.limg_jfif_write_tables(ctypes.byref(params), _WriteFn(write), None),
                    "limg_jfif_write_tables")
        return bytes(out)
