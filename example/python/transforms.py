"""Quality of the same image with each transform."""

import sys
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "python"))
from libimage import LibImage

lib = LibImage()
y, x = np.mgrid[0:96, 0:128]
image = np.dstack([x * 2, y * 2, 128 + 60 * np.sin(x / 5)]).astype(np.uint8)

for name in ("loeffler", "matrix", "rdct", "silveira_j3", "silveira_j7"):
    result = lib.process_image(image, width=128, height=96, quality_factor=0.5, dct_method=name)
    error = np.mean((image.astype(float) - result["recon_rgb"]) ** 2)
    print(f"{name:12} {10 * np.log10(255**2 / error):.1f} dB")
