"""Web and WebSocket server for run_network.sh, without Internet.

Usage: python3 server.py PORT_FILE [CERTIFICATE]
Writes its port in PORT_FILE, then answers until it is stopped. With a certificate, it speaks
HTTPS: the file contains the private key too.
"""

import base64
import hashlib
import socketserver
import ssl
import struct
import sys
import time
from http.server import BaseHTTPRequestHandler

GUID = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"
TEXT, BINARY, CLOSE, PING, PONG = 1, 2, 8, 9, 10


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    last_length = 0

    def log_message(self, *arguments):
        pass

    def answer(self, status, body, headers=()):
        self.send_response(status)
        for name, value in headers:
            self.send_header(name, value)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        if self.command != "HEAD":
            self.wfile.write(body)

    def handle(self):
        try:
            super().handle()
        except ConnectionError:  # Between two requests.
            pass

    def answer_any(self):
        length = int(self.headers.get("Content-Length", 0))
        body = self.rfile.read(length)
        if self.path == "/hello":
            self.answer(200, b"hello", [("X-Test", "one"), ("X-Test", "two"), ("X-Empty", "")])
        elif self.path == "/echo":
            seen = {name.lower(): value for name, value in self.headers.items()}
            text = f"{self.command} type={seen.get('content-type')} test={seen.get('x-test')} "
            self.answer(200, text.encode() + body)
        elif self.path == "/redirect":
            self.answer(302, b"", [("Location", "/hello"), ("X-Test", "lost")])
        elif self.path == "/see_other":
            self.answer(303, b"", [("Location", "/echo")])
        elif self.path == "/huge":
            self.send_response(200)
            self.send_header("Content-Length", str(200 << 20))
            self.end_headers()
            for _ in range(200):
                self.wfile.write(bytes(1 << 20))
        elif self.path == "/file":
            self.answer(302, b"", [("Location", "file:///etc/passwd")])
        elif self.path == "/slow":
            time.sleep(2)
            self.answer(200, b"late")
        elif self.path == "/cut":
            self.send_response(200)
            self.send_header("Content-Length", "100")
            self.end_headers()
            self.wfile.write(b"too short")
            self.close_connection = True
        elif self.path == "/bytes":
            self.answer(200, bytes(range(256)) * 1000)
        elif self.path.startswith("/ws") and "Sec-WebSocket-Key" in self.headers:
            self.talk()
        else:
            self.answer(404, b"nothing here")

    def answer_unless_gone(self):
        try:
            self.answer_any()
        except ConnectionError:  # Some tests leave early.
            self.close_connection = True

    do_GET = do_POST = do_PUT = do_DELETE = do_PATCH = do_HEAD = answer_unless_gone

    # --- WebSocket ---

    def send_frame(self, kind, payload, is_last=True):
        first = (0x80 if is_last else 0) | kind
        if len(payload) < 126:
            size = bytes([len(payload)])
        elif len(payload) < 65536:
            size = b"\x7e" + struct.pack(">H", len(payload))
        else:
            size = b"\x7f" + struct.pack(">Q", len(payload))
        self.wfile.write(bytes([first]) + size + payload)

    def read_frame(self):
        first, second = self.rfile.read(2)
        size = second & 0x7F
        if size == 126:
            (size,) = struct.unpack(">H", self.rfile.read(2))
        elif size == 127:
            (size,) = struct.unpack(">Q", self.rfile.read(8))
        mask = self.rfile.read(4)
        payload = bytearray(self.rfile.read(size))
        for i in range(size):
            payload[i] ^= mask[i % 4]
        return first & 0x0F, bytes(payload)

    def accept_websocket(self):
        key = self.headers["Sec-WebSocket-Key"] + GUID
        self.close_connection = True
        self.send_response(101)
        self.send_header("Upgrade", "websocket")
        self.send_header("Connection", "Upgrade")
        accept = base64.b64encode(hashlib.sha1(key.encode()).digest()).decode()
        self.send_header("Sec-WebSocket-Accept", accept)
        self.end_headers()

    def talk(self):
        self.accept_websocket()
        while True:
            try:
                kind, payload = self.read_frame()
            except ValueError:  # The connection was cut.
                return
            if kind == CLOSE:
                self.send_frame(CLOSE, payload)
                return
            if kind == TEXT and not self.obey(payload):
                return

    def obey(self, payload):
        """Does what the message asks. Returns False to end the connection."""
        if payload == b"parts":  # A ping in the middle of a message in three parts.
            self.send_frame(TEXT, b"one ", False)
            self.send_frame(PING, b"still there?")
            self.send_frame(0, b"two ", False)
            self.send_frame(0, b"three")
            kind, answer = self.read_frame()
            self.send_frame(TEXT, b"pong " + answer if kind == PONG else b"no pong")
        elif payload == b"wait":
            self.send_frame(TEXT, b"half of ", False)
            time.sleep(0.5)
            self.send_frame(0, b"a message")
        elif payload == b"flood":  # Never a whole message, until the client leaves.
            self.send_frame(TEXT, b"start ", False)
            while True:
                self.send_frame(PING, b"again")
        elif payload == b"huge":
            for i in range(200):
                self.send_frame(TEXT if i == 0 else 0, bytes(1 << 20), False)
        elif payload.startswith(b"last"):  # Must arrive even if this answer is not read.
            Handler.last_length = len(payload)
        elif payload == b"unread":
            self.send_frame(TEXT, bytes(1 << 20))
        elif payload == b"length of last":
            self.send_frame(TEXT, str(Handler.last_length).encode())
        elif payload == b"close":
            self.send_frame(CLOSE, struct.pack(">H", 4004) + b"bad token")
            kind, answer = self.read_frame()
            assert (kind, answer) == (CLOSE, struct.pack(">H", 4004))
            return False
        elif payload == b"cut":
            return False
        else:
            self.send_frame(TEXT, payload)
        return True


class Server(socketserver.ThreadingTCPServer):
    allow_reuse_address = True
    daemon_threads = True


def serve(handler):
    """Writes the port in the file given on the command line, then answers forever."""
    with Server(("127.0.0.1", 0), handler) as server:
        if len(sys.argv) > 2:
            context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
            context.load_cert_chain(sys.argv[2])
            server.socket = context.wrap_socket(server.socket, server_side=True)
        with open(sys.argv[1], "w") as file:
            file.write(str(server.server_address[1]))
        server.serve_forever()


if __name__ == "__main__":
    serve(Handler)
