# Azur in an editor

`azur lsp` understands Azur for any editor that knows the Language Server Protocol. The editor starts
it by itself, and talks with it on its standard input and output. It gives:

- the errors while you write, the same as `azur check`;
- the suggestions: variables, functions, fields and methods of a type, files to import, keywords;
- the type and the comment of the name under the mouse. The comment is made of the lines `--` just above a
  function or a type, or after a field on its line;
- the parameters of the function being called;
- the way to the declaration of a name;
- renaming, in all the files of the project. It is refused if the new name would change the meaning of the
  program, or if a file that uses the name has errors;
- the formatting of `azur fmt`, and the place of `case`, `else` and `end` while you type.

You need azur 1.2 or later: `azur --version`.

## VS Code

See [editors/vscode](../editors/vscode/README.md).

## Neovim

Tried with Neovim 0.13. Version 0.11 or later is needed. In `~/.config/nvim/init.lua`:

```lua
vim.filetype.add({ extension = { azr = "azur" } })

vim.lsp.config("azur", {
  cmd = { "azur", "lsp" },
  filetypes = { "azur" },
  root_markers = { "azur.toml", ".git" },
})
vim.lsp.enable("azur")

-- The colors of Lua, which are close.
vim.api.nvim_create_autocmd("FileType", {
  pattern = "azur",
  callback = function(event)
    vim.schedule(function() vim.bo[event.buf].syntax = "lua" end)
  end,
})

-- The suggestions while you write.
vim.api.nvim_create_autocmd("LspAttach", {
  callback = function(event)
    vim.lsp.completion.enable(true, event.data.client_id, event.buf, { autotrigger = true })
  end,
})
```

Then `K` shows the documentation, `grn` renames, `Ctrl-]` goes to the declaration, and
`:lua vim.lsp.buf.format()` formats. If nothing happens, `:checkhealth vim.lsp` says why.

## Zed

**Not tried yet**: this follows the documentation of Zed. Tell us if it does not work.

Zed only accepts a new language through an extension with a Tree-sitter grammar, which Azur does not have.
In the meantime, a project can present its `.azr` files as Lua, and replace the server of Lua by `azur`:

1. Install the Lua extension of Zed.
2. In the project, write `.zed/settings.json`, with the full path of azur (`which azur` gives it, or
   `where azur` on Windows):

```json
{
  "file_types": { "Lua": ["azr"] },
  "languages": { "Lua": { "language_servers": ["lua-language-server"] } },
  "lsp": {
    "lua-language-server": {
      "binary": { "path": "/home/me/.local/bin/azur", "arguments": ["lsp"] }
    }
  }
}
```

Use it only in a project without Lua files: `azur` would also receive them.

## Another editor

- Command: `azur lsp`. `azur lsp --stdio` does the same.
- Files: `*.azr`. Name of the language: `azur`.
- The whole text is sent at each change. Positions count UTF-16 units, the default of the protocol.

## If something is wrong

- No error shown: run `azur check file.azr` in a terminal. If it works, the editor does not find `azur`:
  give it the full path.
- An error of an imported file is shown on the `import`, with the name and the line of this file.
- A method is called with `:`. If you choose it after a `.`, the dot is corrected.
