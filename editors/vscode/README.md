# Azur for VS Code

Colors for `.azr` files, and the errors of `azur check` when a file is opened or saved.

To install it, from the root of the project:

```
make install
ln -s "$PWD/editors/vscode" ~/.vscode/extensions/azzury-dev.azur-0.8.0
```

Then restart VS Code. If it does not find `azur`, write its full path in the setting
`azur.path`.
