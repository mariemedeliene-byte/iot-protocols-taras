"""Мінімальний MQTT 3.1.1 клієнт на сокетах (QoS 0/1 підписка, без зовнішніх залежностей)."""
import socket
import struct
import time


def _enc_len(n: int) -> bytes:
    out = bytearray()
    while True:
        b = n % 128
        n //= 128
        out.append(b | (0x80 if n else 0))
        if not n:
            return bytes(out)


def _str(s: str) -> bytes:
    b = s.encode("utf-8")
    return struct.pack("!H", len(b)) + b


class MiniMqtt:
    def __init__(self, host: str, port: int = 1883, client_id: str = "ws-tool", keepalive: int = 30):
        self.sock = socket.create_connection((host, port), timeout=10)
        self.keepalive = keepalive
        body = _str("MQTT") + bytes([4, 0x02]) + struct.pack("!H", keepalive) + _str(client_id)
        self.sock.sendall(bytes([0x10]) + _enc_len(len(body)) + body)
        t, payload = self.read_packet()
        if t != 2 or len(payload) < 2 or payload[1] != 0:
            raise ConnectionError(f"CONNACK відхилено: {payload!r}")
        self._pid = 0
        self._last = time.time()

    def _recv(self, n: int) -> bytes:
        buf = b""
        while len(buf) < n:
            chunk = self.sock.recv(n - len(buf))
            if not chunk:
                raise ConnectionError("з'єднання закрито брокером")
            buf += chunk
        return buf

    def read_packet(self):
        first = self._recv(1)[0]
        mult, length = 1, 0
        while True:
            b = self._recv(1)[0]
            length += (b & 0x7F) * mult
            mult *= 128
            if not b & 0x80:
                break
        return first, self._recv(length) if length else b""

    def subscribe(self, topic: str, qos: int = 1):
        self._pid += 1
        body = struct.pack("!H", self._pid) + _str(topic) + bytes([qos])
        self.sock.sendall(bytes([0x82]) + _enc_len(len(body)) + body)

    def publish(self, topic: str, payload: str, retain: bool = False):
        body = _str(topic) + payload.encode("utf-8")
        self.sock.sendall(bytes([0x30 | (1 if retain else 0)]) + _enc_len(len(body)) + body)

    def messages(self, duration: float):
        """Генератор (topic, payload, qos, retain, час отримання) протягом duration секунд."""
        end = time.time() + duration
        while time.time() < end:
            self.sock.settimeout(max(0.1, min(1.0, end - time.time())))
            try:
                first, data = self.read_packet()
            except socket.timeout:
                if time.time() - self._last > self.keepalive / 2:
                    self.sock.sendall(b"\xc0\x00")
                    self._last = time.time()
                continue
            if first >> 4 == 3:
                qos = (first >> 1) & 3
                tlen = struct.unpack("!H", data[:2])[0]
                topic = data[2:2 + tlen].decode("utf-8", "replace")
                pos = 2 + tlen
                if qos:
                    pid = data[pos:pos + 2]
                    pos += 2
                    self.sock.sendall(b"\x40\x02" + pid)  # PUBACK
                yield topic, data[pos:].decode("utf-8", "replace"), qos, bool(first & 1), time.time()

    def close(self):
        try:
            self.sock.sendall(b"\xe0\x00")
        finally:
            self.sock.close()
