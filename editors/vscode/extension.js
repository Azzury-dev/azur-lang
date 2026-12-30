// Role: connects VS Code to azur lsp, the server that understands Azur.
// Receives: the changes of the .azr files, and what VS Code asks about them.
// Produces: the errors, the suggestions, the documentation... given by the server.
//
// Without azur, only the colors and the snippets remain: package.json gives them alone.

const fs = require("fs");
const path = require("path");
const vscode = require("vscode");
const { Client } = require("./client");

const MAX_RESTARTS = 3; // In a row, before giving up.
const STABLE_TIME = 60000; // A server that lives longer, in milliseconds, is not at fault.

let client; // undefined if there is no server.
let errors; // Of each file, in VS Code.
let restarts = 0;
let restartTimer;

// Not the old versions that git shows: their imports cannot be found.
const SCHEMES = ["file", "untitled"];
const SELECTOR = SCHEMES.map((scheme) => ({ language: "azur", scheme }));
const isAzur = (document) => document.languageId === "azur" && SCHEMES.includes(document.uri.scheme);
const toUri = (document) => document.uri.toString();

// --- From the protocol to VS Code ---

const toPosition = ({ line, character }) => new vscode.Position(line, character);
const toRange = ({ start, end }) => new vscode.Range(toPosition(start), toPosition(end));
const toEdit = ({ range, newText }) => new vscode.TextEdit(toRange(range), newText);
const toMarkdown = (text) => new vscode.MarkdownString(text);

function toDiagnostic({ range, message, code }) {
  const diagnostic = new vscode.Diagnostic(toRange(range), message);
  diagnostic.code = code;
  diagnostic.source = "azur";
  return diagnostic;
}

function toCompletion(item) {
  // The numbers of the protocol start at 1, those of VS Code at 0.
  const completion = new vscode.CompletionItem(item.label, item.kind - 1);
  completion.detail = item.detail;
  completion.documentation = item.documentation && toMarkdown(item.documentation.value);
  completion.additionalTextEdits = item.additionalTextEdits?.map(toEdit);
  return completion;
}

function toSignatureHelp({ signatures, activeSignature, activeParameter }) {
  const help = new vscode.SignatureHelp();
  help.signatures = signatures.map(({ label, documentation, parameters }) => {
    const signature = new vscode.SignatureInformation(
      label, documentation && toMarkdown(documentation.value));
    signature.parameters = parameters.map((p) => new vscode.ParameterInformation(p.label));
    return signature;
  });
  help.activeSignature = activeSignature;
  help.activeParameter = activeParameter;
  return help;
}

function toWorkspaceEdit({ changes }) {
  const edit = new vscode.WorkspaceEdit();
  for (const [uri, edits] of Object.entries(changes)) {
    edit.set(vscode.Uri.parse(uri), edits.map(toEdit));
  }
  return edit;
}

// --- What VS Code asks ---

// Returns undefined, which means no answer, if there is no server.
async function ask(method, document, position, more) {
  const { line, character } = position ?? {};
  return client?.request(`textDocument/${method}`, {
    textDocument: { uri: toUri(document) },
    ...(position && { position: { line, character } }),
    ...more,
  });
}

// For the requests whose failure means nothing to the user: the server has just stopped.
async function askQuietly(...parameters) {
  try {
    return (await ask(...parameters)) ?? undefined;
  } catch {
    return undefined;
  }
}

const completionProvider = {
  async provideCompletionItems(document, position) {
    return (await askQuietly("completion", document, position))?.map(toCompletion);
  },
};

const hoverProvider = {
  async provideHover(document, position) {
    const hover = await askQuietly("hover", document, position);
    return hover && new vscode.Hover(toMarkdown(hover.contents.value), toRange(hover.range));
  },
};

const signatureProvider = {
  async provideSignatureHelp(document, position) {
    const help = await askQuietly("signatureHelp", document, position);
    return help && toSignatureHelp(help);
  },
};

const definitionProvider = {
  async provideDefinition(document, position) {
    const place = await askQuietly("definition", document, position);
    return place && new vscode.Location(vscode.Uri.parse(place.uri), toRange(place.range));
  },
};

// Here an error is the reason of a refusal: VS Code shows it.
const renameProvider = {
  async prepareRename(document, position) {
    const range = await ask("prepareRename", document, position);
    return range && toRange(range);
  },
  async provideRenameEdits(document, position, newName) {
    const edit = await ask("rename", document, position, { newName });
    return edit && toWorkspaceEdit(edit);
  },
};

const formattingProvider = {
  async provideDocumentFormattingEdits(document, options) {
    return (await askQuietly("formatting", document, undefined, { options }))?.map(toEdit);
  },
};

// The rules of language-configuration.json cannot place the second case of a match, nor its end.
const typingProvider = {
  async provideOnTypeFormattingEdits(document, position, character, options) {
    const { tabSize, insertSpaces } = options;
    const more = { ch: character, options: { tabSize, insertSpaces } };
    return (await askQuietly("onTypeFormatting", document, position, more))?.map(toEdit);
  },
};

// --- Texts sent to the server ---

function open(document) {
  if (isAzur(document)) {
    client?.notify("textDocument/didOpen", {
      textDocument: {
        uri: toUri(document),
        languageId: "azur",
        version: document.version,
        text: document.getText(),
      },
    });
  }
}

function change({ document, contentChanges }) {
  if (isAzur(document) && contentChanges.length > 0) {
    client?.notify("textDocument/didChange", {
      textDocument: { uri: toUri(document), version: document.version },
      contentChanges: [{ text: document.getText() }],
    });
  }
}

function close(document) {
  if (isAzur(document)) {
    client?.notify("textDocument/didClose", { textDocument: { uri: toUri(document) } });
  }
}

// A file changed on the disk: perhaps one that an open file imports.
function noticeFileChange() {
  client?.notify("workspace/didChangeWatchedFiles", { changes: [] });
}

// --- Life of the server ---

async function warn(message) {
  const settings = "Open the settings";
  const choice = await vscode.window.showWarningMessage(
    `Azur: ${message} Only the colors and the snippets work.`, settings);
  if (choice === settings) {
    vscode.commands.executeCommand("workbench.action.openSettings", "azur.path");
  }
}

// Windows would first look for azur.exe in the current folder: a downloaded project could then
// start its own program. A name is only searched in the PATH.
function findProgram(command) {
  if (/[\\/]/.test(command)) {
    return fs.existsSync(command) ? command : undefined;
  }
  const isWindows = process.platform === "win32";
  const name = isWindows && !/\.exe$/i.test(command) ? `${command}.exe` : command;
  const folders = (process.env.PATH ?? "").split(path.delimiter).filter(path.isAbsolute);
  return folders.map((folder) => path.join(folder, name)).find((file) => fs.existsSync(file));
}

function onNotification(method, params) {
  if (method === "textDocument/publishDiagnostics") {
    errors.set(vscode.Uri.parse(params.uri), params.diagnostics.map(toDiagnostic));
  }
}

function start() {
  const command = vscode.workspace.getConfiguration("azur").get("path") || "azur";
  const program = findProgram(command);
  if (!program) {
    warn(`"${command}" was not found. Install Azur then restart VS Code, or write its full ` +
      "path in the setting azur.path.");
    return;
  }
  const startTime = Date.now();
  let isReady = false;
  let started;
  try {
    started = new Client(program, onNotification, (reason) => {
      client = undefined;
      errors.clear();
      onStop(program, reason, isReady, Date.now() - startTime);
    });
  } catch (error) { // Not even a program.
    warn(`${program} does not start (${error.message}).`);
    return;
  }
  client = started;
  started.request("initialize", { processId: process.pid, rootUri: null, capabilities: {} })
    .then(() => {
      isReady = true;
      started.notify("initialized", {});
      vscode.workspace.textDocuments.forEach(open);
    }, () => {}); // It stopped before answering: see onStop.
}

function onStop(program, reason, wasReady, lifeTime) {
  if (!wasReady) {
    // azur prints its usage if it does not know lsp.
    const isOld = /usage: azur/.test(reason);
    warn(isOld ? `${program} is too old: the extension needs azur 1.2 or later.`
      : `${program} does not start (${reason}).`);
    return;
  }
  restarts = lifeTime > STABLE_TIME ? 1 : restarts + 1;
  if (restarts > MAX_RESTARTS) {
    warn(`azur lsp stopped several times (${reason}).`);
    return;
  }
  restartTimer = setTimeout(start, 1000 * restarts);
}

function stop() {
  clearTimeout(restartTimer);
  client?.stop();
  client = undefined;
  errors.clear();
}

function activate(context) {
  errors = vscode.languages.createDiagnosticCollection("azur");
  const watcher = vscode.workspace.createFileSystemWatcher("**/{*.azr,azur.toml,azur.lock}");
  const { languages, workspace } = vscode;
  context.subscriptions.push(
    errors,
    watcher,
    watcher.onDidCreate(noticeFileChange),
    watcher.onDidChange(noticeFileChange),
    watcher.onDidDelete(noticeFileChange),
    workspace.onDidOpenTextDocument(open),
    workspace.onDidChangeTextDocument(change),
    workspace.onDidCloseTextDocument(close),
    workspace.onDidChangeConfiguration((event) => {
      if (event.affectsConfiguration("azur.path")) {
        stop();
        restarts = 0;
        start();
      }
    }),
    languages.registerCompletionItemProvider(SELECTOR, completionProvider, ".", ":", "\"", "/"),
    languages.registerHoverProvider(SELECTOR, hoverProvider),
    languages.registerSignatureHelpProvider(SELECTOR, signatureProvider, "(", ","),
    languages.registerDefinitionProvider(SELECTOR, definitionProvider),
    languages.registerRenameProvider(SELECTOR, renameProvider),
    languages.registerDocumentFormattingEditProvider(SELECTOR, formattingProvider),
    languages.registerOnTypeFormattingEditProvider(SELECTOR, typingProvider, "e", "d", "f", " "),
  );
  start();
}

module.exports = { activate, deactivate: stop };
