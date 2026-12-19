"""Fly the LiteWing drone through flipzero's USB port, with cflib.

    import cflib.crtp
    import flipzero_link

    cflib.crtp.init_drivers()
    flipzero_link.register()
    uri = "flipzero://"          # was "udp://192.168.43.42:2390"

Everything else (SyncCrazyflie, Commander, logging, ...) stays the same.
"flipzero:///dev/cu.usbmodem1101" picks a port when several are plugged in.

Check the connection:  python flipzero_link.py
Needs:                 pip install pyserial   (plus cflib to fly)
"""
import os
import queue
import struct
import sys
import threading
import time

import serial
from serial.tools import list_ports

SCHEME = "flipzero://"
HELLO, TO_DRONE, STATUS, FROM_DRONE = 0x01, 0x02, 0x81, 0x82
HELLO_EVERY = 0.5    # s; flipzero forwards packets only while it hears these
LOST_AFTER = 2.0     # s without an answer from flipzero: report the link as lost


def crc16(data):
    crc = 0xFFFF
    for b in data:
        crc ^= b << 8
        for _ in range(8):
            crc = ((crc << 1) ^ 0x1021 if crc & 0x8000 else crc << 1) & 0xFFFF
    return crc


def encode(kind, payload):
    raw = bytes([kind]) + payload
    raw += struct.pack("<H", crc16(raw))
    out = bytearray()
    for part in raw.split(b"\0"):          # COBS; frames are far below 254 bytes
        out.append(len(part) + 1)
        out += part
    return b"\0" + bytes(out) + b"\0"


def decode(frame):
    """(kind, payload), or None if this isn't a valid frame (e.g. log text)."""
    raw, i = bytearray(), 0
    while i < len(frame):
        code = frame[i]
        if code == 0 or i + code > len(frame):
            return None
        raw += frame[i + 1:i + code]
        i += code
        if i < len(frame):
            raw.append(0)
    if len(raw) < 3 or struct.unpack("<H", raw[-2:])[0] != crc16(raw[:-2]):
        return None
    return raw[0], bytes(raw[1:-2])


def find_ports():
    """USB ports of plugged-in ESP32 boards with built-in USB (flipzero is one)."""
    return [p.device for p in list_ports.comports() if p.vid == 0x303A and p.pid == 0x1001]


class Dongle:
    """The USB connection to flipzero. Callbacks run in the reader thread."""

    def __init__(self, port=None, on_packet=None, on_lost=None):
        if not port:
            ports = find_ports()
            if len(ports) != 1:
                raise OSError("flipzero not found on USB" if not ports else
                              "Several boards found, pick one: " + ", ".join(SCHEME + p for p in ports))
            port = ports[0]
        self.port = port
        self.on_packet = on_packet
        self.on_lost = on_lost
        self.status = None           # last status dict from flipzero
        self.usb_ms = None           # last USB round trip
        self._sent = {}
        self._token = 0
        self._lock = threading.Lock()
        self._open = True
        # Leave DTR and RTS on, the defaults: switching them off one after the
        # other restarts flipzero, which would cut the drone's link.
        # exclusive: two programs must not steal each other's packets.
        self._ser = serial.Serial(port, 115200, timeout=0.2, write_timeout=0.5,
                                  exclusive=True if os.name == "posix" else None)
        self._heard = time.monotonic()
        self._threads = [threading.Thread(target=t, daemon=True) for t in (self._read, self._hello)]
        for t in self._threads:
            t.start()

    def wait_ready(self, timeout=2.0):
        end = time.monotonic() + timeout
        while self.status is None and self._open and time.monotonic() < end:
            time.sleep(0.01)
        return self.status is not None

    def send(self, packet):
        self._write(encode(TO_DRONE, bytes(packet)))

    def close(self):
        self._open = False
        for t in self._threads:
            if t is not threading.current_thread():
                t.join(1.0)
        self._ser.close()

    def _write(self, data):
        with self._lock:
            self._ser.write(data)

    def _lost(self, why):
        if self._open:
            self._open = False
            if self.on_lost:
                self.on_lost(why)

    def hello(self):
        self._token = (self._token + 1) & 0xFFFFFFFF
        self._sent = {self._token: time.perf_counter()}
        self._write(encode(HELLO, struct.pack("<I", self._token)))

    def _hello(self):
        try:
            while self._open:
                self.hello()
                time.sleep(HELLO_EVERY)
                if time.monotonic() - self._heard > LOST_AFTER:
                    return self._lost("flipzero stopped answering on USB")
        except (OSError, serial.SerialException) as e:
            self._lost(f"flipzero USB connection lost: {e}")

    def _read(self):
        buf = bytearray()
        try:
            while self._open:
                buf += self._ser.read(max(1, self._ser.in_waiting))
                while (end := buf.find(0)) >= 0:
                    frame, buf = bytes(buf[:end]), buf[end + 1:]
                    got = decode(frame) if frame else None
                    if got:
                        self._handle(*got)
                if len(buf) > 4096:      # only log text, no frames
                    buf.clear()
        except (OSError, serial.SerialException, TypeError) as e:
            self._lost(f"flipzero USB connection lost: {e}")

    def _handle(self, kind, p):
        self._heard = time.monotonic()
        if kind == FROM_DRONE and self.on_packet:
            self.on_packet(p)
        elif kind == STATUS and len(p) == 18:
            token, flags, rssi, up, down, dropped = struct.unpack("<IBbIII", p)
            if token in self._sent:
                self.usb_ms = (time.perf_counter() - self._sent[token]) * 1000
            self.status = {"hub": bool(flags & 1), "drone": bool(flags & 2), "rssi": rssi,
                           "to_drone": up, "from_drone": down, "dropped": dropped}


def register():
    """Add flipzero:// to cflib. Call after cflib.crtp.init_drivers()."""
    import cflib.crtp
    from cflib.crtp.crtpdriver import CRTPDriver
    from cflib.crtp.crtpstack import CRTPPacket
    from cflib.crtp.exceptions import WrongUriType

    if any(c.__name__ == "FlipzeroDriver" for c in cflib.crtp.CLASSES):
        return

    class FlipzeroDriver(CRTPDriver):
        def __init__(self):
            super().__init__()
            self.needs_resending = True     # Wi-Fi to the drone can lose packets
            self._dongle = None
            self._on_error = None
            self._in = queue.Queue()

        def connect(self, uri, radio_link_statistics_callback, link_error_callback):
            if not uri.startswith(SCHEME):
                raise WrongUriType("Not a flipzero URI")
            self.uri = uri
            self._on_error = link_error_callback
            self._dongle = Dongle(uri[len(SCHEME):] or None, self._packet, self._error)
            if not self._dongle.wait_ready():
                self.close()
                raise OSError("flipzero doesn't answer on USB (firmware older than 0.11?)")
            if not self._dongle.status["hub"]:
                self.close()
                raise OSError("flipzero's hub network is off: switch it on in the Wi-Fi tab")

        def _packet(self, data):
            self._in.put(CRTPPacket(data[0], list(data[1:])))

        def _error(self, why):
            if self._on_error:
                self._on_error(why)

        def send_packet(self, pk):
            dongle = self._dongle
            if dongle is None:
                return
            try:
                dongle.send(bytes([pk.header]) + bytes(pk.data))
            except (OSError, serial.SerialException) as e:
                self._error(f"Could not send to flipzero: {e}")

        def receive_packet(self, wait=0):
            try:
                if wait == 0:
                    return self._in.get(False)
                return self._in.get(True, None if wait < 0 else wait)
            except queue.Empty:
                return None

        def get_status(self):
            return "flipzero on " + ", ".join(find_ports()) if find_ports() else "No flipzero found"

        def get_name(self):
            return "flipzero"

        def scan_interface(self, address=None):
            ports = find_ports()
            return [[SCHEME if len(ports) == 1 else SCHEME + p, "flipzero USB"] for p in ports]

        def close(self):
            dongle, self._dongle = self._dongle, None
            if dongle:
                dongle.close()

    cflib.crtp.CLASSES.append(FlipzeroDriver)


def _stats(ms):
    ms = sorted(ms)
    return f"median {ms[len(ms) // 2]:.1f} ms, 95% under {ms[int(len(ms) * .95)]:.1f} ms, worst {ms[-1]:.1f} ms"


def check(port=None, count=200):
    """Measure USB and drone round trips. Sends no flight commands."""
    echoes = queue.Queue()
    d = Dongle(port, on_packet=lambda p: echoes.put((time.perf_counter(), p)))
    try:
        if not d.wait_ready():
            sys.exit("flipzero doesn't answer on USB (firmware older than 0.11?)")
        usb = []
        for _ in range(100):
            d.usb_ms = None
            d.hello()
            end = time.monotonic() + 0.2
            while d.usb_ms is None and time.monotonic() < end:
                time.sleep(0.0002)
            if d.usb_ms is not None:
                usb.append(d.usb_ms)
        print(f"USB to flipzero:  {len(usb)}/100 answered" + (f", {_stats(usb)}" if usb else ""))
        s = d.status
        print(f"Hub: {'on' if s['hub'] else 'OFF'}   Drone at 192.168.43.42: "
              + (f"connected, {s['rssi']} dBm" if s["drone"] else "not found"))
        rtt = []
        for i in range(count):           # CRTP link echo: port 15, channel 0
            tag = struct.pack("<I", i)
            t0 = time.perf_counter()
            d.send(b"\xf0" + tag)
            end = t0 + 0.25
            while (left := end - time.perf_counter()) > 0:
                try:
                    t, p = echoes.get(timeout=left)
                except queue.Empty:
                    break
                if p[0] & 0xF3 == 0xF0 and p[1:5] == tag:
                    rtt.append((t - t0) * 1000)
                    break
            time.sleep(0.01)
            if i == 19 and not rtt:
                count = 20
                break
        print(f"Drone round trip: {len(rtt)}/{count} answered" + (f", {_stats(rtt)}" if rtt else ""))
        print(f"Counters: {d.status}")
        return bool(rtt)
    finally:
        d.close()


if __name__ == "__main__":
    sys.exit(0 if check(sys.argv[1] if len(sys.argv) > 1 else None) else 1)
