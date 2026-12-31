# A server whose connections can be made to lead nowhere (GET /silence): what is sent on them is dropped before the
# system acknowledges it, as after a change of network. New ones work. Linux only (a socket filter), and only where that is allowed.
import ctypes, socket, struct, sys, threading, time
SO_ATTACH_FILTER = 26
NOTHING = (ctypes.c_ubyte * 8)(6, 0, 0, 0, 0, 0, 0, 0)  # BPF: return 0


def silence(c):
    c.setsockopt(socket.SOL_SOCKET, SO_ATTACH_FILTER, struct.pack("HL", 1, ctypes.addressof(NOTHING)))


live = []


def serve(c):
    live.append(c)
    while True:
        d = b""
        while b"\r\n\r\n" not in d:
            p = c.recv(4096)
            if not p:
                if c in live:
                    live.remove(c)
                return
            d += p
        c.sendall(b"HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok")
        if b"/silence" in d:  # every connection there is
            time.sleep(0.1)
            for o in live:
                silence(o)
            live.clear()
            return


try:
    silence(socket.socket())
except OSError:
    sys.exit(3)
s = socket.socket()
s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
s.bind(("127.0.0.1", int(sys.argv[1])))
s.listen(32)
while True:
    threading.Thread(target=serve, args=(s.accept()[0],), daemon=True).start()
