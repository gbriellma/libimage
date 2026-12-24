"""Live gray video over LoRa: the codec of include/libimage/lora.h. Works without NumPy; frames are bytes."""

import ctypes
from pathlib import Path

from .loader import load

FRAME_MAX = 4096


class Info(ctypes.Structure):
    """What the codec did in a frame. psnr comes only from the encoder."""

    _fields_ = [("psnr", ctypes.c_float), ("step", ctypes.c_float)] + [
        (name, ctypes.c_int32)
        for name in ("intra", "skipped", "intra_blocks", "split_blocks", "gold_blocks", "size16", "size4")
    ]


class _Rate(ctypes.Structure):
    _fields_ = [("num", ctypes.c_float * 13), ("tries", ctypes.c_int32)]


def _declare(L):
    codec, info = ctypes.c_void_p, ctypes.POINTER(Info)
    L.lora_open.restype = codec
    L.lora_open.argtypes = [ctypes.c_void_p, ctypes.c_int, ctypes.c_int]
    L.lora_close.restype = None
    L.lora_close.argtypes = [codec]
    L.lora_encode.argtypes = [
        codec, ctypes.c_char_p, ctypes.c_int, ctypes.c_float, ctypes.c_char_p, ctypes.c_int, info,
    ]
    L.lora_rate_start.restype = None
    L.lora_rate_start.argtypes = [ctypes.POINTER(_Rate), ctypes.c_float, ctypes.c_float, ctypes.c_float]
    L.lora_encode_rate.argtypes = [
        codec, ctypes.POINTER(_Rate), ctypes.c_char_p, ctypes.c_int, ctypes.c_int,
        ctypes.c_char_p, ctypes.c_int, info,
    ]
    L.lora_decode.argtypes = [codec, ctypes.c_char_p, ctypes.c_int, info]
    L.lora_lost.restype = None
    L.lora_lost.argtypes = [codec]
    L.lora_picture.restype = ctypes.c_void_p
    L.lora_picture.argtypes = [codec]


class _Codec:
    def __init__(self, width=128, height=128, lib_path: str | Path | None = None):
        self._handle = None
        self._lib = load(lib_path)
        _declare(self._lib)
        self.size, self.info = width * height, Info()
        self._handle = self._lib.lora_open(None, width, height)
        if not self._handle:
            raise ValueError("width and height must be multiples of 16, from 16 to 352")

    def close(self) -> None:
        if self._handle:
            self._lib.lora_close(self._handle)
            self._handle = None

    __del__ = close

    def __enter__(self):
        return self

    def __exit__(self, *_):
        self.close()

    def _open(self):
        if not self._handle:
            raise ValueError("the codec is closed")
        return self._handle

    def picture(self) -> bytes:
        """The last frame as the decoder shows it."""
        return ctypes.string_at(self._lib.lora_picture(self._open()), self.size)


class Encoder(_Codec):
    """Spends about `budget` bytes per frame, without going below `floor` dB."""

    def __init__(self, width=128, height=128, budget=650, floor=26, lib_path=None):
        super().__init__(width, height, lib_path)
        self._rate, self._target = _Rate(), budget
        self._out = ctypes.create_string_buffer(FRAME_MAX)
        self._lib.lora_rate_start(self._rate, budget, budget, floor)

    def encode(self, pixels: bytes, intra=False, queued: int | None = None) -> bytes:
        """queued: bytes that still wait for the radio; None if that does not matter."""
        pixels = bytes(pixels)
        if len(pixels) != self.size:
            raise ValueError(f"expected {self.size} bytes")
        n = self._lib.lora_encode_rate(
            self._open(), self._rate, pixels, intra, self._target if queued is None else queued,
            self._out, FRAME_MAX, self.info,
        )
        if n < 0:
            raise RuntimeError("the frame could not be encoded")
        return self._out.raw[:n]


class Decoder(_Codec):
    def decode(self, data: bytes) -> bytes | None:
        """The picture, or None if the data is damaged; then only an intra frame helps."""
        if self._lib.lora_decode(self._open(), bytes(data), len(data), self.info) < 0:
            return None
        return self.picture()

    def lost(self) -> None:
        """A frame did not arrive: the next one must be intra."""
        self._lib.lora_lost(self._open())
