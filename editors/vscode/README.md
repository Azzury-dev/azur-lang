# Azur for VS Code

For `.azr` files, on Linux and Windows:

- errors while you write;
- suggestions, documentation of a name, help on the parameters;
- go to definition, rename, format (`azur fmt`);
- colors and snippets: `fun`, `main`, `method`, `fn`, `type`, `if`, `ife`, `while`, `for`, `fori`, `forp`,
  `import`, `pcall`.

All but the colors and the snippets come from `azur lsp`: azur 1.2 or later must be installed.

To install the extension, download `azur-VERSION.vsix` from the
[releases](https://github.com/Azzury-dev/azur-lang/releases), then:

```
code --install-extension azur-VERSION.vsix
```

Or, from the root of the project, on Linux:

```
make install
make vscode
code --install-extension build/azur.vsix
```

Then restart VS Code. If a message says that `azur` was not found, write its full path in the setting
`azur.path`. To format each time a file is saved, turn on the setting `editor.formatOnSave`.

In `.azr` files, the list of suggestions opens while you type, even if an AI assistant also suggests code
or if your general settings say otherwise. To change it, only for Azur:

```json
"[azur]": { "editor.quickSuggestions": { "other": "off" } }
```
