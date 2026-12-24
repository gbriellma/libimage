"""Encodes and decodes video for LoRa. Does not need NumPy: frames are bytes."""

import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "python"))
from libimage.lora import Decoder, Encoder

SIZE = 128


def frame(k):
    """A square that moves over a gradient."""
    return bytes(230 if 2 * k + 10 <= x < 2 * k + 42 and 40 <= y < 72 else 60 + x // 2 for y in range(SIZE) for x in range(SIZE))


with Encoder(SIZE, SIZE, budget=200, floor=26) as encoder, Decoder(SIZE, SIZE) as decoder:
    for k in range(10):
        data = encoder.encode(frame(k))
        picture = decoder.decode(data)
        print(f"frame {k}: {len(data)} bytes, {encoder.info.psnr:.1f} dB, {'ok' if picture == encoder.picture() else 'damaged'}")
