"""Sends an image as a frame that carries its own parameters, and decodes it."""

import sys
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "python"))
from libimage import LibImage

lib = LibImage()
y, x = np.mgrid[0:96, 0:128]
image = np.dstack([x * 2, y * 2, x + y]).astype(np.uint8)

frame = lib.encode_frame(image, dct_method="silveira_j7", huffman=True)
decoded = lib.decode_frame(frame)
print(f"{len(frame)} bytes, decoded to {decoded.shape}")
