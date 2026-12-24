"""Images to quantized coefficients and back."""

import ctypes

import numpy as np

from .constants import *  # noqa: F403
from .geometry import _block_counts, _validate_planes
from .structures import _Compressed, _Image, _Params


class Coefficients:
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
