"""Writes a .jpg from a NumPy array."""

import sys
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "python"))
from libimage import LibImage

y, x = np.mgrid[0:240, 0:320]
image = np.dstack([x * 255 // 320, y * 255 // 240, (x // 20 + y // 20) % 2 * 200]).astype(np.uint8)

data = LibImage().encode_jpeg(image, quality=75, optimize=True)
Path("python.jpg").write_bytes(data)
print(f"python.jpg: {len(data)} bytes, from {image.nbytes}")
