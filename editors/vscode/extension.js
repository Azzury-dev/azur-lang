// Role: shows the errors of Azur in VS Code.
// Receives: the .azr files opened or saved.
// Produces: the errors given by azur check --json, underlined in the text.

const { execFile } = require("child_process");
const path = require("path");
const vscode = require("vscode");

let collection;
let hasWarned = false; // One message is enough if azur is missing.
// For each checked file, the files where its errors are: a check replaces them all.
const reportedFiles = new Map();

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

async function show(checkedFile, errors) {
  const byFile = new Map([[checkedFile, []]]);
  for (const error of errors) {
    const file = path.resolve(path.dirname(checkedFile), error.file);
    byFile.set(file, [...(byFile.get(file) ?? []), error]);
  }
  for (const file of reportedFiles.get(checkedFile) ?? []) {
    collection.delete(vscode.Uri.file(file));
  }
  reportedFiles.set(checkedFile, [...byFile.keys()]);
  for (const [file, fileErrors] of byFile) {
    const lines = fileErrors.length > 0 ? await readLines(file) : [];
    collection.set(vscode.Uri.file(file), fileErrors.map((e) => toDiagnostic(lines, e)));
  }
}

function warnOnce(message) {
  if (!hasWarned) {
    hasWarned = true;
    vscode.window.showWarningMessage(`Azur: ${message}`);
  }
}

function check(document) {
  if (document.languageId !== "azur" || document.uri.scheme !== "file") {
    return;
  }
  const file = document.uri.fsPath;
  const command = vscode.workspace.getConfiguration("azur").get("path");
  const options = { cwd: path.dirname(file), timeout: 20000, maxBuffer: 16 * 1024 * 1024 };
  execFile(command, ["check", file, "--json"], options, (failure, output, messages) => {
    let errors;
    try {
      errors = JSON.parse(output);
    } catch {
      const reason = failure?.code === "ENOENT" ? `"${command}" not found` : messages;
      warnOnce(`${reason}. See the setting azur.path.`);
      return;
    }
    if (failure && errors.length === 0) { // A wrong azur.toml, for example.
      errors = [{ message: messages.trim(), file, line: 1, column: 1 }];
    }
    show(file, errors);
  });
}

function activate(context) {
  collection = vscode.languages.createDiagnosticCollection("azur");
  context.subscriptions.push(
    collection,
    vscode.workspace.onDidOpenTextDocument(check),
    vscode.workspace.onDidSaveTextDocument(check),
  );
  vscode.workspace.textDocuments.forEach(check);
}

module.exports = { activate };
