"""
libimage_wrapper.py - Python ctypes wrapper for the canonical int32 libimage codec.

API notes:
  - limg_params_t uses subsampling + flags
  - limg_compressed_t persists colorspace, subsampling and flags
  - frame transport uses a 6-byte header [0xA7][version][len_be32]
  - decode context for frames is supplied by the caller
  - Grayscale: cb/cr pointers may be NULL
  - encode_jpeg returns a standard .jpg; encode_frame and decode_frame use the
    self-describing frame. Their options remove parts; the defaults keep all

Usage:
    from libimage_wrapper import LibImage

    lib = LibImage()
    rgb = lib.decompress(y_q, cb_q, cr_q,
                         width, height,
                         quality_factor=2.0,
                         dct_method="loeffler")

    result = lib.compress(rgb_data, width, height,
                          quality_factor=2.0,
                          dct_method="loeffler")
"""

import ctypes
import numpy as np
from pathlib import Path

# ======================== C Enum Values ========================

LIMG_SUCCESS = 0
LIMG_ERROR_NULL_POINTER = -1
LIMG_ERROR_INVALID_DIMENSIONS = -2
LIMG_ERROR_ALLOCATION_FAILED = -3
LIMG_ERROR_INVALID_METHOD = -4
LIMG_ERROR_INVALID_COLORSPACE = -5
LIMG_ERROR_INVALID_FRAME = -6
LIMG_ERROR_BUFFER_TOO_SMALL = -7
LIMG_ERROR_INVALID_SUBSAMPLING = -8
LIMG_ERROR_INVALID_QUALITY = -9
LIMG_ERROR_WRITE_FAILED = -10
LIMG_ERROR_INCOMPLETE_IMAGE = -11
LIMG_ERROR_CHECKSUM = -12
LIMG_ERROR_UNSUPPORTED = -13

LIMG_DCT_LOEFFLER = 0
LIMG_DCT_MATRIX = 1
LIMG_DCT_RDCT = 2
LIMG_DCT_SILVEIRA_J3 = 3
LIMG_DCT_SILVEIRA_J7 = 4
LIMG_DCT_IDENTITY = 5

LIMG_FORMAT_RGB888 = 0
LIMG_FORMAT_GRAY8 = 1

LIMG_COLORSPACE_RGB = 0
LIMG_COLORSPACE_GRAYSCALE = 1

LIMG_SUBSAMP_444 = 0
LIMG_SUBSAMP_422 = 1
LIMG_SUBSAMP_420 = 2
LIMG_SUBSAMP_400 = 3

LIMG_FRAME_MINIMAL_HEADER_SIZE = 6
LIMG_FLAG_SKIP_QUANTIZATION = (1 << 0)
LIMG_FLAG_KEEP_COEFFS = (1 << 1)
LIMG_FLAG_LEGACY_DECODE = (1 << 2)
LIMG_FLAG_JPG_OMIT_APP0 = (1 << 4)
LIMG_FLAG_JPG_OMIT_HUFFMAN_TABLES = (1 << 5)
LIMG_FLAG_JPG_OMIT_QUANT_TABLES = (1 << 6)
LIMG_FLAG_JPG_OPTIMIZE_HUFFMAN = (1 << 7)

LIMG_FRAME_OMIT_TABLES = (1 << 4)
LIMG_FRAME_NO_PAYLOAD_CRC = (1 << 5)
LIMG_FRAME_HUFFMAN = (1 << 6)

DCT_METHOD_MAP = {
    "loeffler":    LIMG_DCT_LOEFFLER,
    "matrix":      LIMG_DCT_MATRIX,
    "rdct":        LIMG_DCT_RDCT,
    "silveira_j3": LIMG_DCT_SILVEIRA_J3,
    "silveira_j7": LIMG_DCT_SILVEIRA_J7,
    "identity":    LIMG_DCT_IDENTITY,
}


# ======================== C Struct Definitions (v2) ========================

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


# ======================== LibImage Class ========================

def _block_counts(width, height, colorspace, subsampling):
    if not (0 < width <= 0x7fffffff and 0 < height <= 0x7fffffff):
        raise ValueError("Invalid image dimensions")
    if colorspace not in (LIMG_COLORSPACE_RGB, LIMG_COLORSPACE_GRAYSCALE):
        raise ValueError("Invalid colorspace")
    if subsampling not in (LIMG_SUBSAMP_444, LIMG_SUBSAMP_422, LIMG_SUBSAMP_420):
        raise ValueError("Invalid chroma subsampling")
    luma = ((width + 7) // 8) * ((height + 7) // 8)
    chroma_w = 8 if subsampling == LIMG_SUBSAMP_444 else 16
    chroma_h = 16 if subsampling == LIMG_SUBSAMP_420 else 8
    chroma = ((width + chroma_w - 1) // chroma_w) * ((height + chroma_h - 1) // chroma_h)
    return luma, chroma if colorspace == LIMG_COLORSPACE_RGB else 0


def _validate_planes(y, cb, cr, counts):
    for plane, blocks in zip((y, cb, cr), (counts[0], counts[1], counts[1])):
        if blocks == 0 and plane is None:
            continue
        if blocks == 0 or np.shape(plane) not in ((blocks, 64), (blocks, 8, 8)):
            raise ValueError("Coefficient plane does not match image geometry")


class LibImage:
    """High-level wrapper around the C libimage shared library (v2 API)."""

    def __init__(self, lib_path: str | Path | None = None):
        if lib_path is None:
            lib_path = Path(__file__).resolve().parent.parent / "bin" / "libimage.so"

        lib_path = Path(lib_path)
        if not lib_path.exists():
            raise FileNotFoundError(
                f"libimage.so not found at {lib_path}. "
                f"Build it with: make shared"
            )

        self._lib = ctypes.CDLL(str(lib_path))
        self._setup_prototypes()

    def _setup_prototypes(self):
        L = self._lib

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

    # ----------------------------------------------------------------
    #  decompress
    # ----------------------------------------------------------------
    def decompress(
        self,
        y_quantized: np.ndarray,
        cb_quantized: np.ndarray | None,
        cr_quantized: np.ndarray | None,
        width: int,
        height: int,
        quality_factor: float,
        dct_method: str,
        colorspace: int = LIMG_COLORSPACE_RGB,
        subsampling: int = LIMG_SUBSAMP_444,
        flags: int = 0,
        *, native_time: ctypes.c_double | None = None,
    ) -> np.ndarray:
        method_enum = self._resolve_method(dct_method)
        counts = _block_counts(width, height, colorspace, subsampling)
        _validate_planes(y_quantized, cb_quantized, cr_quantized, counts)
        nb_y = counts[0]

        y_flat = np.ascontiguousarray(y_quantized.flatten(), dtype=np.int32)

        comp = _Compressed()
        comp.width = width
        comp.height = height
        comp.quality_factor = quality_factor
        comp.dct_method = method_enum
        comp.colorspace = colorspace
        comp.subsampling = subsampling
        comp.flags = flags
        comp.num_blocks_y = nb_y
        comp.y_coeffs = None
        comp.cb_coeffs = None
        comp.cr_coeffs = None
        comp.y_quantized = y_flat.ctypes.data_as(ctypes.POINTER(ctypes.c_int32))

        if cb_quantized is not None and cr_quantized is not None:
            cb_flat = np.ascontiguousarray(cb_quantized.flatten(), dtype=np.int32)
            cr_flat = np.ascontiguousarray(cr_quantized.flatten(), dtype=np.int32)
            comp.num_blocks_chroma = cb_quantized.shape[0]
            comp.cb_quantized = cb_flat.ctypes.data_as(ctypes.POINTER(ctypes.c_int32))
            comp.cr_quantized = cr_flat.ctypes.data_as(ctypes.POINTER(ctypes.c_int32))
        else:
            cb_flat = cr_flat = None  # keep refs alive
            comp.num_blocks_chroma = 0
            comp.cb_quantized = None
            comp.cr_quantized = None

        img_ptr = ctypes.POINTER(_Image)()
        args = (ctypes.byref(comp), ctypes.byref(img_ptr))
        err = (self._lib.limg_decompress(*args) if native_time is None else
               self._lib.limg_decompress_timed(*args, ctypes.byref(native_time)))
        if err != LIMG_SUCCESS:
            raise RuntimeError(
                f"limg_decompress failed: "
                f"{self._lib.limg_error_string(err).decode()} (code {err})"
            )

        img = img_ptr.contents
        channels = 1 if colorspace == LIMG_COLORSPACE_GRAYSCALE else 3
        n_bytes = img.width * img.height * channels
        rgb = np.ctypeslib.as_array(img.data, shape=(n_bytes,)).copy()
        self._lib.limg_free_image(img_ptr)

        if channels == 1:
            return rgb.reshape(height, width)
        return rgb.reshape(height, width, 3)

    # ----------------------------------------------------------------
    #  compress
    # ----------------------------------------------------------------
    def compress(
        self,
        rgb_data: np.ndarray,
        width: int,
        height: int,
        quality_factor: float,
        dct_method: str,
        colorspace: int = LIMG_COLORSPACE_RGB,
        subsampling: int = LIMG_SUBSAMP_444,
        skip_quantization: bool = False,
        keep_coeffs: bool = True,
        *, native_time: ctypes.c_double | None = None,
    ) -> dict:
        method_enum = self._resolve_method(dct_method)

        _block_counts(width, height, colorspace, subsampling)
        channels = 1 if colorspace == LIMG_COLORSPACE_GRAYSCALE else 3
        shapes = [(height, width, channels), (width * height * channels,), (width * height, channels)]
        if channels == 1:
            shapes.append((height, width))
        if np.shape(rgb_data) not in shapes:
            raise ValueError("Input pixels do not match image dimensions and colorspace")
        rgb_flat = np.ascontiguousarray(rgb_data, dtype=np.uint8).reshape(-1)

        img = _Image()
        img.width = width
        img.height = height
        img.format = LIMG_FORMAT_GRAY8 if channels == 1 else LIMG_FORMAT_RGB888
        img.data = rgb_flat.ctypes.data_as(ctypes.POINTER(ctypes.c_uint8))

        flags = 0
        if skip_quantization:
            flags |= LIMG_FLAG_SKIP_QUANTIZATION
        if keep_coeffs:
            flags |= LIMG_FLAG_KEEP_COEFFS

        params = _Params()
        params.quality_factor = quality_factor
        params.dct_method = method_enum
        params.subsampling = subsampling
        params.flags = flags

        comp_ptr = ctypes.POINTER(_Compressed)()
        args = (ctypes.byref(img), ctypes.byref(params), ctypes.byref(comp_ptr))
        err = (self._lib.limg_compress(*args) if native_time is None else
               self._lib.limg_compress_timed(*args, ctypes.byref(native_time)))
        if err != LIMG_SUCCESS:
            raise RuntimeError(
                f"limg_compress failed: "
                f"{self._lib.limg_error_string(err).decode()} (code {err})"
            )

        comp = comp_ptr.contents
        nb_y = comp.num_blocks_y
        nb_c = comp.num_blocks_chroma
        bs_y = nb_y * 64
        bs_c = nb_c * 64

        result = {
            "width": width, "height": height, "quality_factor": comp.quality_factor,
            "dct_method": method_enum, "colorspace": colorspace,
            "subsampling": comp.subsampling, "flags": comp.flags,
            "num_blocks": nb_y,
            "num_blocks_chroma": nb_c,
            "y_quantized": np.ctypeslib.as_array(comp.y_quantized, shape=(bs_y,)).copy().reshape(nb_y, 64),
        }

        if nb_c > 0 and comp.cb_quantized and comp.cr_quantized:
            result["cb_quantized"] = np.ctypeslib.as_array(comp.cb_quantized, shape=(bs_c,)).copy().reshape(nb_c, 64)
            result["cr_quantized"] = np.ctypeslib.as_array(comp.cr_quantized, shape=(bs_c,)).copy().reshape(nb_c, 64)

        if comp.y_coeffs:
            result["y_coeffs"] = np.ctypeslib.as_array(comp.y_coeffs, shape=(bs_y,)).copy().reshape(nb_y, 64)
        if nb_c > 0 and comp.cb_coeffs:
            result["cb_coeffs"] = np.ctypeslib.as_array(comp.cb_coeffs, shape=(bs_c,)).copy().reshape(nb_c, 64)
            result["cr_coeffs"] = np.ctypeslib.as_array(comp.cr_coeffs, shape=(bs_c,)).copy().reshape(nb_c, 64)

        self._lib.limg_free_compressed(comp_ptr)
        return result

    # ----------------------------------------------------------------
    #  standard .jpg output and self-describing frames
    # ----------------------------------------------------------------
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

    # ----------------------------------------------------------------
    #  full pipeline: compress + decompress (round-trip)
    # ----------------------------------------------------------------
    def process_image(
        self,
        rgb_data: np.ndarray,
        width: int,
        height: int,
        quality_factor: float,
        dct_method: str,
        subsampling: int = LIMG_SUBSAMP_444,
    ) -> dict:
        comp = self.compress(rgb_data, width, height, quality_factor, dct_method,
                             subsampling=subsampling)
        recon = self.decompress(
            comp["y_quantized"],
            comp.get("cb_quantized"), comp.get("cr_quantized"),
            width, height, quality_factor, dct_method,
            subsampling=subsampling,
        )
        comp["recon_rgb"] = recon
        return comp

    # ----------------------------------------------------------------
    #  helpers
    # ----------------------------------------------------------------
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

    # ----------------------------------------------------------------
    #  frame_encode_to_bytes
    # ----------------------------------------------------------------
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

    # ----------------------------------------------------------------
    #  frame_decode_from_bytes
    # ----------------------------------------------------------------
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

    def version(self) -> str:
        return self._lib.limg_version().decode()
