# TubaRig

An open, approachable multieffects rig for electronic tuba and other low brass: plug in a
mic and a gamepad, build effect chains and gamepad bindings visually, and play.

**Status:** early development. See [PLAN.md](PLAN.md) for the design and [PROGRESS.md](PROGRESS.md)
for what works so far.

**Manual:** [tubarig.sousastep.quest](https://tubarig.sousastep.quest) (its pages are in [manual/](manual/index.md)).

## Build (macOS)

Needs Xcode ≥ 15.2, CMake ≥ 3.31 and [just](https://github.com/casey/just).

```bash
git clone --recursive https://github.com/Sousastep/TubaRig.git
cd TubaRig
just build
just test
just run
```

## AI control

An AI client such as Claude can read and edit the running rig, its bindings and its visuals: ask it to
build an effect chain or map a controller, and watch each block and cord appear on the canvas
as you hear it. It works through `tubarig-mcp`, a small [MCP](https://modelcontextprotocol.io)
server that `just build` puts at `build/Debug/tubarig-mcp`. See
[PLAN_AI_CONTROL.md](PLAN_AI_CONTROL.md) for the design.

### Setup

1. Build TubaRig (`just build`).
2. Register the bridge with your AI client, once, using its absolute path:
   - **Claude Code**, from the TubaRig folder:

     ```bash
     claude mcp add tubarig -- "$(pwd)/build/Debug/tubarig-mcp"
     ```

     This registers it for sessions in this folder. Add `--scope user` to use it from anywhere.
   - **Claude Desktop** (or another MCP client): add it to the client's MCP servers, e.g. in
     `~/Library/Application Support/Claude/claude_desktop_config.json`:

     ```json
     {
       "mcpServers": {
         "tubarig": { "command": "/path/to/TubaRig/build/Debug/tubarig-mcp" }
       }
     }
     ```

     Then restart the client.
3. Run TubaRig (`just run`) and click **AI: off** in the toolbar so it reads **AI: ON**. AI
   control is off at every launch.
4. Start a new session in your AI client. Within a couple of seconds the button reads
   **AI: live** and the status line names the client.

### Using it

Ask in plain words, for example "what's in my rig?", "add a slow, deep phaser before the
output", or "make the Y button toggle the stutter". The AI can:

- read the rig, the bindings, the meters, and every block type's ports and parameters;
- add, wire, insert, move and delete effect blocks, change parameters and variants;
- add and wire binding blocks and change their settings (controllers, shapers, logic, Targets).

Every AI edit is an ordinary undo step. A multi-step build is grouped, so one **cmd+Z** in the
Rig (or Bindings) editor takes it all back.

**Safety:** the bridge only talks to TubaRig on this Mac (127.0.0.1, with a token in
`~/Library/Application Support/TubaRig/control.json` that only you can read). A level can rise
at most 6 dB per AI step, and edits come at least 150 ms apart so you can follow them.

**If it doesn't connect:** check the button reads **AI: ON**. A client session started before
you built a new TubaRig keeps the old bridge until you restart it. Any tool call while AI is
off returns a message asking you to turn it on.

## License

GPL-2.0-or-later. See [LICENSE](LICENSE).
