"""C structures and function prototypes. They must match include/libimage/."""

import ctypes

import numpy as np


class _Image(ctypes.Structure):
    _fields_ = [
        ("width",      ctypes.c_int32),
        ("height",     ctypes.c_int32),
        ("format",     ctypes.c_int32),
        ("data",       ctypes.POINTER(ctypes.c_uint8)),
        ("stride",     ctypes.c_size_t),
    ]


class _QuantTables(ctypes.Structure):
    _fields_ = [
        ("luma",   ctypes.c_uint8 * 64),
        ("chroma", ctypes.c_uint8 * 64),
    ]


class _Params(ctypes.Structure):
    _fields_ = [
        ("quality_factor", ctypes.c_float),
        ("dct_method",     ctypes.c_int32),
        ("subsampling",    ctypes.c_int32),
        ("flags",          ctypes.c_uint32),
        ("quality",        ctypes.c_int32),
        ("tables",         ctypes.POINTER(_QuantTables)),
        ("coefficients",   ctypes.c_int32),
    ]


class _Compressed(ctypes.Structure):
    _fields_ = [
        ("width",               ctypes.c_int32),
        ("height",              ctypes.c_int32),
        ("quality_factor",      ctypes.c_float),
        ("dct_method",          ctypes.c_int32),
        ("colorspace",          ctypes.c_int32),
        ("subsampling",         ctypes.c_int32),
        ("flags",               ctypes.c_uint32),
        ("num_blocks_y",        ctypes.c_int32),
        ("num_blocks_chroma",   ctypes.c_int32),
        ("y_coeffs",            ctypes.POINTER(ctypes.c_int32)),
        ("y_quantized",         ctypes.POINTER(ctypes.c_int32)),
        ("cb_coeffs",           ctypes.POINTER(ctypes.c_int32)),
        ("cb_quantized",        ctypes.POINTER(ctypes.c_int32)),
        ("cr_coeffs",           ctypes.POINTER(ctypes.c_int32)),
        ("cr_quantized",        ctypes.POINTER(ctypes.c_int32)),
        # profiling outputs written by limg_decompress (must match libimage.h)
        ("dct_kernel_us",       ctypes.c_uint32),
        ("idct_kernel_us",      ctypes.c_uint32),
        ("dct_kernel_calls",    ctypes.c_uint32),
        ("idct_kernel_calls",   ctypes.c_uint32),
        ("has_tables",          ctypes.c_int32),
        ("tables",              _QuantTables),
    ]


_WriteFn = ctypes.CFUNCTYPE(ctypes.c_int, ctypes.c_void_p, ctypes.POINTER(ctypes.c_uint8), ctypes.c_size_t)


def _quant_tables(tables):
    """Convert a (luma, chroma) pair of 64 steps each, in row order."""
    if tables is None or isinstance(tables, _QuantTables):
        return tables
    result = _QuantTables()
    for name, table in zip(("luma", "chroma"), tables, strict=True):
        table = np.asarray(table).reshape(-1)
        if table.size != 64 or table.min() < 1 or table.max() > 255:
            raise ValueError("A quantization table has 64 steps from 1 to 255")
        getattr(result, name)[:] = [int(step) for step in table]
    return result


def declare(L):
    """Set the types of every function that the wrapper calls."""
    L.limg_compress.restype = ctypes.c_int32
    L.limg_compress.argtypes = [
        ctypes.POINTER(_Image),
        ctypes.POINTER(_Params),
        ctypes.POINTER(ctypes.POINTER(_Compressed)),
    ]

    L.limg_decompress.restype = ctypes.c_int32
    L.limg_decompress.argtypes = [
        ctypes.POINTER(_Compressed),
        ctypes.POINTER(ctypes.POINTER(_Image)),
    ]

    L.limg_free_compressed.restype = None
    L.limg_free_compressed.argtypes = [ctypes.POINTER(_Compressed)]

    L.limg_free_image.restype = None
    L.limg_free_image.argtypes = [ctypes.POINTER(_Image)]

    L.limg_error_string.restype = ctypes.c_char_p
    L.limg_error_string.argtypes = [ctypes.c_int32]

    if hasattr(L, "limg_compress_timed"):
        L.limg_compress_timed.restype = L.limg_compress.restype
        L.limg_compress_timed.argtypes = [*L.limg_compress.argtypes, ctypes.POINTER(ctypes.c_double)]
        L.limg_decompress_timed.restype = L.limg_decompress.restype
        L.limg_decompress_timed.argtypes = [*L.limg_decompress.argtypes, ctypes.POINTER(ctypes.c_double)]

    L.limg_version.restype = ctypes.c_char_p
    L.limg_version.argtypes = []

    L.limg_frame_minimal_encode.restype = ctypes.c_int32
    L.limg_frame_minimal_encode.argtypes = [
        ctypes.POINTER(_Compressed),
        ctypes.POINTER(ctypes.c_uint8),
        ctypes.c_int32,
    ]

    L.limg_frame_minimal_decode.restype = ctypes.c_int32
    L.limg_frame_minimal_decode.argtypes = [
        ctypes.POINTER(ctypes.c_uint8),
        ctypes.c_int32,
        ctypes.POINTER(_Compressed),
    ]

    L.limg_frame_alloc_compressed.restype = ctypes.POINTER(_Compressed)
    L.limg_frame_alloc_compressed.argtypes = [
        ctypes.c_int32, ctypes.c_int32,
        ctypes.c_int32, ctypes.c_int32,  # subsampling, colorspace
    ]

    L.limg_jfif_encode_buffer.restype = ctypes.c_int32
    L.limg_jfif_encode_buffer.argtypes = [
        ctypes.POINTER(_Image), ctypes.POINTER(_Params),
        ctypes.POINTER(ctypes.c_uint8), ctypes.c_size_t,
        ctypes.POINTER(ctypes.c_size_t),
    ]

    L.limg_frame_encode.restype = ctypes.c_int32
    L.limg_frame_encode.argtypes = [
        ctypes.POINTER(_Compressed), ctypes.c_uint32,
        ctypes.POINTER(ctypes.c_uint8), ctypes.c_size_t,
        ctypes.POINTER(ctypes.c_size_t),
    ]

    L.limg_frame_decode.restype = ctypes.c_int32
    L.limg_frame_max_size.restype = ctypes.c_size_t
    L.limg_frame_max_size.argtypes = [ctypes.POINTER(_Compressed)]

    L.limg_jfif_write_tables.restype = ctypes.c_int32
    L.limg_jfif_write_tables.argtypes = [ctypes.POINTER(_Params), _WriteFn, ctypes.c_void_p]

    L.limg_frame_decode.argtypes = [
        ctypes.POINTER(ctypes.c_uint8), ctypes.c_size_t, ctypes.POINTER(_QuantTables),
        ctypes.POINTER(ctypes.POINTER(_Compressed)),
    ]

    L.limg_cobs_encode.restype = ctypes.c_int32
    L.limg_cobs_encode.argtypes = [
        ctypes.POINTER(ctypes.c_uint8), ctypes.c_int32,
        ctypes.POINTER(ctypes.c_uint8), ctypes.c_int32,
    ]

    L.limg_cobs_decode.restype = ctypes.c_int32
    L.limg_cobs_decode.argtypes = [
        ctypes.POINTER(ctypes.c_uint8), ctypes.c_int32,
        ctypes.POINTER(ctypes.c_uint8), ctypes.c_int32,
    ]

    L.limg_rle_encode.restype = ctypes.c_int32
    L.limg_rle_encode.argtypes = [
        ctypes.POINTER(ctypes.c_int32), ctypes.c_int32,
        ctypes.POINTER(ctypes.c_uint8), ctypes.c_int32,
    ]
