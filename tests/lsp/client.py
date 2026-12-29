"""An imitation of an editor: starts azur lsp and exchanges messages with it."""

import json
import os
import pathlib
import subprocess


class Editor:
    """Used by the other files of this folder. A position is a mark | in the text."""

    def __init__(self, compiler):
        # Windows does not look for a program with / in a relative path.
        self.server = subprocess.Popen(
            [os.path.abspath(compiler), "lsp"], stdin=subprocess.PIPE, stdout=subprocess.PIPE
        )
        self.last_id = 0
        self.is_lower = False  # Some editors write the names of the headers in lower case.
        self.errors = {}  # By address, those that the server gave last.
        self.capabilities = self.ask("initialize", {"capabilities": {}})["capabilities"]
        self.tell("initialized", {})

    def send(self, message):
        content = json.dumps(message).encode()
        header = b"Content-Length: %d\r\n\r\n" % len(content)
        self.send_bytes((header.lower() if self.is_lower else header) + content)

    def send_bytes(self, content):
        self.server.stdin.write(content)
        self.server.stdin.flush()

    def receive(self):
        length = 0
        while True:
            line = self.server.stdout.readline()
            if not line:
                raise AssertionError(f"azur lsp stopped, exit code {self.server.wait()}")
            if line == b"\r\n":
                break
            name, value = line.split(b":")
            assert name == b"Content-Length", line
            length = int(value)
        return json.loads(self.server.stdout.read(length).decode("utf-8"))

    def tell(self, method, parameters):
        self.send({"jsonrpc": "2.0", "method": method, "params": parameters})

    def answer(self, method, parameters):
        """The whole answer. The errors of the files received before it are kept."""
        self.last_id += 1
        self.send({"jsonrpc": "2.0", "id": self.last_id, "method": method, "params": parameters})
        while True:
            message = self.receive()
            if "id" in message:
                assert message["id"] == self.last_id, message
                return message
            assert message["method"] == "textDocument/publishDiagnostics", message
            self.errors[message["params"]["uri"]] = message["params"]["diagnostics"]

    def ask(self, method, parameters):
        message = self.answer(method, parameters)
        assert "result" in message, message
        return message["result"]

    def open(self, path, text):
        address = address_of(path)
        self.tell("textDocument/didOpen", {"textDocument": {
            "uri": address, "languageId": "azur", "version": 1, "text": text}})
        return address

    def change(self, path, text):
        self.tell("textDocument/didChange", {
            "textDocument": {"uri": address_of(path), "version": 2},
            "contentChanges": [{"text": text}]})

    def close(self, path):
        self.tell("textDocument/didClose", {"textDocument": {"uri": address_of(path)}})

    def errors_of(self, path):
        # The answer to any request comes after the errors of the last change.
        self.ask("textDocument/hover", at(path, "", 0))
        return self.errors[address_of(path)]

    def stop(self):
        self.ask("shutdown", None)
        self.tell("exit", None)
        assert self.server.wait(timeout=20) == 0, "exit code after shutdown"


def address_of(path):
    return pathlib.Path(path).resolve().as_uri()


def position_of(text, offset):
    before = text[:offset].split("\n")
    return {"line": len(before) - 1, "character": len(before[-1].encode("utf-16-le")) // 2}


def at(path, text, offset):
    """The parameters of a request about a place."""
    return {"textDocument": {"uri": address_of(path)}, "position": position_of(text, offset)}


def without_mark(text):
    offset = text.index("|")
    return text[:offset] + text[offset + 1:], offset
