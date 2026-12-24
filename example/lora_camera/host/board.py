"""A board on a serial port: commands out, lines of JSON in."""

import json
import queue
import threading


class Board:
    def __init__(self, port):
        import serial

        self.lines, self._closing = queue.Queue(), False
        self._port = p = serial.Serial()
        p.port, p.baudrate, p.timeout = port, 921600, 0.02
        p.dtr = p.rts = False  # they would reset the board
        p.open()
        self._reader = threading.Thread(target=self._read, daemon=True)
        self._reader.start()

    def _read(self):
        rest = b""
        while not self._closing:
            try:
                rest += self._port.read(max(1, self._port.in_waiting))
            except OSError:  # unplugged
                break
            *lines, rest = rest.split(b"\n")
            for line in lines:
                try:
                    self.lines.put(json.loads(line))
                except ValueError:
                    pass  # boot messages
        self.lines.put(None)

    def write(self, data):
        self._port.write(data)

    def answer(self, timeout=10):
        d = self.lines.get(timeout=timeout)
        if d is None:
            raise ConnectionError("a placa desligou")
        if "error" in d:
            raise RuntimeError(f"placa: {d['error']} ({d.get('code')})")
        return d

    def ask(self, command, timeout=10):
        while not self.lines.empty():
            self.lines.get()
        self.write(command.encode() + b"\n")
        return self.answer(timeout)

    def start(self):
        """Waits for the board, which may be starting."""
        for _ in range(8):
            try:
                return self.ask("INFO", 1)
            except (queue.Empty, RuntimeError):
                pass
        raise ConnectionError("a placa não responde")

    def close(self):
        """The reader ends first: on Windows, closing the port during a read lets the system write in freed memory."""
        self._closing = True
        self._reader.join()
        self._port.close()
