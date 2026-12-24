"""Packs a gray frame for the serial port: the encoder of lora_feed_decode() of the library."""

import numpy as np

ERRORS = (0, 1, 2, 3, 4, 5, 6, 7, 10, 15, 23, 31, 63)


def _codes(pixels, error):
    """Differences to a guess from the neighbours, as in JPEG-LS, folded into numbers from zero up."""
    y = (pixels.astype(np.int32) + error) // (2 * error + 1)
    left = np.empty_like(y)
    left[:, 1:] = y[:, :-1]
    left[1:, 0] = y[:-1, 0]
    left[0, 0] = 0
    up = left.copy()
    up[1:] = y[:-1]
    corner = up.copy()
    corner[1:, 1:] = y[:-1, :-1]
    low, high = np.minimum(left, up), np.maximum(left, up)
    d = y - np.where(corner >= high, low, np.where(corner <= low, high, left + up - corner))
    return np.where(d < 0, -2 * d - 1, 2 * d)


def encode(pixels, limit=7000):
    """The frame with the smallest error of a pixel that takes no more than `limit` bytes.

    Pure noise may take a little more, and only arrives later. Returns the bytes and the error."""
    if pixels.shape[1] % 16:
        raise ValueError("the width must be a multiple of 16")
    for error in ERRORS:
        z = _codes(pixels, error).reshape(-1, 16)
        sizes = np.stack([(z >> k).sum(1) + 16 * (1 + k) for k in range(8)])
        k, bits = sizes.argmin(0), 3 + sizes.min(0)
        if 1 + (bits.sum() + 7) // 8 <= limit:
            break
    out = np.zeros(bits.sum(), np.uint8)
    start = np.r_[0, np.cumsum(bits)[:-1]]
    for i in range(3):
        out[start + i] = k >> (2 - i) & 1
    each = k[:, None]
    unary = z >> each
    length = unary + 1 + each
    one = start[:, None] + 3 + np.cumsum(length, 1) - length + unary
    out[one] = 1
    for i in range(7):  # the i lowest bits of each code
        use = np.broadcast_to(each > i, z.shape)
        out[(one + each - i)[use]] = (z >> i & 1)[use]
    return bytes([error]) + np.packbits(out).tobytes(), error
