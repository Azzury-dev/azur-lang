// Role: exchanges messages with azur lsp. Knows nothing of VS Code.
// Receives: the requests and the notifications to send.
// Produces: the answers, and the notifications of the server.
//
// The Language Server Protocol: Content-Length: N, an empty line, then N bytes of JSON.

const { spawn } = require("child_process");

const HEADER_END = "\r\n\r\n";

class Client {
  // onNotification(method, params), and onStop(reason) if the server stops alone.
  constructor(program, onNotification, onStop) {
    this.onNotification = onNotification;
    this.onStop = onStop;
    this.waiting = new Map(); // By id: what to do with the answer.
    this.lastId = 0;
    this.received = Buffer.alloc(0);
    this.messages = ""; // What the server says of its own problems.
    this.isStopped = false;
    this.server = spawn(program, ["lsp"], { windowsHide: true });
    this.server.on("error", (error) => this.end(error.message));
    this.server.on("close", (code) => this.end(this.messages.trim() || `exit code ${code}`));
    this.server.stdin.on("error", () => {}); // The server is gone: close says it.
    this.server.stdout.on("data", (data) => this.receive(data));
    this.server.stderr.on("data", (data) => {
      this.messages = (this.messages + data).slice(-2000);
    });
  }

  end(reason) {
    if (this.isStopped) {
      return;
    }
    this.isStopped = true;
    for (const { reject } of this.waiting.values()) {
      reject(new Error("azur lsp stopped"));
    }
    this.waiting.clear();
    this.onStop(reason);
  }

  send(message) {
    if (this.isStopped) {
      return;
    }
    const content = Buffer.from(JSON.stringify({ jsonrpc: "2.0", ...message }));
    this.server.stdin.write(`Content-Length: ${content.length}${HEADER_END}`);
    this.server.stdin.write(content);
  }

  notify(method, params) {
    this.send({ method, params });
  }

  request(method, params) {
    if (this.isStopped) {
      return Promise.reject(new Error("azur lsp stopped"));
    }
    const id = ++this.lastId;
    return new Promise((resolve, reject) => {
      this.waiting.set(id, { resolve, reject });
      this.send({ id, method, params });
    });
  }

  // data can hold half a message, or several ones.
  receive(data) {
    this.received = Buffer.concat([this.received, data]);
    while (true) {
      const end = this.received.indexOf(HEADER_END);
      if (end < 0) {
        return;
      }
      const start = end + HEADER_END.length;
      const length = Number(/Content-Length: (\d+)/.exec(this.received.toString("latin1", 0, end))?.[1]);
      if (Number.isNaN(length)) { // Another program than azur.
        this.server.kill();
        return;
      }
      if (this.received.length < start + length) {
        return;
      }
      const content = this.received.toString("utf8", start, start + length);
      this.received = this.received.subarray(start + length);
      this.handle(JSON.parse(content));
    }
  }

  handle(message) {
    if (message.method) {
      this.onNotification(message.method, message.params);
      return;
    }
    const { resolve, reject } = this.waiting.get(message.id) ?? {};
    this.waiting.delete(message.id);
    if (message.error) {
      reject?.(new Error(message.error.message));
    } else {
      resolve?.(message.result);
    }
  }

  // Asks the server to stop. It also stops by itself once its input is closed.
  stop() {
    this.request("shutdown", null).catch(() => {});
    this.notify("exit", null);
    this.server.stdin.end();
    this.onNotification = () => {}; // What is already on its way is of no use.
    this.onStop = () => {};
    this.end("");
  }
}

module.exports = { Client };
