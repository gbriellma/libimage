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

if __package__:
    from .libimage.constants import *  # noqa: F403
    from .libimage.image import LibImage  # noqa: F401
else:
    from libimage.constants import *  # noqa: F403
    from libimage.image import LibImage  # noqa: F401
