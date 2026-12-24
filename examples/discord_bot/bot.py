"""The same bot as main.azr, in Python. Needs a package: pip install websockets

DISCORD_TOKEN=... python3 bot.py
"""

import json
import os
import random
import time
import urllib.error
import urllib.request

from websockets.exceptions import ConnectionClosed, WebSocketException
from websockets.sync.client import connect

API = os.environ.get("DISCORD_API", "https://discord.com/api/v10")
TOKEN = os.environ.get("DISCORD_TOKEN", "").strip()
if not TOKEN:
    raise SystemExit("put the token of the bot in the variable DISCORD_TOKEN")

COMMANDS = {"ping": ("Answers pong", lambda user: f"Pong, {user}!")}


class State:
    """What is needed to continue after a lost connection."""

    session = None
    url = None
    sequence = None


class NoRedirect(urllib.request.HTTPRedirectHandler):
    """Otherwise urllib would send the token to the new address."""

    def redirect_request(self, *arguments):
        return None


OPENER = urllib.request.build_opener(NoRedirect)


def call(what, method, url, data=None, needs_token=True, attempts=10):
    """Tries again if Discord does not answer, has a problem or receives too many requests."""
    headers = {"Content-Type": "application/json", "User-Agent": "DiscordBot (python, 0.1.0)"}
    if needs_token:
        headers["Authorization"] = f"Bot {TOKEN}"
    body = json.dumps(data).encode() if data is not None else None
    request = urllib.request.Request(url, body, headers, method=method)
    for attempt in range(1, attempts + 1):
        wait = min(2**attempt, 60)
        try:
            with OPENER.open(request, timeout=10) as response:
                text = response.read()
            return json.loads(text) if text else None
        except urllib.error.HTTPError as error:
            if error.code < 500 and error.code != 429:
                raise RuntimeError(f"{what}: refused with status {error.code}") from None
            wait = float(error.headers.get("Retry-After", wait))
        except OSError:
            pass  # No answer.
        if attempt < attempts:
            time.sleep(wait)
    raise RuntimeError(f"{what}: no answer")


def register_commands():
    application = call("application", "GET", f"{API}/applications/@me")
    commands = [{"name": name, "description": description, "type": 1}
                for name, (description, _) in COMMANDS.items()]
    call("commands", "PUT", f"{API}/applications/{application['id']}/commands", commands)


def handle_event(state, name, data):
    if name == "READY":
        state.session, state.url = data["session_id"], data["resume_gateway_url"]
        print(f"Connected as {data['user']['username']}", flush=True)
    elif name == "INTERACTION_CREATE" and data["type"] == 2:
        user = data["member"]["user"] if "member" in data else data["user"]
        _, run = COMMANDS[data["data"]["name"]]
        url = f"{API}/interactions/{data['id']}/{data['token']}/callback"
        answer = {"type": 4, "data": {"content": run(user["username"])}}
        call("answer", "POST", url, answer, needs_token=False, attempts=2)


def start_session(state, send):
    if state.session:
        send(6, {"token": TOKEN, "session_id": state.session, "seq": state.sequence})
    else:
        properties = {"os": "linux", "browser": "python", "device": "python"}
        send(2, {"token": TOKEN, "intents": 0, "properties": properties})


def listen(state, url):
    """Stays connected as long as possible. Returns the code of the end."""
    with connect(f"{url}/?v=10&encoding=json") as socket:
        def send(op, data):
            socket.send(json.dumps({"op": op, "d": data}))

        interval = json.loads(socket.recv(timeout=10))["d"]["heartbeat_interval"] / 1000
        next_beat = time.monotonic() + interval * random.random()
        is_answered = True
        start_session(state, send)
        while True:
            message = {"op": None}
            try:
                left = max(next_beat - time.monotonic(), 0)
                message = json.loads(socket.recv(timeout=left))
            except TimeoutError:
                pass
            except ConnectionClosed as closed:
                return closed.rcvd.code if closed.rcvd else 1006
            state.sequence = message.get("s") or state.sequence
            if message["op"] == 0:
                handle_event(state, message["t"], message["d"])
            elif message["op"] == 1:
                next_beat = 0
                is_answered = True
            elif message["op"] == 11:
                is_answered = True
            elif message["op"] in (7, 9):
                if message["op"] == 9:
                    if not message["d"]:
                        state.session = state.url = state.sequence = None
                    time.sleep(1 + 4 * random.random())
                socket.close(4000)
                return 4000
            if time.monotonic() >= next_beat:
                if not is_answered:
                    socket.close(4000)
                    return 4000
                is_answered = False
                next_beat = time.monotonic() + interval
                try:
                    send(1, state.sequence)
                except ConnectionClosed:
                    continue  # recv gives the code.


def main():
    state = State()
    first_url = call("connection", "GET", f"{API}/gateway/bot")["url"]
    register_commands()
    wait = 1
    while True:
        start = time.monotonic()
        try:
            code = listen(state, state.url or first_url)
        except (OSError, WebSocketException, RuntimeError) as error:
            code, state.url = 0, None
            print(error)
        if code == 4004 or 4010 <= code <= 4014:
            raise SystemExit(f"connection refused with code {code}, check the token of the bot")
        if code in (4007, 4009):
            state.session = state.url = state.sequence = None
        if time.monotonic() - start > 60:
            wait = 1
        print(f"Connection lost ({code}), new attempt", flush=True)
        time.sleep(wait)
        wait = min(wait * 2, 120)


main()
