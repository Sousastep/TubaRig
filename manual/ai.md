# AI control

An AI such as Claude can read and change your running rig. Ask in your own words, and watch the blocks appear while you hear them.

You don't need it for anything: it does what you could do by hand.

## Set it up

1. Build everything once. This makes the small program the AI talks to, `build/Debug/tubarig-mcp`:

    ```bash
    just build
    ```

2. Tell your AI app about it.

    === "Claude Code"

        In the TubaRig folder:

        ```bash
        claude mcp add tubarig -- "$(pwd)/build/Debug/tubarig-mcp"
        ```

    === "Claude Desktop"

        Add this to `~/Library/Application Support/Claude/claude_desktop_config.json`, with the real path to your TubaRig folder, and restart Claude:

        ```json
        {
          "mcpServers": {
            "tubarig": { "command": "/path/to/TubaRig/build/Debug/tubarig-mcp" }
          }
        }
        ```

3. In TubaRig, click **AI: off** so it says **AI: ON**. It is off every time you start the app.
4. Start a new conversation. The button says **AI: live** when it is connected.

## What to ask

- "What's in my rig?"
- "Add a slow, deep phaser before the output."
- "Make the Y button toggle the stutter."
- "Make the arms on the bell swirl more when I play louder."
- "Write a script that adds an octave below my note."
- "Listen to my last take. Why does it sound muddy?"
- "Make it sound more like this WAV file." It tries changes on copies of your rig and shows you the best ones. You choose.

It hears nothing itself. It measures and draws pictures of the sound, so your ears decide. It can build [visuals](visuals.md) too, but it doesn't see the bell: tell it how it looks.

## Is it safe?

- Every change is an undo step. A bigger build is one step: ++cmd+z++ takes it all back.
- One step can raise a level by 6 dB at most.
- Only programs on your own Mac can connect. What the AI reads of your rig goes to the AI service you use.
- It can't press Rec, and it asks before it swaps your rig for one of its copies.
