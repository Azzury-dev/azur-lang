// Role: shows the errors of Azur in VS Code.
// Receives: the .azr files opened or saved.
// Produces: the errors given by azur check --json, underlined in the text.

const { execFile } = require("child_process");
const fs = require("fs");
const path = require("path");
const vscode = require("vscode");

let collection;
let hasWarned = false; // One message is enough if azur is missing.
// The errors found by the last check of each file. They can be in a file that it imports.
const results = new Map();
// Number of the last check started for each file: an older one that ends later is ignored.
const lastChecks = new Map();

// azur counts the characters from 1, VS Code the UTF-16 units from 0.
function toPosition(lines, error) {
  const line = Math.max(error.line - 1, 0);
  const text = lines[line] ?? "";
  const before = Array.from(text).slice(0, Math.max(error.column - 1, 0)).join("");
  return new vscode.Position(line, before.length);
}

// From the error to the end of the word.
function toRange(lines, error) {
  const start = toPosition(lines, error);
  const rest = (lines[start.line] ?? "").slice(start.character);
  const word = /^(?:\w+|"[^"]*"|\S)/.exec(rest);
  return new vscode.Range(start, start.translate(0, word ? word[0].length : 1));
}

// Uri writes a path like VS Code does: on Windows, c:\folder and not C:/folder.
function toFullPath(checkedFile, file) {
  return vscode.Uri.file(path.resolve(path.dirname(checkedFile), file)).fsPath;
}

async function readLines(file) {
  try {
    const document = await vscode.workspace.openTextDocument(file);
    return document.getText().split(/\r?\n/);
  } catch {
    return [];
  }
}

function toDiagnostic(lines, error) {
  const hint = error.suggestion ? ` (did you mean ${error.suggestion}?)` : "";
  const range = toRange(lines, error);
  const diagnostic = new vscode.Diagnostic(range, error.message + hint);
  diagnostic.code = error.code;
  diagnostic.source = "azur";
  return diagnostic;
}

function errorsIn(file) {
  const found = new Map(); // Two checks can give the same error of an imported file.
  for (const error of [...results.values()].flat()) {
    if (error.file === file) {
      found.set(JSON.stringify(error), error);
    }
  }
  return [...found.values()];
}

// Replaces the errors that come from the check of this file. undefined forgets it.
async function update(checkedFile, errors) {
  const changed = new Set([...(results.get(checkedFile) ?? []), ...(errors ?? [])].map((e) => e.file));
  if (errors) {
    results.set(checkedFile, errors);
  } else {
    results.delete(checkedFile);
  }
  for (const file of changed) {
    const lines = await readLines(file);
    collection.set(vscode.Uri.file(file), errorsIn(file).map((e) => toDiagnostic(lines, e)));
  }
}

function warnOnce(message) {
  if (!hasWarned) {
    hasWarned = true;
    vscode.window.showWarningMessage(`Azur: ${message}`);
  }
}

// Windows would first look for azur.exe in the folder of the file: a downloaded project could
// then start its own program. A name is only searched in the PATH.
function findCommand(command) {
  if (process.platform !== "win32" || /[\\/]/.test(command)) {
    return command;
  }
  const name = /\.exe$/i.test(command) ? command : `${command}.exe`;
  const folders = (process.env.PATH ?? "").split(";").filter((folder) => path.isAbsolute(folder));
  return folders.map((folder) => path.join(folder, name)).find((file) => fs.existsSync(file));
}

function check(document) {
  if (document.languageId !== "azur" || document.uri.scheme !== "file") {
    return;
  }
  const file = document.uri.fsPath;
  const command = vscode.workspace.getConfiguration("azur").get("path") || "azur";
  const program = findCommand(command);
  if (!program) {
    warnOnce(`"${command}" not found. See the setting azur.path.`);
    return;
  }
  const options = { cwd: path.dirname(file), timeout: 20000, maxBuffer: 16 * 1024 * 1024 };
  const number = (lastChecks.get(file) ?? 0) + 1;
  lastChecks.set(file, number);
  execFile(program, ["check", file, "--json"], options, (failure, output, messages) => {
    if (lastChecks.get(file) !== number) {
      return;
    }
    let errors;
    try {
      errors = JSON.parse(output);
    } catch {
      const reason = failure?.code === "ENOENT" ? `"${command}" not found`
        : messages.trim() || failure?.message || "no answer";
      warnOnce(`${reason}. See the setting azur.path.`);
      return;
    }
    if (failure && errors.length === 0) { // A wrong azur.toml, for example.
      errors = [{ message: messages.trim(), file, line: 1, column: 1 }];
    }
    update(file, errors.map((e) => ({ ...e, file: toFullPath(file, e.file) })));
  });
}

function forget(uri) {
  lastChecks.set(uri.fsPath, (lastChecks.get(uri.fsPath) ?? 0) + 1);
  update(uri.fsPath, undefined);
}

function activate(context) {
  collection = vscode.languages.createDiagnosticCollection("azur");
  context.subscriptions.push(
    collection,
    vscode.workspace.onDidOpenTextDocument(check),
    vscode.workspace.onDidSaveTextDocument(check),
    vscode.workspace.onDidDeleteFiles((event) => event.files.forEach(forget)),
    vscode.workspace.onDidRenameFiles((event) => event.files.forEach((f) => forget(f.oldUri))),
  );
  vscode.workspace.textDocuments.forEach(check);
}

module.exports = { activate };
