// The same bot as main.azr, in JavaScript without any package. Needs Node 22 or later.
// DISCORD_TOKEN=... node bot.mjs

const token = process.env.DISCORD_TOKEN?.trim();
if (!token) throw new Error("put the token of the bot in the variable DISCORD_TOKEN");
const api = process.env.DISCORD_API ?? "https://discord.com/api/v10";
const sleep = (seconds) => new Promise((resolve) => setTimeout(resolve, seconds * 1000));

const commands = [
  { name: "ping", description: "Answers pong", run: (user) => `Pong, ${user}!` },
];
let session = null; // To continue after a lost connection.
let sessionUrl = null;
let sequence = null;

// Tries again if Discord does not answer, has a problem or receives too many requests.
async function call(what, method, url, data, needsToken, attempts) {
  const headers = { "Content-Type": "application/json", "User-Agent": "DiscordBot (node, 0.1.0)" };
  if (needsToken) headers.Authorization = `Bot ${token}`;
  const body = data && JSON.stringify(data);
  for (let attempt = 1; attempt <= attempts; attempt++) {
    const signal = AbortSignal.timeout(10000);
    const response = await fetch(url, { method, headers, body, signal }).catch(() => null);
    if (response && response.status < 500 && response.status !== 429) {
      if (!response.ok) throw new Error(`${what}: refused with status ${response.status}`);
      const text = await response.text();
      return text === "" ? null : JSON.parse(text);
    }
    const asked = Number(response?.headers.get("Retry-After") ?? NaN);
    if (attempt < attempts) await sleep(asked >= 0 ? asked : Math.min(2 ** attempt, 60));
  }
  throw new Error(`${what}: no answer`);
}

async function registerCommands() {
  const application = await call("application", "GET", `${api}/applications/@me`, null, true, 10);
  const list = commands.map(({ name, description }) => ({ name, description, type: 1 }));
  await call("commands", "PUT", `${api}/applications/${application.id}/commands`, list, true, 10);
}

async function handleEvent(name, data) {
  if (name === "READY") {
    session = data.session_id;
    sessionUrl = data.resume_gateway_url;
    console.log(`Connected as ${data.user.username}`);
  } else if (name === "INTERACTION_CREATE" && data.type === 2) {
    const command = commands.find((command) => command.name === data.data.name);
    const user = (data.member?.user ?? data.user).username;
    const url = `${api}/interactions/${data.id}/${data.token}/callback`;
    const answer = { type: 4, data: { content: command.run(user) } };
    await call(`answer to /${command.name}`, "POST", url, answer, false, 2);
  }
}

// Stays connected as long as possible. Gives the code of the end.
function listen(url) {
  return new Promise((resolve) => {
    const socket = new WebSocket(`${url}/?v=10&encoding=json`);
    const send = (op, d) => socket.send(JSON.stringify({ op, d }));
    let isAnswered = true;
    let timer = null;
    const beat = () => {
      if (!isAnswered) return socket.close(4000);
      isAnswered = false;
      send(1, sequence);
    };
    socket.onclose = (event) => {
      clearTimeout(timer);
      clearInterval(timer);
      resolve(event.code);
    };
    socket.onerror = () => {}; // onclose follows.
    socket.onmessage = async (event) => {
      const { op, d, s, t } = JSON.parse(event.data);
      if (s) sequence = s;
      if (op === 0) {
        handleEvent(t, d).catch((error) => console.log(error.message));
      } else if (op === 1) {
        isAnswered = true;
        beat();
      } else if (op === 11) {
        isAnswered = true;
      } else if (op === 7) {
        socket.close(4000);
      } else if (op === 9) {
        if (!d) session = sessionUrl = sequence = null;
        await sleep(1 + 4 * Math.random());
        socket.close(4000);
      } else if (op === 10) {
        timer = setTimeout(() => {
          beat();
          timer = setInterval(beat, d.heartbeat_interval);
        }, d.heartbeat_interval * Math.random());
        if (session) {
          send(6, { token, session_id: session, seq: sequence });
        } else {
          const properties = { os: "linux", browser: "node", device: "node" };
          send(2, { token, intents: 0, properties });
        }
      }
    };
  });
}

const firstUrl = (await call("connection", "GET", `${api}/gateway/bot`, null, true, 10)).url;
await registerCommands();
let wait = 1;
while (true) {
  const start = Date.now();
  const code = await listen(sessionUrl ?? firstUrl);
  if (code === 4004 || (code >= 4010 && code <= 4014)) {
    throw new Error(`connection refused with code ${code}, check the token of the bot`);
  }
  if (code === 4007 || code === 4009) session = sessionUrl = sequence = null;
  if (Date.now() - start > 60000) wait = 1;
  console.log(`Connection lost (${code}), new attempt`);
  await sleep(wait);
  wait = Math.min(wait * 2, 120);
}
