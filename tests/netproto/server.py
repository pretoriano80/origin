#!/usr/bin/env python3
"""server.py PORT: /ok answers 200 "ok"; /to-ok, /to-file and /to-ftp redirect to /ok, to file:///etc/hosts and to an FTP
address on PORT+1, where anything that connects is counted (/hits says how many): tests/netproto/run.sh checks that only
HTTP and HTTPS are spoken or followed. /link redirects to /file with a cookie that /file asks for. /age/VALUE answers
with that Cache-Control, /to-age redirects to one, and /age-to-ok is a redirect that has one itself."""
import http.server
import socket
import socketserver
import sys
import threading
import urllib.parse

PORT = int(sys.argv[1])
hits = 0


def lan_host():
    global hits
    s = socket.socket()
    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    s.bind(("127.0.0.1", PORT + 1))
    s.listen(8)
    while True:
        c, _ = s.accept()
        hits += 1
        c.close()


class H(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, *a):
        pass

    def do_GET(self):
        where = {"/to-ok": "/ok", "/to-file": "file:///etc/hosts",
                 "/age-to-ok": "/ok", "/to-age": "/age/PUBLIC,%20Max-Age=600",
                 "/to-ftp": "ftp://127.0.0.1:%d/x" % (PORT + 1)}.get(self.path)
        if self.path == "/link":
            where = "/file"
        if where:
            self.send_response(302)
            self.send_header("Location", where)
            if self.path == "/link":
                self.send_header("Set-Cookie", "sid=7; Path=/")
            if self.path.startswith("/age-"):
                self.send_header("Cache-Control", "max-age=99")
            self.send_header("Content-Length", "0")
            self.end_headers()
            return
        body = str(hits).encode() if self.path == "/hits" else b"ok"
        if self.path == "/file" and "sid=7" not in self.headers.get("Cookie", ""):
            self.send_response(403)
        elif self.path == "/file" and self.headers.get("Range"):
            self.send_response(206)
            self.send_header("Content-Range", "bytes 0-1/2")
        else:
            self.send_response(200)
            if self.path.startswith("/age/"):
                self.send_header("Cache-Control", urllib.parse.unquote(self.path[5:]))
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)


class S(socketserver.ThreadingMixIn, http.server.HTTPServer):
    daemon_threads = True


threading.Thread(target=lan_host, daemon=True).start()
S(("127.0.0.1", PORT), H).serve_forever()
