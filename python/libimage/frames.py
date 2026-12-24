"""Compressed images to and from bytes: the self-describing frame and the minimal one."""

import ctypes

import numpy as np

from .constants import *  # noqa: F403
from .geometry import _block_counts, _validate_planes
from .structures import _Compressed, _Image, _quant_tables


class Frames:
    def encode_frame(self, pixels: np.ndarray, quality_factor: float = 0.5,
                     dct_method: str = "loeffler",
                     subsampling: int = LIMG_SUBSAMP_420, *,
                     quality: int | None = None, tables=None, coefficients: int = 0,
                     huffman: bool = False, payload_crc: bool = True,
                     omit_tables: bool = False) -> bytes:
        """Compress an image into a self-describing frame."""
        pixels, image = self._image(pixels)
        params = self._params(quality_factor, dct_method, subsampling, quality, tables, coefficients)
        frame_flags = (LIMG_FRAME_HUFFMAN * bool(huffman) |
                       LIMG_FRAME_NO_PAYLOAD_CRC * (not payload_crc) |
                       LIMG_FRAME_OMIT_TABLES * bool(omit_tables))
        comp = ctypes.POINTER(_Compressed)()
        self._check(self._lib.limg_compress(
            ctypes.byref(image), ctypes.byref(params), ctypes.byref(comp)), "limg_compress")
        try:
            buf = (ctypes.c_uint8 * self._lib.limg_frame_max_size(comp))()
            length = ctypes.c_size_t()
            self._check(self._lib.limg_frame_encode(
                comp, frame_flags, buf, len(buf), ctypes.byref(length)), "limg_frame_encode")
            return bytes(memoryview(buf)[:length.value])
        finally:
            self._lib.limg_free_compressed(comp)

    def decode_frame(self, data: bytes, tables=None) -> np.ndarray:
        """Decode a self-describing frame into an (h, w) or (h, w, 3) array.

        tables is only needed for frames made with omit_tables.
        """
        buf = (ctypes.c_uint8 * len(data)).from_buffer_copy(data)
        comp = ctypes.POINTER(_Compressed)()
        tables = _quant_tables(tables)
        self._check(self._lib.limg_frame_decode(
            buf, len(data), ctypes.byref(tables) if tables else None, ctypes.byref(comp)),
            "limg_frame_decode")
        image = ctypes.POINTER(_Image)()
        try:
            self._check(self._lib.limg_decompress(comp, ctypes.byref(image)), "limg_decompress")
            result = image.contents
            shape = ((result.height, result.width) if result.format == LIMG_FORMAT_GRAY8
                     else (result.height, result.width, 3))
            return np.ctypeslib.as_array(result.data, shape=shape).copy()
        finally:
            self._lib.limg_free_image(image)
            self._lib.limg_free_compressed(comp)

    def frame_encode_to_bytes(self, compressed: dict,
                              width=None, height=None, quality_factor=None, dct_method=None,
                              colorspace=None, subsampling=None, flags=None) -> bytes:
        width = width or compressed.get("width", 0)
        height = height or compressed.get("height", 0)
        if quality_factor is None:
            quality_factor = compressed.get("quality_factor", 1.0)
        if dct_method is None:
            dct_method = compressed.get("dct_method", LIMG_DCT_LOEFFLER)
        if colorspace is None:
            colorspace = compressed.get("colorspace", LIMG_COLORSPACE_RGB)
        if subsampling is None:
            subsampling = compressed.get("subsampling", LIMG_SUBSAMP_444)
        if flags is None:
            flags = compressed.get("flags", 0)
        nb_y, nb_c = _block_counts(width, height, colorspace, subsampling)
        _validate_planes(compressed["y_quantized"], compressed.get("cb_quantized"),
                         compressed.get("cr_quantized"), (nb_y, nb_c))

        y_q = np.ascontiguousarray(compressed["y_quantized"].flatten(), dtype=np.int32)

        comp = _Compressed()
        comp.width = width or compressed.get("width", 0)
        comp.height = height or compressed.get("height", 0)
        comp.quality_factor = quality_factor
        comp.dct_method = self._resolve_method(dct_method)
        comp.colorspace = colorspace
        comp.subsampling = subsampling
        comp.flags = flags
        comp.num_blocks_y = nb_y
        comp.num_blocks_chroma = nb_c
        comp.y_coeffs = comp.cb_coeffs = comp.cr_coeffs = None
        comp.y_quantized = y_q.ctypes.data_as(ctypes.POINTER(ctypes.c_int32))

        if "cb_quantized" in compressed and "cr_quantized" in compressed:
            cb_q = np.ascontiguousarray(compressed["cb_quantized"].flatten(), dtype=np.int32)
            cr_q = np.ascontiguousarray(compressed["cr_quantized"].flatten(), dtype=np.int32)
            comp.cb_quantized = cb_q.ctypes.data_as(ctypes.POINTER(ctypes.c_int32))
            comp.cr_quantized = cr_q.ctypes.data_as(ctypes.POINTER(ctypes.c_int32))
        else:
            cb_q = cr_q = None
            comp.cb_quantized = None
            comp.cr_quantized = None

        buf_size = LIMG_FRAME_MINIMAL_HEADER_SIZE + (nb_y + 2 * nb_c) * 191
        if buf_size > 0x7fffffff:
            raise ValueError("Frame exceeds codec size limit")
        buf = (ctypes.c_uint8 * buf_size)()

        n = self._lib.limg_frame_minimal_encode(ctypes.byref(comp), buf, buf_size)
        if n < 0:
            raise RuntimeError("limg_frame_minimal_encode failed")

        return bytes(buf[:n])

    def frame_decode_from_bytes(self, data: bytes,
                                width: int = 0, height: int = 0,
                                subsampling: int = LIMG_SUBSAMP_444,
                                colorspace: int = LIMG_COLORSPACE_RGB, *,
                                quality_factor: float | None = None,
                                dct_method: str | int | None = None, flags: int = 0) -> dict:
        _block_counts(width, height, colorspace, subsampling)
        if len(data) > 0x7fffffff:
            raise ValueError("Frame exceeds codec size limit")
        if (quality_factor is None) != (dct_method is None):
            raise ValueError("Supply both quality_factor and dct_method")
        if quality_factor is not None and not (0 < quality_factor <= 32):
            raise ValueError("Invalid quality factor")
        method = self._resolve_method(dct_method) if dct_method is not None else None
        comp_ptr = self._lib.limg_frame_alloc_compressed(
            width, height, subsampling, colorspace)
        if not comp_ptr:
            raise MemoryError("limg_frame_alloc_compressed failed")

        comp_ptr.contents.flags = flags
        buf = (ctypes.c_uint8 * len(data)).from_buffer_copy(data)
        consumed = self._lib.limg_frame_minimal_decode(buf, len(data), comp_ptr)
        if consumed < 0:
            self._lib.limg_free_compressed(comp_ptr)
            raise ValueError("limg_frame_minimal_decode failed")

        comp = comp_ptr.contents
        nb_y = comp.num_blocks_y
        nb_c = comp.num_blocks_chroma

        result = {
            "num_blocks": nb_y,
            "num_blocks_chroma": nb_c,
            "width": comp.width,
            "height": comp.height,
            "colorspace": comp.colorspace,
            "subsampling": comp.subsampling,
            "flags": comp.flags,
            "y_quantized": np.ctypeslib.as_array(
                comp.y_quantized, shape=(nb_y * 64,)).copy().reshape(nb_y, 64),
        }

        if method is not None:
            result.update(quality_factor=quality_factor, dct_method=method)

        if nb_c > 0 and comp.cb_quantized and comp.cr_quantized:
            result["cb_quantized"] = np.ctypeslib.as_array(
                comp.cb_quantized, shape=(nb_c * 64,)).copy().reshape(nb_c, 64)
            result["cr_quantized"] = np.ctypeslib.as_array(
                comp.cr_quantized, shape=(nb_c * 64,)).copy().reshape(nb_c, 64)

        self._lib.limg_free_compressed(comp_ptr)
        return result
