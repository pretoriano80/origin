#!/usr/bin/env python3
"""server.py NNTP_PORT HTTP_PORT FIXTURES: a tiny Usenet server (NNTP: AUTHINFO, BODY, STAT, QUIT; user "viewer",
password "s3cretpw") and the NZBs pointing at its posts over HTTP, for tests/usenet/run.sh. Every release is made here,
from fixed bytes: a video file, the same video stored in RAR 4 volumes and in obfuscated RAR 5 volumes, one with a part
missing, one compressed, one with a second archive beside the film's, and one of 60 volumes. The videos are written to
FIXTURES/<name>.bin, for the test to compare what it reads. The HTTP side also takes orders: /ctl?down=1 (every
connection is cut and new ones refused; 0: back), /ctl?max=N (more connections than N are refused, as "481 too many
connections"), /ctl?hang=1 (the first NNTP server goes silent; a second one, at HTTP_PORT + 1, does not), /ctl?hangnzb=1
(no NZB is answered), /ctl?reset=1, and /asked (the Message-IDs whose bodies were sent since the reset, in order)."""
import http.server
import os
import random
import socket
import socketserver
import sys
import threading
import time
import zlib

NNTP_PORT, HTTP_PORT, FIX = int(sys.argv[1]), int(sys.argv[2]), sys.argv[3]
USER, PASSWORD = "viewer", "s3cretpw"
PART = 4000  # decoded bytes per post: small, so reads cross many parts
ctl = {"down": 0, "max": 1000, "hang": 0, "hangnzb": 0}
live = set()  # the NNTP connections open now
asked = []
articles = {}  # Message-ID -> the body as sent (yEnc, CRLF lines, not yet dot-stuffed)
nzbs = {}


PLUS42 = bytes((b + 42) & 0xFF for b in range(256))


def yenc(data, name, part, total, begin, size):
    out = bytearray()
    line = 0
    plain = data.translate(PLUS42)
    if len(data) > 100000 and not any(c in plain for c in (0, 9, 10, 13, 32, 46, 61)):  # (the big ones: no escapes)
        out = b"".join(plain[k:k + 128] + b"\r\n" for k in range(0, len(plain), 128))
        data_loop = b""
    else:
        data_loop = data
    for i, b in enumerate(data_loop):
        c = (b + 42) & 0xFF
        first = line == 0
        last = i == len(data) - 1 or line == 127
        if c in (0, 10, 13, 61) or (c in (9, 32) and (first or last)):  # (a leading dot stays: dot-stuffed)
            out += bytes([61, (c + 64) & 0xFF])
            line += 2
        else:
            out.append(c)
            line += 1
        if line >= 128:
            out += b"\r\n"
            line = 0
    if line:
        out += b"\r\n"
    head = b"=ybegin part=%d total=%d line=128 size=%d name=%s\r\n" % (part, total, size, name.encode())
    head += b"=ypart begin=%d end=%d\r\n" % (begin + 1, begin + len(data))
    tail = b"=yend size=%d part=%d pcrc32=%08x\r\n" % (len(data), part, zlib.crc32(data) & 0xFFFFFFFF)
    return head + bytes(out) + tail


def post(key, name, data, subject=None, drop=(), PART=PART):
    """a file posted in parts; returns its NZB <file> element. drop: part numbers never stored on the server"""
    n = (len(data) + PART - 1) // PART
    segs = []
    for k in range(n):
        chunk = data[k * PART:(k + 1) * PART]
        mid = "%s.%s.%d@test" % (key, name.replace(" ", "_"), k + 1)
        enc = yenc(chunk, name, k + 1, n, k * PART, len(data))
        if k + 1 not in drop:
            articles[mid] = enc
        segs.append('<segment bytes="%d" number="%d">%s</segment>' % (len(enc), k + 1, mid.replace("&", "&amp;")))
    segs.reverse()  # (out of order on purpose: the reader sorts them)
    subj = subject if subject is not None else '[1/1] - &quot;%s&quot; yEnc (1/%d)' % (name, n)
    return ('<file poster="tester" date="1700000000" subject="%s"><groups><group>alt.binaries.test</group></groups>'
            "<segments>%s</segments></file>" % (subj, "".join(segs)))


def nzb(key, files, password=None):
    head = '<head><meta type="password">%s</meta></head>' % password if password else ""
    nzbs["/" + key + ".nzb"] = ('<?xml version="1.0" encoding="UTF-8"?>\n<nzb xmlns="http://www.newzbin.com/DTD/2003/nzb">'
                                "%s%s</nzb>" % (head, "".join(files))).encode()


def vint(v):
    out = bytearray()
    while True:
        b = v & 0x7F
        v >>= 7
        out.append(b | (0x80 if v else 0))
        if not v:
            return bytes(out)


def rar5_block(body, data_size=None):
    """body: type, flags and the rest; the CRC and size are put before it"""
    h = vint(len(body)) + body
    return zlib.crc32(h).to_bytes(4, "little") + h


def rar5_volumes(name, data, nvol, method=0):
    per = (len(data) + nvol - 1) // nvol
    vols = []
    for v in range(nvol):
        chunk = data[v * per:(v + 1) * per]
        out = bytearray(b"Rar!\x1a\x07\x01\x00")
        af = 1 | (2 if v else 0)
        main = vint(1) + vint(0) + vint(af) + (vint(v) if v else b"")
        out += rar5_block(main)
        hf = 2 | (8 if v else 0) | (0x10 if v < nvol - 1 else 0)
        nb = name.encode()
        fh = vint(2) + vint(hf) + vint(len(chunk)) + vint(0) + vint(len(data)) + vint(0x20) + vint(method << 7) + vint(0) + vint(len(nb)) + nb
        out += rar5_block(fh) + chunk
        out += rar5_block(vint(5) + vint(0) + vint(1 if v < nvol - 1 else 0))
        vols.append(bytes(out))
    return vols


def rar4_block(btype, flags, rest, add=b""):
    size = 7 + len(rest)
    h = bytes([btype]) + flags.to_bytes(2, "little") + size.to_bytes(2, "little") + rest
    return (zlib.crc32(h) & 0xFFFF).to_bytes(2, "little") + h + add


def rar4_volumes(name, data, nvol, method=0x30):
    per = (len(data) + nvol - 1) // nvol
    vols = []
    for v in range(nvol):
        chunk = data[v * per:(v + 1) * per]
        out = bytearray(b"Rar!\x1a\x07\x00")
        out += rar4_block(0x73, 0x0001 | 0x0010 | (0x0100 if v == 0 else 0), b"\0" * 6)
        nb = name.encode()
        flags = 0x8000 | (0x01 if v else 0) | (0x02 if v < nvol - 1 else 0)
        rest = (len(chunk).to_bytes(4, "little") + len(data).to_bytes(4, "little") + b"\x02" +
                (zlib.crc32(chunk) & 0xFFFFFFFF).to_bytes(4, "little") + b"\0\0\0\0" + bytes([29, method]) +
                len(nb).to_bytes(2, "little") + (0x20).to_bytes(4, "little") + nb)
        out += rar4_block(0x74, flags, rest, chunk)
        out += rar4_block(0x7B, 0x0001 if v < nvol - 1 else 0, b"")
        vols.append(bytes(out))
    return vols


def video(seed, size):
    r = random.Random(seed)
    return b"\x1a\x45\xdf\xa3" + bytes(r.getrandbits(8) for _ in range(size - 4))


def make():
    os.makedirs(FIX, exist_ok=True)
    mkv = bytearray(video(1, 25000 + 123))
    mkv[PART * 2] = 4  # (a part starting with a byte that encodes to '.': its first line is dot-stuffed)
    mkv = bytes(mkv)
    open(os.path.join(FIX, "movie.bin"), "wb").write(mkv)
    sample = video(2, 3000)
    par = bytes(random.Random(3).getrandbits(8) for _ in range(5000))
    nfo = b"Release notes\r\n.\r\n..with dots\r\n"  # (lines starting with a dot: stuffed on the wire)
    nzb("single", [post("s", "Movie.2024.sample.mkv", sample), post("s", "Movie.2024.mkv", mkv),
                   post("s", "Movie.2024.par2", par), post("s", "Movie.2024.vol00+01.par2", par),
                   post("s", "Movie.2024.nfo", nfo)])
    nzb("missing", [post("m", "Movie.2024.mkv", mkv, drop=(4,))])
    big = video(4, 61000 + 7)
    open(os.path.join(FIX, "big.bin"), "wb").write(big)
    r4 = rar4_volumes("Movie.2024/Movie.2024.mkv", big, 3)
    files = [post("r4", "Movie.2024.part%d.rar" % (v + 1), r4[v]) for v in range(3)]
    files.reverse()
    nzb("rar4", files + [post("r4", "Movie.2024.par2", par)])
    r5 = rar5_volumes("Movie.2024.mkv", big, 4)
    obf = ["9f8e7d6c5b4a39281706f5e4d3c2b1a%d" % v for v in range(4)]
    files = [post("r5", obf[v], r5[v], subject="%s yEnc (1/%d)" % (obf[v], (len(r5[v]) + PART - 1) // PART))
             for v in range(4)]
    nzb("rar5obf", [files[2], files[0], files[3], files[1]])
    packed = rar4_volumes("Movie.2024.mkv", big, 1, method=0x33)
    nzb("packed", [post("p", "Movie.2024.rar", packed[0])], password="secret")
    old = ["Movie.2024.rar", "Movie.2024.r00", "Movie.2024.r01"]
    subs = rar4_volumes("Movie.2024.idx", video(7, 2500), 1)
    nzb("twosets", [post("2s", "Movie.2024.Subs.rar", subs[0])] + [post("2s", old[v], r4[v]) for v in (1, 2, 0)])
    many = b"\x1a\x45\xdf\xa3" + bytes(40 + (i * 7 + i // 997) % 100 for i in range(599996))
    many = many + many[4:] * 59
    open(os.path.join(FIX, "many.bin"), "wb").write(many)
    m4 = rar4_volumes("Movie.2024.mkv", many, 60)
    nzb("many", [post("many", "Movie.2024.part%02d.rar" % (v + 1), m4[v], PART=700000) for v in range(59, -1, -1)])
    gaps = video(9, 100000)
    open(os.path.join(FIX, "gaps.bin"), "wb").write(gaps)
    nzb("hole", [post("h1", "Movie.2024.mkv", gaps, drop=(45,), PART=1000)])
    nzb("holes", [post("h2", "Movie.2024.mkv", gaps, drop=(41, 43, 45, 47), PART=1000)])
    nzb("cut", [post("h3", "Movie.2024.mkv", gaps, drop=range(400, 409), PART=100)])
    tiny = video(5, 9000)
    open(os.path.join(FIX, "tiny.bin"), "wb").write(tiny)
    nzb("match", [post("x", "Other.Film.mp4", video(6, 30000)), post("x", "Wanted.Film.mkv", tiny)])


class Nntp(socketserver.StreamRequestHandler):
    def handle(self):
        if ctl["down"]:
            return
        live.add(self.connection)
        try:
            self.talk()
        except OSError:
            pass
        finally:
            live.discard(self.connection)

    def talk(self):
        w = self.wfile
        w.write(b"200 test server ready\r\n")
        authed = False
        user = None
        while True:
            line = self.rfile.readline()
            if not line:
                return
            parts = line.decode("latin-1").strip().split(" ")
            verb = parts[0].upper()
            while ctl["hang"] and self.server.server_address[1] == NNTP_PORT:
                time.sleep(0.05)
            if verb == "QUIT":
                w.write(b"205 bye\r\n")
                return
            if verb == "AUTHINFO" and len(parts) >= 3 and parts[1].upper() == "USER":
                user = parts[2]
                w.write(b"381 password\r\n")
            elif verb == "AUTHINFO" and len(parts) >= 3 and parts[1].upper() == "PASS":
                if len(live) > ctl["max"]:
                    w.write(b"481 too many connections\r\n")
                    return
                authed = user == USER and " ".join(parts[2:]) == PASSWORD
                w.write(b"281 ok\r\n" if authed else b"481 Connection refused: wrong login\r\n")
            elif verb in ("BODY", "STAT") and len(parts) == 2:
                if not authed:
                    w.write(b"480 sign in first\r\n")
                    continue
                mid = parts[1].strip("<>")
                body = articles.get(mid)
                if body is None:
                    w.write(b"430 no such article\r\n")
                elif verb == "STAT":
                    w.write(b"223 0 <%s>\r\n" % mid.encode())
                else:
                    asked.append(mid)
                    out = bytearray(b"222 0 <%s>\r\n" % mid.encode())
                    for l in body.split(b"\r\n")[:-1]:
                        out += (b"." + l if l.startswith(b".") else l) + b"\r\n"
                    out += b".\r\n"
                    w.write(bytes(out))
            else:
                w.write(b"500 what\r\n")


class Http(http.server.BaseHTTPRequestHandler):
    def log_message(self, *a):
        pass

    def do_GET(self):
        while ctl["hangnzb"] and self.path.endswith(".nzb"):
            time.sleep(0.05)
        body = nzbs.get(self.path)
        if self.path.startswith("/ctl?"):
            k, v = self.path[5:].split("=")
            if k == "reset":
                asked.clear()
            else:
                ctl[k] = int(v)
            if k == "down" and ctl["down"]:
                for c in list(live):
                    try:
                        c.shutdown(socket.SHUT_RDWR)
                    except OSError:
                        pass
            body = b"ok"
        elif self.path == "/asked":
            body = ("\n".join(asked) + "\n").encode()
        self.send_response(200 if body else 404)
        self.send_header("Content-Length", str(len(body or b"")))
        self.end_headers()
        self.wfile.write(body or b"")


class TS(socketserver.ThreadingMixIn, socketserver.TCPServer):
    daemon_threads = True
    allow_reuse_address = True


make()
n = TS(("127.0.0.1", NNTP_PORT), Nntp)
threading.Thread(target=n.serve_forever, daemon=True).start()
n2 = TS(("127.0.0.1", HTTP_PORT + 1), Nntp)
threading.Thread(target=n2.serve_forever, daemon=True).start()
TS(("127.0.0.1", HTTP_PORT), Http).serve_forever()
