"""
libimage_wrapper.py - Python ctypes wrapper for the canonical int32 libimage codec.

API notes:
  - jpeg_params_t uses subsampling + flags
  - jpeg_compressed_t persists colorspace, subsampling and flags
  - frame transport uses a 6-byte header [0xA7][version][len_be32]
  - decode context for frames is supplied by the caller
  - Grayscale: cb/cr pointers may be NULL
  - encode_jpeg returns a standard .jpg; encode_frame/decode_frame use frame v4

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

JPEG_SUCCESS = 0
JPEG_ERROR_NULL_POINTER = -1
JPEG_ERROR_INVALID_DIMENSIONS = -2
JPEG_ERROR_ALLOCATION_FAILED = -3
JPEG_ERROR_INVALID_METHOD = -4
JPEG_ERROR_INVALID_COLORSPACE = -5
JPEG_ERROR_INVALID_FRAME = -6
JPEG_ERROR_BUFFER_TOO_SMALL = -7
JPEG_ERROR_INVALID_SUBSAMPLING = -8
JPEG_ERROR_INVALID_QUALITY = -9
JPEG_ERROR_WRITE_FAILED = -10
JPEG_ERROR_INCOMPLETE_IMAGE = -11
JPEG_ERROR_CHECKSUM = -12

JPEG_DCT_LOEFFLER = 0
JPEG_DCT_MATRIX = 1
JPEG_DCT_RDCT = 2
JPEG_DCT_SILVEIRA_J3 = 3
JPEG_DCT_SILVEIRA_J7 = 4
JPEG_DCT_IDENTITY = 5

JPEG_COLORSPACE_RGB = 0
JPEG_COLORSPACE_GRAYSCALE = 1

JPEG_SUBSAMP_444 = 0
JPEG_SUBSAMP_422 = 1
JPEG_SUBSAMP_420 = 2

JPEG_FRAME_HEADER_SIZE = 6
JPEG_FRAME_V4_OVERHEAD = 30
JPEG_FLAG_SKIP_QUANTIZATION = (1 << 0)
JPEG_FLAG_KEEP_COEFFS = (1 << 1)
JPEG_FLAG_LEGACY_DECODE = (1 << 2)

DCT_METHOD_MAP = {
    "loeffler":    JPEG_DCT_LOEFFLER,
    "matrix":      JPEG_DCT_MATRIX,
    "rdct":        JPEG_DCT_RDCT,
    "silveira_j3": JPEG_DCT_SILVEIRA_J3,
    "silveira_j7": JPEG_DCT_SILVEIRA_J7,
    "identity":    JPEG_DCT_IDENTITY,
}


# ======================== C Struct Definitions (v2) ========================

class _JpegImage(ctypes.Structure):
    _fields_ = [
        ("width",      ctypes.c_int32),
        ("height",     ctypes.c_int32),
        ("colorspace", ctypes.c_int32),
        ("data",       ctypes.POINTER(ctypes.c_uint8)),
    ]


class _JpegParams(ctypes.Structure):
    _fields_ = [
        ("quality_factor", ctypes.c_float),
        ("dct_method",     ctypes.c_int32),
        ("subsampling",    ctypes.c_int32),
        ("flags",          ctypes.c_uint32),
    ]


class _JpegCompressed(ctypes.Structure):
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
        # profiling outputs written by jpeg_decompress (must match jpeg_codec.h)
        ("dct_kernel_us",       ctypes.c_uint32),
        ("idct_kernel_us",      ctypes.c_uint32),
        ("dct_kernel_calls",    ctypes.c_uint32),
        ("idct_kernel_calls",   ctypes.c_uint32),
    ]


# ======================== LibImage Class ========================

def _block_counts(width, height, colorspace, subsampling):
    if not (0 < width <= 0x7fffffff and 0 < height <= 0x7fffffff):
        raise ValueError("Invalid image dimensions")
    if colorspace not in (JPEG_COLORSPACE_RGB, JPEG_COLORSPACE_GRAYSCALE):
        raise ValueError("Invalid colorspace")
    if subsampling not in (JPEG_SUBSAMP_444, JPEG_SUBSAMP_422, JPEG_SUBSAMP_420):
        raise ValueError("Invalid chroma subsampling")
    luma = ((width + 7) // 8) * ((height + 7) // 8)
    chroma_w = 8 if subsampling == JPEG_SUBSAMP_444 else 16
    chroma_h = 16 if subsampling == JPEG_SUBSAMP_420 else 8
    chroma = ((width + chroma_w - 1) // chroma_w) * ((height + chroma_h - 1) // chroma_h)
    return luma, chroma if colorspace == JPEG_COLORSPACE_RGB else 0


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

        L.jpeg_compress.restype = ctypes.c_int32
        L.jpeg_compress.argtypes = [
            ctypes.POINTER(_JpegImage),
            ctypes.POINTER(_JpegParams),
            ctypes.POINTER(ctypes.POINTER(_JpegCompressed)),
        ]

        L.jpeg_decompress.restype = ctypes.c_int32
        L.jpeg_decompress.argtypes = [
            ctypes.POINTER(_JpegCompressed),
            ctypes.POINTER(ctypes.POINTER(_JpegImage)),
        ]

        L.jpeg_free_compressed.restype = None
        L.jpeg_free_compressed.argtypes = [ctypes.POINTER(_JpegCompressed)]

        L.jpeg_free_image.restype = None
        L.jpeg_free_image.argtypes = [ctypes.POINTER(_JpegImage)]

        L.jpeg_error_string.restype = ctypes.c_char_p
        L.jpeg_error_string.argtypes = [ctypes.c_int32]

        if hasattr(L, "jpeg_compress_timed"):
            L.jpeg_compress_timed.restype = L.jpeg_compress.restype
            L.jpeg_compress_timed.argtypes = [*L.jpeg_compress.argtypes, ctypes.POINTER(ctypes.c_double)]
            L.jpeg_decompress_timed.restype = L.jpeg_decompress.restype
            L.jpeg_decompress_timed.argtypes = [*L.jpeg_decompress.argtypes, ctypes.POINTER(ctypes.c_double)]

        L.jpeg_version.restype = ctypes.c_char_p
        L.jpeg_version.argtypes = []

        L.jpeg_frame_encode.restype = ctypes.c_int32
        L.jpeg_frame_encode.argtypes = [
            ctypes.POINTER(_JpegCompressed),
            ctypes.POINTER(ctypes.c_uint8),
            ctypes.c_int32,
        ]

        L.jpeg_frame_decode.restype = ctypes.c_int32
        L.jpeg_frame_decode.argtypes = [
            ctypes.POINTER(ctypes.c_uint8),
            ctypes.c_int32,
            ctypes.POINTER(_JpegCompressed),
        ]

        L.jpeg_frame_alloc_compressed.restype = ctypes.POINTER(_JpegCompressed)
        L.jpeg_frame_alloc_compressed.argtypes = [
            ctypes.c_int32, ctypes.c_int32,
            ctypes.c_int32, ctypes.c_int32,  # subsampling, colorspace
        ]

        L.jpeg_encode_jfif_buffer.restype = ctypes.c_int32
        L.jpeg_encode_jfif_buffer.argtypes = [
            ctypes.POINTER(_JpegImage), ctypes.POINTER(_JpegParams),
            ctypes.POINTER(ctypes.c_uint8), ctypes.c_size_t,
            ctypes.POINTER(ctypes.c_size_t),
        ]

        L.jpeg_frame_v4_encode.restype = ctypes.c_int32
        L.jpeg_frame_v4_encode.argtypes = [
            ctypes.POINTER(_JpegCompressed),
            ctypes.POINTER(ctypes.c_uint8), ctypes.c_size_t,
            ctypes.POINTER(ctypes.c_size_t),
        ]

        L.jpeg_frame_v4_decode.restype = ctypes.c_int32
        L.jpeg_frame_v4_decode.argtypes = [
            ctypes.POINTER(ctypes.c_uint8), ctypes.c_size_t,
            ctypes.POINTER(ctypes.POINTER(_JpegCompressed)),
        ]

        L.jpeg_cobs_encode.restype = ctypes.c_int32
        L.jpeg_cobs_encode.argtypes = [
            ctypes.POINTER(ctypes.c_uint8), ctypes.c_int32,
            ctypes.POINTER(ctypes.c_uint8), ctypes.c_int32,
        ]

        L.jpeg_cobs_decode.restype = ctypes.c_int32
        L.jpeg_cobs_decode.argtypes = [
            ctypes.POINTER(ctypes.c_uint8), ctypes.c_int32,
            ctypes.POINTER(ctypes.c_uint8), ctypes.c_int32,
        ]

        L.jpeg_rle_encode.restype = ctypes.c_int32
        L.jpeg_rle_encode.argtypes = [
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
        colorspace: int = JPEG_COLORSPACE_RGB,
        subsampling: int = JPEG_SUBSAMP_444,
        flags: int = 0,
        *, native_time: ctypes.c_double | None = None,
    ) -> np.ndarray:
        method_enum = self._resolve_method(dct_method)
        counts = _block_counts(width, height, colorspace, subsampling)
        _validate_planes(y_quantized, cb_quantized, cr_quantized, counts)
        nb_y = counts[0]

        y_flat = np.ascontiguousarray(y_quantized.flatten(), dtype=np.int32)

        comp = _JpegCompressed()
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

        img_ptr = ctypes.POINTER(_JpegImage)()
        args = (ctypes.byref(comp), ctypes.byref(img_ptr))
        err = (self._lib.jpeg_decompress(*args) if native_time is None else
               self._lib.jpeg_decompress_timed(*args, ctypes.byref(native_time)))
        if err != JPEG_SUCCESS:
            raise RuntimeError(
                f"jpeg_decompress failed: "
                f"{self._lib.jpeg_error_string(err).decode()} (code {err})"
            )

        img = img_ptr.contents
        channels = 1 if colorspace == JPEG_COLORSPACE_GRAYSCALE else 3
        n_bytes = img.width * img.height * channels
        rgb = np.ctypeslib.as_array(img.data, shape=(n_bytes,)).copy()
        self._lib.jpeg_free_image(img_ptr)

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
        colorspace: int = JPEG_COLORSPACE_RGB,
        subsampling: int = JPEG_SUBSAMP_444,
        skip_quantization: bool = False,
        keep_coeffs: bool = True,
        *, native_time: ctypes.c_double | None = None,
    ) -> dict:
        method_enum = self._resolve_method(dct_method)

        _block_counts(width, height, colorspace, subsampling)
        channels = 1 if colorspace == JPEG_COLORSPACE_GRAYSCALE else 3
        shapes = [(height, width, channels), (width * height * channels,), (width * height, channels)]
        if channels == 1:
            shapes.append((height, width))
        if np.shape(rgb_data) not in shapes:
            raise ValueError("Input pixels do not match image dimensions and colorspace")
        rgb_flat = np.ascontiguousarray(rgb_data, dtype=np.uint8).reshape(-1)

        img = _JpegImage()
        img.width = width
        img.height = height
        img.colorspace = colorspace
        img.data = rgb_flat.ctypes.data_as(ctypes.POINTER(ctypes.c_uint8))

        flags = 0
        if skip_quantization:
            flags |= JPEG_FLAG_SKIP_QUANTIZATION
        if keep_coeffs:
            flags |= JPEG_FLAG_KEEP_COEFFS

        params = _JpegParams()
        params.quality_factor = quality_factor
        params.dct_method = method_enum
        params.subsampling = subsampling
        params.flags = flags

        comp_ptr = ctypes.POINTER(_JpegCompressed)()
        args = (ctypes.byref(img), ctypes.byref(params), ctypes.byref(comp_ptr))
        err = (self._lib.jpeg_compress(*args) if native_time is None else
               self._lib.jpeg_compress_timed(*args, ctypes.byref(native_time)))
        if err != JPEG_SUCCESS:
            raise RuntimeError(
                f"jpeg_compress failed: "
                f"{self._lib.jpeg_error_string(err).decode()} (code {err})"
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

        self._lib.jpeg_free_compressed(comp_ptr)
        return result

    # ----------------------------------------------------------------
    #  standard .jpg output and self-describing frames
    # ----------------------------------------------------------------
    def _check(self, err: int, function: str) -> None:
        if err != JPEG_SUCCESS:
            message = self._lib.jpeg_error_string(err).decode()
            raise RuntimeError(f"{function} failed: {message} (code {err})")

    def _image_and_params(self, pixels, quality_factor, dct_method, subsampling):
        """Describe an (h, w) or (h, w, 3) uint8 array. Keep the array alive."""
        pixels = np.ascontiguousarray(pixels)
        if pixels.dtype != np.uint8 or not (
                pixels.ndim == 2 or (pixels.ndim == 3 and pixels.shape[2] == 3)):
            raise ValueError("Expected a uint8 array of shape (h, w) or (h, w, 3)")
        colorspace = JPEG_COLORSPACE_GRAYSCALE if pixels.ndim == 2 else JPEG_COLORSPACE_RGB
        _block_counts(pixels.shape[1], pixels.shape[0], colorspace, subsampling)
        image = _JpegImage(pixels.shape[1], pixels.shape[0], colorspace,
                           pixels.ctypes.data_as(ctypes.POINTER(ctypes.c_uint8)))
        params = _JpegParams(quality_factor, self._resolve_method(dct_method), subsampling, 0)
        return pixels, image, params

    def encode_jpeg(self, pixels: np.ndarray, quality_factor: float = 0.5,
                    dct_method: str = "loeffler",
                    subsampling: int = JPEG_SUBSAMP_420) -> bytes:
        """Return the contents of a standard .jpg file."""
        pixels, image, params = self._image_and_params(
            pixels, quality_factor, dct_method, subsampling)
        length = ctypes.c_size_t()
        err = self._lib.jpeg_encode_jfif_buffer(
            ctypes.byref(image), ctypes.byref(params), None, 0, ctypes.byref(length))
        if err != JPEG_ERROR_BUFFER_TOO_SMALL:
            self._check(err, "jpeg_encode_jfif_buffer")
        buf = (ctypes.c_uint8 * length.value)()
        self._check(self._lib.jpeg_encode_jfif_buffer(
            ctypes.byref(image), ctypes.byref(params), buf, length, ctypes.byref(length)),
            "jpeg_encode_jfif_buffer")
        return bytes(buf)

    def encode_frame(self, pixels: np.ndarray, quality_factor: float = 0.5,
                     dct_method: str = "loeffler",
                     subsampling: int = JPEG_SUBSAMP_420) -> bytes:
        """Compress an image into a self-describing frame (v4)."""
        pixels, image, params = self._image_and_params(
            pixels, quality_factor, dct_method, subsampling)
        comp = ctypes.POINTER(_JpegCompressed)()
        self._check(self._lib.jpeg_compress(
            ctypes.byref(image), ctypes.byref(params), ctypes.byref(comp)), "jpeg_compress")
        try:
            blocks = comp.contents.num_blocks_y + 2 * comp.contents.num_blocks_chroma
            buf = (ctypes.c_uint8 * (JPEG_FRAME_V4_OVERHEAD + 191 * blocks))()
            length = ctypes.c_size_t()
            self._check(self._lib.jpeg_frame_v4_encode(
                comp, buf, len(buf), ctypes.byref(length)), "jpeg_frame_v4_encode")
            return bytes(memoryview(buf)[:length.value])
        finally:
            self._lib.jpeg_free_compressed(comp)

    def decode_frame(self, data: bytes) -> np.ndarray:
        """Decode a self-describing frame (v4) into an (h, w) or (h, w, 3) array."""
        buf = (ctypes.c_uint8 * len(data)).from_buffer_copy(data)
        comp = ctypes.POINTER(_JpegCompressed)()
        self._check(self._lib.jpeg_frame_v4_decode(buf, len(data), ctypes.byref(comp)),
                    "jpeg_frame_v4_decode")
        image = ctypes.POINTER(_JpegImage)()
        try:
            self._check(self._lib.jpeg_decompress(comp, ctypes.byref(image)), "jpeg_decompress")
            result = image.contents
            shape = ((result.height, result.width)
                     if result.colorspace == JPEG_COLORSPACE_GRAYSCALE
                     else (result.height, result.width, 3))
            return np.ctypeslib.as_array(result.data, shape=shape).copy()
        finally:
            self._lib.jpeg_free_image(image)
            self._lib.jpeg_free_compressed(comp)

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
        subsampling: int = JPEG_SUBSAMP_444,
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
            dct_method = compressed.get("dct_method", JPEG_DCT_LOEFFLER)
        if colorspace is None:
            colorspace = compressed.get("colorspace", JPEG_COLORSPACE_RGB)
        if subsampling is None:
            subsampling = compressed.get("subsampling", JPEG_SUBSAMP_444)
        if flags is None:
            flags = compressed.get("flags", 0)
        nb_y, nb_c = _block_counts(width, height, colorspace, subsampling)
        _validate_planes(compressed["y_quantized"], compressed.get("cb_quantized"),
                         compressed.get("cr_quantized"), (nb_y, nb_c))

        y_q = np.ascontiguousarray(compressed["y_quantized"].flatten(), dtype=np.int32)

        comp = _JpegCompressed()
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

        buf_size = JPEG_FRAME_HEADER_SIZE + (nb_y + 2 * nb_c) * 191
        if buf_size > 0x7fffffff:
            raise ValueError("Frame exceeds codec size limit")
        buf = (ctypes.c_uint8 * buf_size)()

        n = self._lib.jpeg_frame_encode(ctypes.byref(comp), buf, buf_size)
        if n < 0:
            raise RuntimeError("jpeg_frame_encode failed")

        return bytes(buf[:n])

    # ----------------------------------------------------------------
    #  frame_decode_from_bytes
    # ----------------------------------------------------------------
    def frame_decode_from_bytes(self, data: bytes,
                                width: int = 0, height: int = 0,
                                subsampling: int = JPEG_SUBSAMP_444,
                                colorspace: int = JPEG_COLORSPACE_RGB, *,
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
        comp_ptr = self._lib.jpeg_frame_alloc_compressed(
            width, height, subsampling, colorspace)
        if not comp_ptr:
            raise MemoryError("jpeg_frame_alloc_compressed failed")

        comp_ptr.contents.flags = flags
        buf = (ctypes.c_uint8 * len(data)).from_buffer_copy(data)
        consumed = self._lib.jpeg_frame_decode(buf, len(data), comp_ptr)
        if consumed < 0:
            self._lib.jpeg_free_compressed(comp_ptr)
            raise ValueError("jpeg_frame_decode failed")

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

        self._lib.jpeg_free_compressed(comp_ptr)
        return result

    def version(self) -> str:
        return self._lib.jpeg_version().decode()
