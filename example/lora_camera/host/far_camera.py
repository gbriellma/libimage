"""Runs on the computer of the board that sends; live_camera.py copies it there and starts it through SSH.

Gives the board the newest frame each time it asks, from the camera of this
computer or from standard input. Needs PyAV, NumPy and pyserial.

Standard input: messages of a type byte, a 32-bit size and data.
  S  settings, in JSON
  F  time (float64) and 128x128 pixels
  P  anything, which comes back with the time of this computer
When the input ends, the board stops and so does this program.
Standard output: lines of JSON.
"""

import json
import os
import queue
import struct
import sys
import threading
import time
import zlib

import feed
import numpy as np
from board import Board

SIZE = 128
PACE = 0.1  # seconds between frames
SILENCE = 10  # the other computer sends something every 2 s


class Newest:
    """The last frame and the time when it was taken."""

    def __init__(self):
        self.pixels, self.when = None, 0.0
        self.leaving = False
        self.changed = threading.Condition()

    def put(self, pixels, when):
        with self.changed:
            self.pixels, self.when = pixels, when
            self.changed.notify_all()

    def leave(self):
        with self.changed:
            self.leaving = True
            self.changed.notify_all()

    def first(self):
        with self.changed:
            if not self.changed.wait_for(lambda: self.pixels is not None or self.leaving, 15):
                raise RuntimeError("nenhuma imagem da câmera")

    def next(self, after, due):
        """A frame newer than `after`, not before the time `due`; the same one again if there is none in 1.5 s."""
        with self.changed:
            self.changed.wait_for(lambda: self.leaving or time.monotonic() >= due, max(0, due - time.monotonic()))
            self.changed.wait_for(lambda: self.leaving or self.when > after, 1.5)
            return self.pixels, self.when


class Computer:
    """The other computer, at the end of the pipes."""

    def __init__(self, newest):
        self.newest, self.settings = newest, queue.Queue()
        self._writing, self._heard = threading.Lock(), time.monotonic()
        threading.Thread(target=self._listen, daemon=True).start()
        threading.Thread(target=self._guard, daemon=True).start()

    def tell(self, **d):
        with self._writing:
            sys.stdout.buffer.write(json.dumps(d).encode() + b"\n")
            sys.stdout.buffer.flush()

    def _leave(self):
        self.newest.leave()
        self.settings.put(None)

    def _take(self, n):
        data = sys.stdin.buffer.read(n)
        if len(data) < n:
            raise EOFError
        return data

    def _listen(self):
        try:
            while True:
                kind, n = struct.unpack("<cI", self._take(5))
                data = self._take(n)
                self._heard = time.monotonic()
                if kind == b"P":
                    self.tell(pong=data.decode(), t=time.time())
                elif kind == b"F" and n == 8 + SIZE * SIZE:
                    pixels = np.frombuffer(data, np.uint8, offset=8).reshape(SIZE, SIZE)
                    self.newest.put(pixels, struct.unpack("<d", data[:8])[0])
                elif kind == b"S":
                    self.settings.put(json.loads(data))
        except EOFError:
            self._leave()

    def _guard(self):
        """The camera does not stay on if the other computer goes away without a word."""
        while time.monotonic() - self._heard < SILENCE:
            time.sleep(1)
        self._leave()
        time.sleep(8)
        os._exit(1)


def film(device, newest, tell):
    """The middle square of the camera, made smaller by averaging."""
    import av

    options = dict(video_size="640x480", framerate="30", input_format="mjpeg")
    try:
        with av.open(device, format="v4l2", options=options) as camera:
            for frame in camera.decode(video=0):
                if newest.leaving:
                    return
                when = time.time()
                gray = frame.to_ndarray(format="gray")
                n = min(gray.shape)
                y, x = (gray.shape[0] - n) // 2, (gray.shape[1] - n) // 2
                square = av.VideoFrame.from_ndarray(np.ascontiguousarray(gray[y : y + n, x : x + n]), "gray")
                newest.put(square.reformat(SIZE, SIZE, "gray", interpolation="AREA").to_ndarray().copy(), when)
        raise OSError("the camera stopped")
    except Exception as e:
        tell(fault=f"câmera: {e}")
        newest.leave()


def send(board, newest, tell):
    """Answers each request of the board with a frame, until it says that it sent everything."""
    used, due, stopped = 0.0, time.monotonic(), False
    while True:
        try:
            d = board.answer(timeout=8)
        except queue.Empty:
            raise RuntimeError("a placa parou de responder") from None
        if "want" not in d:
            tell(**d)
            if "sent" in d:
                return
            continue
        pixels, when = newest.next(used, due)
        if newest.leaving:
            if not stopped:
                board.write(b"FR" + bytes(6))
                stopped = True
            continue
        due = max(due + PACE, time.monotonic() + PACE / 2)
        used = when
        data, error = feed.encode(pixels)
        board.write(b"FR" + struct.pack("<HI", len(data), zlib.crc32(data)) + data)
        tell(frame=d["want"], taken=when, packed=len(data), error=error, bad=d.get("bad", 0))


def main(newest, computer):
    s = computer.settings.get()
    if s is None:
        return
    board = Board(s["port"])
    board.start()
    board.ask(s["radio"])
    if s["source"] == "far":
        threading.Thread(target=film, args=(s["camera"], newest, computer.tell), daemon=True).start()
    newest.first()
    if not newest.leaving:
        board.write(s["start"].encode() + b"\n")
        send(board, newest, computer.tell)


if __name__ == "__main__":
    frames = Newest()
    other = Computer(frames)
    try:
        main(frames, other)
    except Exception as e:
        other.tell(fault=str(e) or type(e).__name__)
    sys.stdout.flush()
    os._exit(0)  # the threads may be blocked in a read
