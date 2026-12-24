"""Tests of the Python wrapper. Needs NumPy, Pillow and `make shared`.

Pillow decodes the .jpg files, so this also checks them with libjpeg-turbo.
"""

import io
import sys
import unittest
from pathlib import Path

import numpy as np
from PIL import Image

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "python"))
import libimage_wrapper as limg  # noqa: E402

LIB = limg.LibImage(sys.argv.pop(1) if len(sys.argv) > 1 and sys.argv[1].endswith(".so") else None)

Y, X = np.mgrid[0:45, 0:70]
RGB = np.stack([128 + 90 * np.sin(X / 9), 128 + 80 * np.cos(Y / 8),
                128 + 70 * np.sin((X + Y) / 11)], -1).astype(np.uint8)
GRAY = RGB[..., 0]
FLAT = (np.full(64, 12), np.full(64, 20))


def read(jpeg):
    return np.asarray(Image.open(io.BytesIO(jpeg)))


def error(a, b):
    return np.abs(a.astype(int) - b).mean()


class WrapperTest(unittest.TestCase):
    def test_every_method(self):
        for image in (RGB, GRAY):
            for method in limg.DCT_METHOD_MAP:
                for subsampling in range(3):
                    with self.subTest(shape=image.shape, method=method, subsampling=subsampling):
                        space = int(image.ndim == 2)
                        planes = LIB.compress(image, 70, 45, .2, method, space, subsampling)
                        expected = LIB.decompress(
                            planes["y_quantized"], planes.get("cb_quantized"), planes.get("cr_quantized"),
                            70, 45, .2, method, space, subsampling)
                        for huffman in (False, method != "identity"):
                            frame = LIB.encode_frame(image, .2, method, subsampling, huffman=huffman)
                            np.testing.assert_array_equal(LIB.decode_frame(frame), expected)
                        minimal = LIB.frame_encode_to_bytes(planes)
                        back = LIB.frame_decode_from_bytes(minimal, 70, 45, subsampling, space)
                        np.testing.assert_array_equal(back["y_quantized"], planes["y_quantized"])
                        if method != "identity":
                            decoded = read(LIB.encode_jpeg(image, .2, method, subsampling))
                            self.assertEqual(decoded.shape, image.shape)
                            self.assertLess(error(decoded, image), 12)

    def test_quality_and_tables(self):
        self.assertEqual(LIB.encode_jpeg(RGB, quality=75), LIB.encode_jpeg(RGB, .5))
        self.assertLess(len(LIB.encode_jpeg(RGB, quality=20)), len(LIB.encode_jpeg(RGB, quality=90)))
        jpeg = LIB.encode_jpeg(RGB, 1, tables=FLAT)
        self.assertEqual(set(Image.open(io.BytesIO(jpeg)).quantization[1]), {20})
        frame = LIB.encode_frame(RGB, 1, tables=FLAT)
        short = LIB.encode_frame(RGB, 1, tables=FLAT, omit_tables=True)
        self.assertEqual(len(frame) - len(short), 128)
        np.testing.assert_array_equal(LIB.decode_frame(frame), LIB.decode_frame(short, FLAT))
        with self.assertRaises(RuntimeError):
            LIB.decode_frame(short)
        for bad in ({"quality": 0}, {"quality": 101}, {"tables": (np.zeros(64), FLAT[1])}, {"tables": FLAT[:1]}):
            with self.assertRaises(ValueError):
                LIB.encode_jpeg(RGB, **bad)

    def test_removing_parts(self):
        full = LIB.encode_jpeg(RGB)
        expected = read(full)
        np.testing.assert_array_equal(read(LIB.encode_jpeg(RGB, optimize=True)), expected)
        self.assertLess(len(LIB.encode_jpeg(RGB, optimize=True)), len(full))
        short = LIB.encode_jpeg(RGB, omit_app0=True, omit_huffman_tables=True, omit_quant_tables=True)
        self.assertEqual(len(full) - len(short), 588)
        np.testing.assert_array_equal(read(LIB.jpeg_tables()[:-2] + short[2:]), expected)
        self.assertEqual(read(LIB.encode_jpeg(RGB, subsampling=limg.LIMG_SUBSAMP_400)).shape, GRAY.shape)
        self.assertEqual(LIB.decode_frame(LIB.encode_frame(RGB, subsampling=limg.LIMG_SUBSAMP_400)).shape, GRAY.shape)
        self.assertLess(len(LIB.encode_jpeg(RGB, .1, coefficients=6)), len(LIB.encode_jpeg(RGB, .1)))
        frame = LIB.encode_frame(RGB)
        self.assertEqual(len(frame) - len(LIB.encode_frame(RGB, payload_crc=False)), 4)
        self.assertLess(len(LIB.encode_frame(RGB, huffman=True)), len(frame) // 2)

    def test_errors(self):
        damaged = bytearray(LIB.encode_frame(RGB))
        damaged[40] ^= 1
        with self.assertRaisesRegex(RuntimeError, "hecksum|amaged"):
            LIB.decode_frame(bytes(damaged))
        for call in (lambda: LIB.encode_jpeg(RGB, .2, "identity"), lambda: LIB.encode_jpeg(RGB, 99.)):
            with self.assertRaises(RuntimeError):
                call()
        with self.assertRaises(ValueError):
            LIB.encode_jpeg(RGB.astype(float))


class Lora(unittest.TestCase):
    def test_encoder_and_decoder_follow_each_other(self):
        from libimage.lora import Decoder, Encoder

        y, x = np.mgrid[0:64, 0:96]
        with Encoder(96, 64, budget=300) as encoder, Decoder(96, 64) as decoder:
            for k in range(12):
                frame = (128 + 60 * np.sin((x + k) / 9) + 40 * np.cos(y / 7)).astype(np.uint8)
                data = encoder.encode(frame.tobytes())
                self.assertEqual(decoder.decode(data), encoder.picture())
                self.assertGreaterEqual(encoder.info.psnr, 26)
            decoder.lost()
            self.assertIsNone(decoder.decode(encoder.encode(frame.tobytes())))
            self.assertIsNotNone(decoder.decode(encoder.encode(frame.tobytes(), intra=True)))
        with self.assertRaises(ValueError):
            Decoder(100, 64)
        for call in (decoder.lost, decoder.picture, lambda: decoder.decode(data), lambda: encoder.encode(frame.tobytes())):
            self.assertRaises(ValueError, call)


if __name__ == "__main__":
    print("libimage", LIB.version())
    unittest.main()
