"""Checks of the size of an image and of its planes of coefficients."""

import numpy as np

from .constants import *  # noqa: F403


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
