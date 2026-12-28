"""Imitates the part of Discord that a bot uses, for run_discord.sh. Nothing leaves this computer.

Usage: python3 server.py PORT_FILE
Prints what the bot does, in order. An unexpected message stops the exchange with an error.
"""

import json
import os
import struct
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "network"))
import server  # noqa: E402

TOKEN = "test-token"
COMMANDS = [{"name": "ping", "description": "Answers pong", "type": 1}]
connections = 0
requests = 0


def note(text):
    print(text, flush=True)


class Discord(server.Handler):
    def answer_json(self, status, data):
        self.answer(status, json.dumps(data).encode(), [("Content-Type", "application/json")])

    def answer_any(self):
        global requests
        path = self.path.split("?")[0]
        if "Sec-WebSocket-Key" in self.headers:
            assert "v=10" in self.path and "encoding=json" in self.path, self.path
            self.accept_websocket()
            self.gateway(path)
            return
        body = self.rfile.read(int(self.headers.get("Content-Length", 0)))
        if path == "/interactions/77/secret-answer/callback":
            assert "Authorization" not in self.headers, "the token is not needed here"
            answer = json.loads(body)
            note(f"answer: type {answer['type']}, {answer['data']['content']}")
            self.answer(204, b"")
            return
        assert self.headers["Authorization"] == f"Bot {TOKEN}", self.headers["Authorization"]
        if path == "/gateway/bot":
            port = self.server.server_address[1]
            self.answer_json(200, {"url": f"ws://127.0.0.1:{port}"})
        elif path == "/applications/@me":
            requests += 1
            if requests == 1:
                note("application: server error")
                self.answer(503, b"<html>")
                return
            self.answer_json(200, {"id": "42"})
        elif path == "/applications/42/commands" and self.command == "PUT":
            requests += 1
            if requests == 3:
                note("commands: too many requests")
                self.answer(429, b"<html>", [("Retry-After", "0.1")])
                return
            assert json.loads(body) == COMMANDS, body
            note("commands: registered")
            self.answer_json(200, COMMANDS)
        else:
            raise AssertionError(f"unexpected request {self.command} {self.path}")

    # --- Gateway ---

    def send_json(self, **message):
        self.send_frame(server.TEXT, json.dumps(message).encode())

    def read_json(self):
        """Next message that is not a heartbeat."""
        while True:
            kind, payload = self.read_frame()
            if kind == server.CLOSE:
                return {"close": struct.unpack(">H", payload[:2])[0]}
            message = json.loads(payload)
            if message["op"] != 1:
                return message
            self.heartbeats += 1
            self.send_json(op=11)

    def interact(self, sequence):
        self.send_json(op=0, s=sequence, t="INTERACTION_CREATE", d={
            "id": "77", "token": "secret-answer", "type": 2,
            "data": {"name": "ping"}, "member": {"user": {"username": "Alice"}},
        })

    def expect_identify(self):
        message = self.read_json()
        assert message["op"] == 2 and message["d"]["token"] == TOKEN, message
        assert message["d"]["intents"] == 0, message
        note("identify")
        port = self.server.server_address[1]
        self.send_json(op=0, s=1, t="READY", d={
            "session_id": "session", "resume_gateway_url": f"ws://127.0.0.1:{port}/resume",
            "application": {"id": "42"}, "user": {"username": "Bot"},
        })

    def expect_resume(self, path, sequence):
        message = self.read_json()
        expected = {"token": TOKEN, "session_id": "session", "seq": sequence}
        assert message == {"op": 6, "d": expected}, message
        note(f"resume at {path} from {sequence}")

    def wait_heartbeats(self, count):
        while self.heartbeats < count:
            kind, payload = self.read_frame()
            assert kind == server.TEXT and json.loads(payload)["op"] == 1, payload
            self.heartbeats += 1
            self.send_json(op=11)

    def gateway(self, path):
        global connections
        connections += 1
        self.heartbeats = 0
        self.send_json(op=10, d={"heartbeat_interval": 200})
        if connections == 1:
            self.expect_identify()
            self.interact(2)
            self.wait_heartbeats(3)
            note("heartbeats: received")
            self.send_json(op=7, d=None)
            note(f"reconnect: {self.read_json()}")
        elif connections == 2:
            self.expect_resume(path, 2)
            self.interact(3)
            self.wait_heartbeats(1)
            note("connection cut")
        elif connections == 3:
            self.expect_resume(path, 3)
            self.send_json(op=9, d=False)
            note(f"invalid session: {self.read_json()}")
        else:
            self.expect_identify()
            self.wait_heartbeats(2)
            note("wrong token")
            self.send_frame(server.CLOSE, struct.pack(">H", 4004))


sys.stdout.reconfigure(newline="\n")  # On Windows too.
server.serve(Discord)
