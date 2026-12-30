// Tests the VS Code extension with an imitation of VS Code and the real azur lsp.
// Usage: node tests/lsp/extension.js COMPILER FOLDER

const assert = require("assert");
const { execFileSync } = require("child_process");
const fs = require("fs");
const Module = require("module");
const path = require("path");

const [compiler, folder] = process.argv.slice(2).map((name) => path.resolve(name));
const root = path.resolve(__dirname, "../../editors/vscode");
const isWindows = process.platform === "win32";
const program = isWindows && !compiler.endsWith(".exe") ? `${compiler}.exe` : compiler;

// --- Imitation of VS Code: only what the extension uses ---

const warnings = [];
const providers = {};
const listeners = {};
const shownErrors = new Map();
const documents = [];
let azurPath = program;

class Position {
  constructor(line, character) { Object.assign(this, { line, character }); }
}
class Range {
  constructor(start, end) { Object.assign(this, { start, end }); }
}
class Item {
  constructor(...values) { this.values = values; }
}
class WorkspaceEdit {
  constructor() { this.files = new Map(); }
  set(uri, edits) { this.files.set(uri.toString(), edits); }
}

const listen = (name) => (listener) => { listeners[name] = listener; };
const register = (name) => (language, provider) => { providers[name] = provider; };

const vscode = {
  Position, Range, WorkspaceEdit,
  TextEdit: Item, MarkdownString: Item, Diagnostic: Item, CompletionItem: Item, Hover: Item,
  Location: Item, SignatureHelp: Item, SignatureInformation: Item, ParameterInformation: Item,
  Uri: { parse: (text) => ({ toString: () => text }) },
  window: { showWarningMessage: async (message) => { warnings.push(message); } },
  commands: { executeCommand() {} },
  languages: {
    createDiagnosticCollection: () => ({
      set: (uri, errors) => shownErrors.set(uri.toString(), errors),
      clear: () => shownErrors.clear(),
    }),
    registerCompletionItemProvider: register("completion"),
    registerHoverProvider: register("hover"),
    registerSignatureHelpProvider: register("signature"),
    registerDefinitionProvider: register("definition"),
    registerRenameProvider: register("rename"),
    registerDocumentFormattingEditProvider: register("formatting"),
    registerOnTypeFormattingEditProvider: register("typing"),
  },
  workspace: {
    textDocuments: documents,
    getConfiguration: () => ({ get: () => azurPath }),
    createFileSystemWatcher: () => ({ onDidCreate() {}, onDidChange() {}, onDidDelete() {} }),
    onDidOpenTextDocument: listen("open"),
    onDidChangeTextDocument: listen("change"),
    onDidCloseTextDocument: listen("close"),
    onDidChangeConfiguration: listen("configuration"),
  },
};

const load = Module._load;
Module._load = (name, ...rest) => (name === "vscode" ? vscode : load(name, ...rest));
// The servers started by the extension, to stop one of them.
const childProcess = require("child_process");
const servers = [];
const { spawn } = childProcess;
childProcess.spawn = (...values) => {
  servers.push(spawn(...values));
  return servers.at(-1);
};
const extension = require(root);

// --- Tests ---

async function waitFor(isDone, what) {
  for (let i = 0; i < 1000; i++) {
    if (isDone()) {
      return;
    }
    await new Promise((resolve) => setTimeout(resolve, 20));
  }
  assert.fail(`${what} did not happen`);
}

const uri = "file:///folder/main.azr";
const document = {
  languageId: "azur",
  version: 1,
  uri: { scheme: "file", toString: () => uri },
  text: "function main()\n  local names = { \"a\" }\n  names.\nend\n",
  getText() { return this.text; },
};

function change(text) {
  document.text = text;
  document.version++;
  listeners.change({ document, contentChanges: [{}] });
}

async function testFeatures() {
  await waitFor(() => shownErrors.get(uri)?.length === 1, "the error of the first text");
  const place = new Position(2, 8);
  const items = await providers.completion.provideCompletionItems(document, place);
  assert(items.some((item) => item.values[0] === "insert"), "names. does not suggest insert");

  change("function main()\n  local names = { \"a\" }\n  names:insert(1, \"b\")\nend\n");
  await waitFor(() => shownErrors.get(uri)?.length === 0, "the end of the error");
  const hover = await providers.hover.provideHover(document, new Position(2, 4));
  assert.match(hover.values[0].values[0], /names: \{string\}/);
  const help = await providers.signature.provideSignatureHelp(document, new Position(2, 18));
  assert.equal(help.activeParameter, 1);
  const definition = await providers.definition.provideDefinition(document, new Position(2, 4));
  assert.equal(definition.values[1].start.line, 1);
  const edit = await providers.rename.provideRenameEdits(document, new Position(2, 4), "all");
  assert.equal(edit.files.get(uri).length, 2);
  await assert.rejects(providers.rename.prepareRename(document, new Position(2, 11)), /library/);
  change("function main()\nprint( 1 )\nend\n");
  const [format] = await providers.formatting.provideDocumentFormattingEdits(document, {});
  assert.match(format.values[1], /^ {2}print\(1\)$/m);
  change("function f(s: Shape)\n  match s\n  end");
  assert.deepEqual(await typeAt(2, 5), []);
  change("function f(s: Shape)\n  match s\n  case");
  assert.equal((await typeAt(2, 6))[0].values[1], "    ");
  assert.deepEqual(warnings, []);
}

function typeAt(line, character) {
  return providers.typing.provideOnTypeFormattingEdits(
    document, new Position(line, character), "e", { tabSize: 2, insertSpaces: true });
}

async function testRestart() {
  change("function main()\n  print(unknown)\nend\n");
  await waitFor(() => shownErrors.get(uri)?.length === 1, "the error before the stop");
  servers.at(-1).kill();
  await waitFor(() => shownErrors.size === 0, "the stop");
  const lost = await providers.hover.provideHover(document, new Position(0, 0));
  assert.equal(lost, undefined);
  await waitFor(() => shownErrors.get(uri)?.length === 1, "the restart");
  assert.deepEqual(warnings, []);
}

async function testWrongProgram(command, message) {
  azurPath = command;
  warnings.length = 0;
  listeners.configuration({ affectsConfiguration: () => true });
  await waitFor(() => warnings.length > 0, `a message for ${command}`);
  assert.equal(warnings.length, 1);
  assert.match(warnings[0], message);
  // Nothing else must break.
  change("function main() end\n");
  assert.equal(await providers.hover.provideHover(document, new Position(0, 0)), undefined);
}

// Each snippet, with its default values, is well written.
function testSnippets() {
  const snippets = JSON.parse(fs.readFileSync(path.join(root, "snippets/azur.json"), "utf8"));
  for (const [name, { body }] of Object.entries(snippets)) {
    let text = body.join("\n");
    while (/\$\{\d+:[^${}]*\}/.test(text)) {
      text = text.replace(/\$\{\d+:([^${}]*)\}/g, "$1");
    }
    text = text.replace(/\$\{?\d+\}?/g, "");
    text = name === "Anonymous function" ? `local f = ${text}` : text;
    const isDeclaration = /^(function|type|enum|import)/.test(text);
    const file = path.join(folder, "snippet.azr");
    fs.writeFileSync(file, isDeclaration ? text : `function main()\n${text}\nend\n`);
    execFileSync(program, ["--tree", file]); // An exception if the text is wrong.
  }
}

// With "offWhenInlineCompletions" in the settings of the user, an AI assistant hides the list.
function testDefaultSettings() {
  const description = JSON.parse(fs.readFileSync(path.join(root, "package.json"), "utf8"));
  const settings = description.contributes.configurationDefaults["[azur]"];
  // Without comments nor strings: VS Code takes those of the user, if they are given one by one.
  assert.deepEqual(settings["editor.quickSuggestions"], { other: "on" });
  assert.equal(settings["editor.formatOnType"], true); // For the cases of a match.
}

async function main() {
  fs.mkdirSync(folder, { recursive: true });
  testSnippets();
  testDefaultSettings();
  documents.push(document);
  extension.activate({ subscriptions: [] });
  await testFeatures();
  await testRestart();
  await testWrongProgram("azur-absent", /"azur-absent" was not found/);
  await testWrongProgram(path.join(folder, "absent"), /was not found/);
  // node does not know lsp either, and an old azur prints its usage.
  await testWrongProgram(process.execPath, /does not start/);
  const text = path.join(folder, "text.exe"); // Neither a program nor a script.
  fs.writeFileSync(text, "hello", { mode: 0o755 });
  await testWrongProgram(text, /does not start/);
  if (!isWindows) {
    const old = path.join(folder, "old_azur");
    fs.writeFileSync(old, "#!/bin/sh\necho 'azur: error E0901: usage: azur COMMAND' >&2\nexit 1\n",
      { mode: 0o755 });
    await testWrongProgram(old, /too old: the extension needs azur 1\.2/);
  }
  azurPath = program;
  listeners.configuration({ affectsConfiguration: () => true });
  change("function main()\n  print(unknown)\nend\n");
  await waitFor(() => shownErrors.get(uri)?.length === 1, "the return of azur");
  extension.deactivate();
  await waitFor(() => servers.at(-1).exitCode === 0, "the end of the server");
  console.log("OK: the VS Code extension");
}

main().catch((error) => {
  console.error("FAILED: the VS Code extension");
  console.error(error);
  process.exit(1);
});
