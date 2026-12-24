"""One transmission, from start to stop: the far computer, the two boards and the decoder."""

import base64
import collections
import json
import os
import queue
import struct
import subprocess
import sys
import threading
import time
import zlib
from pathlib import Path

from board import Board

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[2] / "python"))
from libimage.lora import Decoder  # noqa: E402

NEAR_PORT = os.environ.get("LORA_NEAR", "COM4" if os.name == "nt" else "/dev/ttyUSB0")
FAR_HOST = os.environ.get("LORA_FAR_HOST", "")
FAR_PORT = os.environ.get("LORA_FAR_PORT", "/dev/ttyUSB0")
FAR_FOLDER = os.environ.get("LORA_FAR_FOLDER", "lora-camera")
FAR_PYTHON = os.environ.get("LORA_FAR_PYTHON", "python3")
FAR_CAMERA = os.environ.get("LORA_FAR_CAMERA", "/dev/video0")

SIZE = 128 * 128
BUDGET = {5: (650, 650), 7: (235, 250)}  # bytes per frame and bytes waiting, for each SF
FLOOR = 26  # dB
SSH = ["ssh", "-o", "BatchMode=yes", "-o", "ServerAliveInterval=5"]
REASONS = {"radio": "o enlace de rádio caiu", "silence": "faltaram imagens", "asked": "parado"}


def install():
    """Copies to the far computer what runs there."""
    subprocess.run([*SSH, FAR_HOST, f"mkdir -p {FAR_FOLDER}"], check=True)
    files = [str(HERE / name) for name in ("far_camera.py", "board.py", "feed.py")]
    subprocess.run(["scp", "-q", "-o", "BatchMode=yes", *files, f"{FAR_HOST}:{FAR_FOLDER}/"], check=True)


class FarComputer:
    """far_camera.py at the other end of an SSH connection."""

    def __init__(self, events):
        run = f"cd {FAR_FOLDER} && exec systemd-inhibit --what=idle --who=lora-camera --why=live {FAR_PYTHON} far_camera.py"
        self._events, self._outbox = events, queue.Queue(8)
        self._process = subprocess.Popen(
            [*SSH, FAR_HOST, f"sh -c '{run}'"], stdin=subprocess.PIPE, stdout=subprocess.PIPE
        )
        threading.Thread(target=self._read, daemon=True).start()
        threading.Thread(target=self._write, daemon=True).start()
        self.clock, self.trip = 0.0, 9.0  # its clock minus ours, and the fastest answer so far

    def _read(self):
        for line in self._process.stdout:
            try:
                self._events.put(("far", json.loads(line)))
            except ValueError:
                pass
        self._events.put(("far", dict(fault="o outro PC desligou")))

    def _write(self):  # in a thread, because a pipe may block; None closes it
        pipe = self._process.stdin
        try:
            for data in iter(self._outbox.get, None):
                pipe.write(data)
                pipe.flush()
            pipe.close()
        except (OSError, ValueError):
            pass

    def send(self, kind, data):
        try:
            self._outbox.put_nowait(struct.pack("<cI", kind, len(data)) + data)
        except queue.Full:
            pass  # the network is late: this one is lost

    def ping(self):
        self.send(b"P", str(time.time()).encode())

    def pong(self, d):
        now, then = time.time(), float(d["pong"])
        if now - then < self.trip:
            self.trip, self.clock = now - then, d["t"] - (now + then) / 2

    def finish(self):
        while not self._outbox.empty():
            self._outbox.get_nowait()
        self._outbox.put(None)

    def close(self, seconds):
        try:
            self._outbox.put_nowait(None)
        except queue.Full:
            pass
        try:
            self._process.wait(seconds)
        except subprocess.TimeoutExpired:
            self._process.kill()


class Transmission(threading.Thread):
    """Starts again by itself if the radio link breaks."""

    def __init__(self, source, sf, log=None):
        super().__init__(daemon=True)
        self.source, self.sf, self.log = source, sf, log
        self.stopping, self.fresh = threading.Event(), threading.Condition()
        self.state, self.shown = "ligando as placas", None  # shown: measurements and pixels of the last frame
        self.count = self.wrong = self.breaks = 0
        self.watched = time.time()  # when the page last asked for something
        self._times, self._far = collections.deque(maxlen=30), None

    @property
    def on(self):
        return not self.state.startswith("parado")

    def say(self, state):
        with self.fresh:
            self.state = state
            self.fresh.notify_all()

    def camera(self, pixels):
        """A frame of the camera of this computer."""
        if self._far:
            self._far.send(b"F", struct.pack("<d", time.time()) + pixels)

    def stop(self):
        self.stopping.set()
        self.say("parando")

    def run(self):
        near, empty, why = None, 0, ""
        try:
            near = Board(NEAR_PORT)
            near.start()
            while not self.stopping.is_set() and empty < 3:
                before = self.count
                why = self._once(near)
                empty = 0 if self.count > before else empty + 1
                if not self.stopping.is_set():
                    self.breaks += 1
                    self.say(f"ligando de novo ({why})")
            self.say("parado" if self.stopping.is_set() else f"parado: {why}")
        except Exception as e:
            self.say(f"parado: {e or type(e).__name__}")
        finally:
            if near:
                near.close()

    def _once(self, near):
        """Until it breaks or is stopped. Returns why."""
        radio, (budget, target) = f"RADIO 920.0 500 {self.sf} 5 -9", BUDGET[self.sf]
        near.ask(radio)
        near.ask("LISTEN")
        events = queue.Queue()
        self._far = far = FarComputer(events)
        settings = dict(port=FAR_PORT, source=self.source, camera=FAR_CAMERA, radio=radio)
        settings["start"] = f"CAMERA {budget} {target} {FLOOR}"
        far.send(b"S", json.dumps(settings).encode())
        for _ in range(5):
            far.ping()
        decoder, closed = Decoder(), [0.0]
        try:
            return self._follow(near, far, decoder, events, closed)
        finally:
            decoder.close()
            far.close(1 if closed[0] and time.time() >= closed[0] else 6)
            try:
                near.ask("STOP")
            except Exception:
                pass

    def _follow(self, near, far, decoder, events, closed):
        sent, origin, got = {}, {}, 0  # what the far side said of the last 100 frames
        ping, last, why = time.time() + 2, time.time(), ""
        while True:
            now = time.time()
            if now - self.watched > 10 and not self.stopping.is_set():
                self.stop()  # nobody has the page open
            if self.stopping.is_set() and not closed[0]:
                closed[0] = now + 6  # the board still sends what it has
                far.finish()
            if closed[0] and now > closed[0]:
                return "parado"
            if now > ping:
                far.ping()
                ping = now + 2
            if got and not closed[0] and now - last > 8:
                return "nada chega pelo rádio"
            while not near.lines.empty():
                d = near.lines.get_nowait()
                if d is None:
                    raise ConnectionError("a placa deste PC desligou")
                if "error" in d:
                    return f"placa deste PC: {d['error']}"
                if "f" in d:
                    events.put(("near", d))
            try:
                who, d = events.get(timeout=0.004)
            except queue.Empty:
                continue
            if who == "near":
                last, got = time.time(), got + 1
                if not self._show(d, decoder, origin.get(d["f"], {}), sent.get(d["f"], {})):
                    return "um quadro chegou danificado"
            elif "pong" in d:
                far.pong(d)
            elif "fault" in d:
                return d["fault"]
            elif "frame" in d:
                origin[d["frame"]] = d
                origin.pop(d["frame"] - 100, None)
                if d["frame"] == 0:
                    self.say("transmitindo")
            elif "n" in d:
                sent[d["n"]] = d
                sent.pop(d["n"] - 100, None)
            elif "end" in d:
                why = REASONS.get(d["end"], d["end"])
            elif "sent" in d:
                return why

    def _show(self, d, decoder, origin, sent):
        """Decodes the bytes that came from the radio, and compares the picture with the one of the board."""
        data = base64.b64decode(d["data"])
        pixels = decoder.decode(data)
        right = pixels is not None and zlib.crc32(pixels) == d["crc"]
        self.wrong += not right
        if not d["ok"] or pixels is None:
            return False
        now = time.time()
        self.count += 1
        self._times.append(now)
        span = self._times[-1] - self._times[0]
        delay = None
        if origin:
            delay = round(1000 * (now - origin["taken"] + (self._far.clock if self.source == "far" else 0)))
        row = dict(
            k=self.count, right=right, wrong=self.wrong, breaks=self.breaks, bytes=len(data), delay=delay,
            fps=round((len(self._times) - 1) / max(0.01, span), 1) if len(self._times) > 5 else None,
            encode=round(sent["us"] / 1000, 1) if sent else None, decode=round(d["us"] / 1000, 1),
            queued=sent.get("queued"), saving=sent.get("saving"), step=sent.get("step"), psnr=sent.get("psnr"),
            packed=origin.get("packed"), error=origin.get("error"), rssi=d["rssi"], snr=d["snr"],
        )
        if self.log:
            extra = dict(at=now, source=self.source, sf=self.sf, clocks_ms=round(self._far.trip * 500, 1))
            self.log.write(json.dumps(row | extra) + "\n")
            self.log.flush()
        with self.fresh:
            self.shown = (row, pixels)
            self.fresh.notify_all()
        return True
