# Azur for VS Code

Colors for `.azr` files, and the errors of `azur check` when a file is opened or saved.

To install it, from the root of the project:

```
make install
make vscode
code --install-extension build/azur.vsix
```

Then restart VS Code. If it does not find `azur`, write its full path in the setting
`azur.path`.
