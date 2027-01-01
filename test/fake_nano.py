#!/usr/bin/env python3
"""A fake VCX Nano on a pty, and Tech3Win's SW-CAN and HS-CAN opens through the driver.

The frames the driver sends are checked against what VXDIAG's own driver sent a GM Nano
for the same calls (its log of a 2010 9-3, 2026-11-15).  The device side answers every
command with status 00 and speaks the PASSTHRU session handshake the way the firmware
does: the key is GETINFO bytes 16..23 followed by the DH secret (g 5, p 2^64-59).

    python3 test/fake_nano.py build/linux/libj2534_vcxnano.so

With --usb the driver gets the fake as Android's usbfs fd (LD_PRELOAD test/usbfs_shim.c), and
with --booting it doesn't answer the first two GETINFOs.  With --tcp it is a VCX SE: the name and
firmware of a real one's reply (log of 2027-01-01), on a TCP port.
"""
import ctypes as C
import os
import socket
import struct
import sys
import threading
import time

DELTA = 0x9E3779B9
MARKER = 0xA567A567
M32 = 0xFFFFFFFF


def xxtea(data, key, decrypt):
    w = list(struct.unpack("<%dI" % (len(data) // 4), data))
    k = struct.unpack("<4I", key)
    n = len(w)
    rounds = 64 + 52 // n

    def mx(z, y, s, i, e):
        return ((((z >> 5) ^ (y << 2)) + ((y >> 3) ^ (z << 4))) ^ ((y ^ s) + (z ^ k[(i & 3) ^ e]))) & M32

    if not decrypt:
        s, z = 0, w[-1]
        for _ in range(rounds):
            s = (s + DELTA) & M32
            e = (s >> 2) & 3
            for i in range(n - 1):
                w[i] = (w[i] + mx(z, w[i + 1], s, i, e)) & M32
                z = w[i]
            w[-1] = (w[-1] + mx(z, w[0], s, n - 1, e)) & M32
            z = w[-1]
    else:
        s, y = (rounds * DELTA) & M32, w[0]
        while s:
            e = (s >> 2) & 3
            for i in range(n - 1, 0, -1):
                w[i] = (w[i] - mx(w[i - 1], y, s, i, e)) & M32
                y = w[i]
            w[0] = (w[0] - mx(w[-1], y, s, 0, e)) & M32
            y = w[0]
            s = (s - DELTA) & M32
    return struct.pack("<%dI" % n, *w)


def frame(content):
    content = bytes(content) + bytes([sum(content) & 0xFF])
    out = bytearray([0xBB])
    for b in content:
        out += bytes([0xDD, ~b & 0xFF]) if b in (0xBB, 0xDD, 0xEE) else bytes([b])
    return bytes(out + b"\xBB")


# 64 info bytes in the layout of the real reply: name at 28, firmware version at 60
INFO = bytearray(64)
INFO[16:24] = bytes.fromhex("1122334455667788")
INFO[28:36] = b"VCX-NANO"
INFO[60:64] = bytes([1, 9, 4, 2])
P = 2**64 - 59


def seal(plain, key):
    tail = struct.pack("<I", MARKER) + bytes(12)
    return xxtea(plain + tail, key, False)


class Nano(threading.Thread):
    def __init__(self, fd, booting):
        super().__init__(daemon=True)
        self.fd = fd
        self.booting = booting
        self.key = None
        self.exchanges = 0
        self.got = []  # (cmd_hi, cmd_lo, chan, payload) from the host
        self.params = {}  # chan -> comm-params since its open
        self.starts = []  # (chan, CAN controller, baud) of every START
        self.lock = threading.Lock()

    # a real Nano sends one byte status frames (9B) of its own between the others
    def send(self, cmd_hi, cmd_lo, chan, payload):
        status = b"".join(frame([0x80, 0x61, 0, c, 0x9B]) for c in range(3))
        os.write(self.fd, status + frame(bytes([0x80, cmd_hi, cmd_lo, chan]) + bytes(payload)) + status)

    def answer(self, hi, lo, ch, p):
        if lo == 0x00:  # a message for the bus: no reply
            return
        if lo == 0x8C and self.booting:
            self.booting -= 1
            return
        if lo == 0x8C:
            return self.send(hi, lo, ch, b"\x00" + INFO)
        if lo == 0xA0:
            self.exchanges += 1
            secret = 0x1234567 + self.exchanges
            host = struct.unpack("<Q", p)[0]
            assert 1 < host < P - 1, host
            self.key = bytes(INFO[16:24]) + struct.pack("<Q", pow(host, secret, P))
            return self.send(hi, lo, ch, b"\x00" + struct.pack("<Q", pow(5, secret, P)))
        if lo in (0x84, 0xA1, 0xA2):
            plain = xxtea(bytes(p), self.key, True)
            name, mark = (plain[0x88:0x90], plain[0x90:0x94]) if lo == 0xA1 else (plain[:8], plain[16:20])
            if name != b"PASSTHRU" or mark != struct.pack("<I", MARKER):
                return self.send(hi, lo, ch, b"\xFE")
            return self.send(hi, lo, ch, b"\x00" + (b"" if lo == 0xA1 else seal(b"PASSTHRU" + bytes(8), self.key)))
        if lo == 0x86:
            return self.send(hi, lo, ch, bytes([0, 0, 0, 0x2E, 0x43]))
        if lo == 0x40:
            self.params[ch] = {}
        elif lo == 0x45:
            self.params[ch].update(struct.iter_unpack(">HI", p))
        elif lo == 0x42:
            self.starts.append((ch, self.params[ch].get(0x100, 0), self.params[ch].get(3)))
        self.send(hi, lo, ch, b"\x00")

    def run(self):
        if not isinstance(self.fd, socket.socket):
            return self.talk()
        server = self.fd
        while True:  # the driver connects again for every try
            self.link = server.accept()[0]
            self.fd = self.link.fileno()
            self.talk()

    def talk(self):
        buf, esc, started = bytearray(), False, False
        while True:
            try:
                data = os.read(self.fd, 4096)
            except OSError:
                return
            if not data:
                return
            if os.environ.get("FAKE_DEBUG"):
                print("host>", data.hex(), file=sys.stderr)
            for b in data:
                if b == 0xBB:
                    if started and len(buf) >= 5:
                        c = bytes(buf)
                        assert sum(c[:-1]) & 0xFF == c[-1], c.hex()
                        with self.lock:
                            self.got.append((c[1], c[2], c[3], c[4:-1]))
                        self.answer(c[1], c[2], c[3], c[4:-1])
                    buf, esc, started = bytearray(), False, True
                elif esc:
                    buf.append(~b & 0xFF)
                    esc = False
                elif b == 0xDD:
                    esc = True
                elif started:
                    buf.append(b)

    def frames(self):
        with self.lock:
            return list(self.got)


class Msg(C.Structure):
    _fields_ = [("ProtocolID", C.c_uint32), ("RxStatus", C.c_uint32), ("TxFlags", C.c_uint32),
                ("Timestamp", C.c_uint32), ("DataSize", C.c_uint32), ("ExtraDataIndex", C.c_uint32),
                ("Data", C.c_uint8 * 4128)]


class SConfig(C.Structure):
    _fields_ = [("Parameter", C.c_uint32), ("Value", C.c_uint32)]


class SConfigList(C.Structure):
    _fields_ = [("NumOfParams", C.c_uint32), ("ConfigPtr", C.POINTER(SConfig))]


CAN, SW_CAN_PS = 5, 0x8008
CAN_ID_BOTH, SW_CAN_HV_TX, SW_CAN_HV_RX = 0x800, 0x400, 0x10000
SET_CONFIG, LOOPBACK, J1962_PINS, PASS_FILTER = 2, 3, 0x8001, 1


def msg(proto, data, flags=0):
    m = Msg(ProtocolID=proto, TxFlags=flags, DataSize=len(data))
    m.Data[: len(data)] = list(data)
    return m


def main():
    lib = C.CDLL(os.path.abspath(sys.argv[1]))
    if "--tcp" in sys.argv:
        INFO[28:36], INFO[60:64] = b"VCX-PLUS", bytes([1, 9, 6, 0])
        server = socket.create_server(("127.0.0.1", 0))
        path = b"tcp:127.0.0.1:%d" % server.getsockname()[1]
        master = server
    elif "--usb" in sys.argv:
        near, far = socket.socketpair()
        master, path = far.fileno(), b"usbfd:%d" % near.detach()
    else:
        master, slave = os.openpty()
        path = os.ttyname(slave).encode()
    nano = Nano(master, 2 if "--booting" in sys.argv else 0)
    nano.start()

    def ok(rc, what):
        if rc:
            err = C.create_string_buffer(256)
            lib.PassThruGetLastError(err)
            raise SystemExit(f"{what}: {rc:#x} {err.value.decode(errors='replace')}")

    def config(ch, param, value):
        p = SConfig(param, value)
        ok(lib.PassThruIoctl(ch, SET_CONFIG, C.byref(SConfigList(1, C.pointer(p))), None),
           f"SET_CONFIG {param:#x}")

    def opened(proto, baud, pins):
        ch = C.c_uint32()
        ok(lib.PassThruConnect(dev, proto, CAN_ID_BOTH, baud, C.byref(ch)), "PassThruConnect")
        if pins:
            config(ch.value, J1962_PINS, pins)
        config(ch.value, LOOPBACK, 0)
        all4, fid = msg(proto, bytes(4)), C.c_uint32()
        ok(lib.PassThruStartMsgFilter(ch.value, PASS_FILTER, C.byref(all4), C.byref(all4), None,
                                      C.byref(fid)), "PassThruStartMsgFilter")
        return ch.value

    dev = C.c_uint32()
    ok(lib.PassThruOpen(path, C.byref(dev)), "PassThruOpen")
    sw = opened(SW_CAN_PS, 33333, 0x0100)
    hs = opened(CAN, 500000, None)
    n = C.c_uint32(1)
    ok(lib.PassThruWriteMsgs(sw, C.byref(msg(SW_CAN_PS, bytes([0, 0, 1, 0]), SW_CAN_HV_TX)),
                             C.byref(n), 100), "HV wake")
    n.value = 1
    ok(lib.PassThruWriteMsgs(sw, C.byref(msg(SW_CAN_PS, bytes.fromhex("00000101fe013e0000000000"))),
                             C.byref(n), 100), "tester present")
    time.sleep(0.2)

    # the bus answers on SW-CAN: one frame in high voltage mode, one ordinary
    nano.send(0, 0x00, 0, bytes.fromhex("00001000 0004 00000100"))
    nano.send(0, 0x00, 0, bytes.fromhex("00000000 000c 00000641 0201600000000000"))
    got = (Msg * 8)()
    n.value = 8
    rc = lib.PassThruReadMsgs(sw, got, C.byref(n), 500)
    rx = [(got[i].RxStatus, bytes(got[i].Data[: got[i].DataSize]).hex()) for i in range(n.value)]

    frames = nano.frames()
    sent = [(lo, ch, p.hex()) for hi, lo, ch, p in frames]
    tx = [(hi, ch, p.hex()) for hi, lo, ch, p in frames if lo == 0x00]
    want = [
        ("SW-CAN open, engine 0x8101", (0x40, 0, "00008101") in sent),
        ("SW-CAN params as VXDIAG sent them: 33333 baud, pin 1, controller 2",
         any(lo == 0x45 and ch == 0 and "0003000082350002010000000100" "00000002" in p for lo, ch, p in sent)),
        ("HS-CAN open", (0x40, 1, "00008101") in sent),
        ("HS-CAN 500000 baud", any(lo == 0x45 and ch == 1 and p.startswith("00030007a120") for lo, ch, p in sent)),
        ("SW-CAN never started on the HS controller, which would retune it to 33333",
         nano.starts == [(0, 2, 33333), (1, 0, 500000)]),
        ("HV wake with the firmware's flag 0x1000", any(ch == 0 and p == "0000100000040000" "0100" for hi, ch, p in tx)),
        ("tester present without flags", any(ch == 0 and p == "00000000000c00000101fe013e0000000000" for hi, ch, p in tx)),
        ("HV frame read as SW_CAN_HV_RX", (SW_CAN_HV_RX, "00000100") in rx),
        ("ordinary frame read without flags", (0, "000006410201600000000000") in rx),
    ]
    for name, good in want:
        print(("ok    " if good else "FAIL  ") + name)
    if not all(g for _, g in want):
        print("ReadMsgs rc", rc, rx)
        print("starts", nano.starts)
        for f in frames:
            print("  %02x %02x %02x %s" % (f[0], f[1], f[2], f[3].hex()))
        raise SystemExit(1)
    if "--tcp" in sys.argv:  # the box goes away in the middle of a session
        nano.link.shutdown(socket.SHUT_RDWR)
        time.sleep(0.3)
        n.value = 1
        rc = lib.PassThruWriteMsgs(sw, C.byref(msg(SW_CAN_PS, bytes(8))), C.byref(n), 100)
        print(("ok    " if rc else "FAIL  ") + f"write after the connection dropped is refused ({rc:#x})")
        lib.PassThruClose(dev.value)
        raise SystemExit(not rc)
    lib.PassThruDisconnect(hs)
    lib.PassThruDisconnect(sw)
    ok(lib.PassThruClose(dev.value), "PassThruClose")


if __name__ == "__main__":
    main()
