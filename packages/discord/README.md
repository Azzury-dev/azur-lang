# discord

Write a Discord bot that answers slash commands.

```lua
import "pkg/discord" as discord

function main()
  local bot = discord.create()
  bot:command("ping", "Answers pong", function(interaction)
    interaction:reply(`Pong, {interaction.user}!`)
  end)
  bot:run()
end
```

## Trying it

1. On <https://discord.com/developers/applications>, create an application. In "Bot", copy the
   token. In "OAuth2", make a link with the scopes `bot` and `applications.commands`, and open
   it to add the bot to a server.
2. In the folder `examples/discord_bot`:

   ```
   azur install
   read -rs DISCORD_TOKEN && export DISCORD_TOKEN
   azur run main.azr
   ```

   `read -rs` keeps the token out of the screen and of the history of the terminal.

The token is only read from the variable `DISCORD_TOKEN`. The package never prints it, and never
writes it in a file. Do not write it in your program either: whoever has it controls the bot.

## Reference

- `discord.create()`: a bot. Error if `DISCORD_TOKEN` is empty.
- `bot:command(name, description, run)`: `run` receives an interaction, and must answer within
  3 seconds. All the commands must be added before `bot:run()`,
  which replaces those that the application already had.
- `bot:run()`: registers the commands, connects the bot, and connects it again as long as needed.
  Error if Discord refuses the token or a command, or does not answer for the first five minutes.
- `interaction.command`, `interaction.user`.
- `interaction:reply(text)`, or `interaction:reply_privately(text)`, that only the person who
  wrote the command sees. Only one answer for each interaction.

An error in a command is printed, and the bot goes on.

Not there yet: commands with options, messages, buttons. libcurl must be installed, version
7.86 or later, with the WebSocket protocol.
