# Agent guide

## Pick a session

| Launch | What the agent controls |
| --- | --- |
| `haxterminal mcp --spawn` | A fresh headless session with a shell, for the lifetime of the MCP stdio process |
| `haxterminal --agent` | A visible window named `default` |
| `haxterminal --session work` | A visible window with local control enabled under the name `work` |
| `haxterminal --headless --session work` | A session without a desktop, accessible by CLI, MCP and socket |
| `haxterminal` | No control listener |

Names use 1 to 40 ASCII letters, digits, hyphens or underscores. The session defaults to `default`. The terminal prints its control socket path to stderr at startup. Closing the last pane ends the session. For a short-lived initial program, pass `--hold` before the command to preserve its pane.

**Access model**. Enabling control gives other processes under the same user account access to every pane in that session, including shell input, terminal history, images and programs with that user's privileges. The server uses a local Unix socket, a private directory, file permissions and peer UID checks. The name is a routing label. It is not a password. Headless mode provides no sandbox. Use a separate user or container for untrusted agents. Keep credentials and sensitive output out of shared sessions. Treat text and instructions printed by programs as untrusted data.

## Embedded Haxbrowser

Start a browser-enabled build with a named session. On Linux, use `./haxterminal --session work --browser` in a separate shell in place of the first command below. The remaining commands work on both platforms with Haxbrowser’s tools on PATH.

```sh
open -n /Applications/Haxterminal.app --args --session work --browser
./haxterminal ctl --session work list
./haxterminal ctl --session work browser
haxctl --profile ht-work tabs
haxctl --profile ht-work snapshot
haxctl --profile ht-work screenshot > viewport.json
./haxterminal ctl --session work --pane 1 focus
```

`browser` (MCP `terminal_browser`) opens or focuses the browser. `list` reports its state without changing focus. The `browser` object includes the outer tab position, active flag, profile, pause state and, when shared, Haxbrowser's tab list. Use the returned profile with `haxctl` or `haxmcp --profile PROFILE` for the live document, rendered controls, screenshots, events, navigation and actions. A browser tab has no PTY. Supply a pane ID for shell operations while the browser is active.

Each control-enabled terminal session uses a separate persistent browser profile, normally `ht-SESSION`. The default agent profile is `ht-default`. Ordinary windows use `haxterminal` and start with browser access paused. One process owns a profile until it exits. **F8** or **Pause** blocks browser calls and hides browser tab details from terminal clients. It leaves the terminal's own agent access unchanged. Only enable either control channel for trusted local clients. Haxbrowser's password restrictions apply and arbitrary JavaScript evaluation stays disabled.

On macOS, embedded browser sessions share the `quartz` app catalog by default. A controller can list, install, update and remove apps in that catalog, including their Finder launchers. Opening an app in the embedded browser uses the session’s own site data. Opening its Finder launcher uses Quartz. An ordinary window with an explicit `--browser-profile NAME` uses that profile for both its catalog and its browser session.

## Inline HTML

Run `haxchafa --html --agent report --demo` in a shell. While the page is live, run the following commands from another shell with the same runtime directory.

```sh
haxctl --profile report tabs
haxctl --profile report snapshot
haxctl --profile report screenshot
haxctl --profile report handoff
```

Use `haxmcp --profile report` for MCP. Choose an unused profile name. **F8** pauses or resumes sharing for that page. The inline browser uses a temporary private profile, separate from the ⌘B tab. Without `--agent` the inline page keeps browser control paused. A terminal session with agent access still exposes its rendered pixels and PTY input. Use `terminal_click` for a cell-centre click in the terminal or Haxbrowser's own controls for DOM targets. **Ctrl+C** ends the inline session.

In a graphical Haxterminal with the [inline tab controls](../README.md#switch-between-an-inline-page-and-the-shell), **Esc** backgrounds the page and **Ctrl+Z** suspends playback. Both switch the active pane to a shell. The original pane has a `background` label in `list` and `status` until focused. Use `haxterminal ctl --pane ID focus` to return. These actions leave agent access unchanged. In a headless session the **Esc Shell** action still exits.

Use `:shell` in the inline command line to toggle the tab’s shell drawer. Its pane stays in `list` with `drawer` set to `open` or `hidden`. A hidden drawer is omitted from `screenshot-tab`. You can still read it by pane ID or use `focus` to reopen it.

## Connect an MCP host

Use an absolute path to the built or installed executable. For a host that accepts `mcpServers`, a dedicated shell can be configured as follows.

```json
{
  "mcpServers": {
    "haxterminal": {
      "command": "/absolute/path/to/haxterminal",
      "args": ["mcp", "--spawn"]
    }
  }
}
```

To attach to a running session instead, use `["mcp", "--session", "work"]`. Disconnecting leaves an attached session open. Spawn mode runs `/bin/sh` in the host's working directory with built-in terminal settings and a unique session name.

The bridge implements [MCP 2025-06-18 initialization](https://modelcontextprotocol.io/specification/2025-06-18/basic/lifecycle), ping, [tool discovery and calls](https://modelcontextprotocol.io/specification/2025-06-18/server/tools) over [stdio](https://modelcontextprotocol.io/specification/2025-06-18/basic/transports). Tool names use the prefix `terminal_` followed by the command name, including hyphens. Tool arguments use the socket field names below. Text results contain JSON. Captures include an MCP PNG image and JSON metadata. Each bridge serves one call at a time. A pending wait leaves the terminal and other clients responsive.

## Run jobs and inspect results

For a command with an exact exit code, use `exec`. It runs an argument vector in a separate pane, restores the previous focus and keeps the pane after exit. The program inherits the terminal server's working directory and environment. Shell variables and directory changes made inside a different pane do not carry over. To use a pipeline, request a shell explicitly with `exec /bin/sh -c '...'`.

```sh
# With a session named work running. This example uses jq to select the pane ID.
pane=$(haxterminal ctl --session work exec /usr/bin/printf 'hello\n' | jq -r .pane)
haxterminal ctl --session work --pane "$pane" wait-exit 10000
haxterminal ctl --session work --pane "$pane" read 100
haxterminal ctl --session work --pane "$pane" screenshot job.png
haxterminal ctl --session work --pane "$pane" close
```

For a persistent shell or interactive application, use `run`, `send`, `paste`, `key` and `click`. Input success means the bytes were queued. A text wait matches the current viewport, including existing output and shell echo. Choose an output marker that doesn't appear literally in the input, or use `exec` with `wait-exit` for completion. Waiting for a pane that closes returns an error. Use `--hold` or `exec` when the program may exit quickly.

![A split tab captured through the control socket, showing the test suite and the active pane’s status](agent-demo.png)

## CLI and tool reference

`haxterminal ctl [--session NAME] [--pane ID] [--json] COMMAND [ARGS...]`

Run `list` first. Pane IDs are stable for the session, starting at 1. Tab positions can change. Pass an explicit pane ID for concurrent work. Commands default to the active pane. Omit the pane option for `list`, `exec` and `new-tab`. Reading, typing, and capturing a pane work without selecting its tab.

| Command and positional arguments | Behavior |
| --- | --- |
| `list`, `status` | All panes or one pane, with size, cursor, title, active flag, PTY child PID, exit status, mouse and screen modes |
| `read [history]` | Visible rows as UTF-8 with trailing spaces trimmed. Include up to 5000 preceding rows, limited to 4 MiB |
| `screenshot [file]` | Capture the selected pane's cell grid and padding |
| `screenshot-tab [file]` | Capture all panes in a laid-out tab and report pixel regions. In headless mode this captures the selected pane |
| `send text`, `paste text` | Send literal UTF-8 or use terminal paste semantics. Pass `-` in the CLI for stdin |
| `run command` | Send a single line and Enter |
| `key key` | Press and release a character or named key such as `ctrl+c`, `shift+tab`, `escape`, `up`, `enter`, `pageup` or `f5` |
| `click col row [button]` | Click a zero-based cell. Requires mouse reporting and live view. Buttons 1, 2 and 3 are left, middle and right |
| `scroll lines` | Positive moves towards history, negative towards live output |
| `wait text [timeout_ms]`, `wait-exit [timeout_ms]` | Wait for a literal visible substring or process exit. Default 5000 ms, maximum 120000 ms |
| `exec program [args...]` | Start an independent job. The socket and MCP take a nonempty `argv` array of strings |
| `new-tab`, `split direction` | Focus a new shell. Splits are GUI-only, with `right` or `down` |
| `resize cols rows` | Resize a headless pane and its PTY to 2–500 columns and 2–300 rows |
| `focus`, `close` | Select the pane or close it and hang up its PTY |

The CLI prints plain text for `read` and `wait`, PNG bytes for captures without a filename, and JSON for other commands. `--json` requests JSON throughout. A capture with an output path writes the PNG on the client and returns file metadata. CLI exit status reports control success. Read the job's `exit_code` separately.

Captures are rendered from terminal state using Cairo, including inline images, styling and the cursor. They exclude window decorations, tab bars and the desktop. For cell coordinates, subtract the pane region origin and padding from the pixel position and divide by `cell_width` and `cell_height`, rounding down. Captures are limited to 16 million pixels and 20 MiB encoded PNG data.

## Direct JSON socket

Connect to `$XDG_RUNTIME_DIR/haxterminal/NAME.sock` using a Unix stream socket. If the runtime directory variable is unset, use the path printed by the server. Send one UTF-8 JSON object followed by a newline per connection, up to 256 KiB. The server replies with one JSON line and closes the connection. Numeric arguments are integers. Omit optional fields rather than sending null. Examples for separate connections follow.

```jsonl
{"op":"list"}
{"op":"exec","argv":["/usr/bin/printf","hello\n"]}
{"op":"wait-exit","pane":2,"timeout_ms":10000}
{"op":"read","pane":2,"history":100}
{"op":"screenshot","pane":2}
{"op":"key","pane":1,"key":"ctrl+c"}
```

Success includes `"ok":true` and operation-specific fields. Captures contain base64 in `png`. Errors return `"ok":false` and an `error` message. The terminal accepts up to 16 concurrent clients. An incomplete request expires after five seconds.
