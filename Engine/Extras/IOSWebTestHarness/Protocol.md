# IOSWebTestHarness: protocol and usage

How an agent (or a person) on a PC or Mac drives the IOSWebTestHarness app on an iPhone or iPad. The app itself is specified in
[NativeApp.md](NativeApp.md).

## Connecting

### Tools

The libimobiledevice tools ship in `Engine/Extras/ThirdPartyNotUE/libimobiledevice/`:

| Tool | Windows | Mac | Use |
|---|---|---|---|
| `idevice_id` | `x64/idevice_id.exe` | `Mac/idevice_id` | list connected devices (`-l`) |
| `iproxy` | `x64/iproxy.exe` | `Mac/iproxy` | forward a local TCP port to a port on the device over USB |
| `idevicefs` | `x64/idevicefs.exe` | `Mac/idevicefs` | list, push, pull and delete files in the app's container |
| `ideviceinfo` | `x64/ideviceinfo.exe` | `Mac/ideviceinfo` | device model and iOS version |
| `idevicesyslog` | `x64/idevicesyslog.exe` | `Mac/idevicesyslog` | the device's system log (WebKit and jetsam messages) |

Windows needs Apple's USB driver and the usbmuxd service, installed with iTunes or Apple Devices. The device must be paired (trusted) once,
by a person tapping "Trust" on the device.

### Port forwarding

```
iproxy 7790 7790              # local port 7790 -> device port 7790 (the command server)
iproxy 8080 8080              # optional: the app's static server, to fetch from it on the PC too
```

`iproxy` runs until stopped; start it in the background. Add `-u <UDID>` when more than one device is connected. Then connect a TCP
client to `127.0.0.1:7790`. (`Tools/harness.py --usb` talks to usbmuxd directly and needs no `iproxy`.)

### Over the network (optional)

With `"bind": "any"` and a `token` of at least 16 characters in `harness.json`, the app also listens on port 7791 (`tlsPort`) for
TLS 1.2 with a pre-shared key: cipher suite `TLS_PSK_WITH_AES_128_GCM_SHA256`, PSK identity `IOSWebTestHarness`, and a 32-byte key
`PBKDF2-HMAC-SHA256(password = token, salt = "IOSWebTestHarness", iterations = 200000)`. Completing the handshake is the authentication; the token itself is never
sent, and all traffic is encrypted. Inside the TLS stream the protocol is the same as on port 7790. The plain port 7790 only accepts
loopback connections (USB through usbmuxd, or the simulator's host). `harness.py --host <ip> --token <token>` connects this way
(Python 3.13 or later).

### Files

All paths are inside the app's container; the bundle identifier is `com.epicgames.IOSWebTestHarness` unless the app was built with
another.

```
idevicefs -b com.epicgames.IOSWebTestHarness ls /Documents
idevicefs -b com.epicgames.IOSWebTestHarness pull /Documents/Screenshots/shot.png ./shot.png
idevicefs -b com.epicgames.IOSWebTestHarness push -p ./Staged/ /Documents/www/
idevicefs -b com.epicgames.IOSWebTestHarness rm -r /Documents/www
```

`-c` (container, the default) addresses the whole container, so paths start with `/Documents`. `-f` addresses the Files-app view, where
`Documents` is the root. Use `-x -` to send many commands on stdin in one session.

When house_arrest is unavailable (some iOS versions restrict it for some apps), use the `fs.*` commands below instead.

### Web Inspector (optional)

The web view is created with `inspectable: true` by default. On a Mac, Safari's Develop menu lists it. On Windows,
`x64/ios_webkit_debug_proxy.exe` may expose it to Chrome DevTools, but it is unverified on recent iOS (it may need a developer disk image and
may not work at all from iOS 18 on). The harness protocol does not depend on it.

## Framing

- TCP, UTF-8, one JSON object per line (`\n`-terminated, no embedded newlines). Lines can be large (base64 payloads); read until `\n`.
- Three kinds of message:

```jsonc
// client -> app: a request. id is any integer or string the client chooses; it is echoed in the reply
{"id": 1, "cmd": "webview.load", "args": {"url": "https://example.com"}}

// app -> client: the reply, exactly one per request, in completion order (not request order)
{"id": 1, "ok": true, "result": {"url": "https://example.com/", "title": "Example Domain", "ms": 412}}
{"id": 2, "ok": false, "error": {"code": "timeout", "message": "navigation did not finish in 30000 ms"}}

// app -> client: an event, pushed at any time to every client
{"event": "console", "seq": 1042, "t": 1762412345.123, "data": {"level": "error", "text": "...", "pageTime": 5321.4}}
```

- A client's first line must be a JSON object (normally `hello`); a connection whose first line does not start with `{` is closed
  without a reply. This keeps web pages, which can send HTTP requests to `127.0.0.1:7790`, from driving the app.
- `seq` increases by one per event across the session; a gap means the client missed events (use `events.get` to catch up).
- `t` is Unix time in seconds (app clock). `pageTime`, where present, is the page's `performance.now()` in milliseconds.
- Binary data is base64 in a field named `base64`. Large outputs are written to `Documents` and their path returned instead.

### Errors

| Code | Meaning |
|---|---|
| `bad_request` | not JSON, no `cmd`, or arguments of the wrong type |
| `unknown_command` | no such command |
| `no_webview` | the command needs a web view and there is none |
| `webview_exists` | `webview.create` with `replace: false` when one exists |
| `navigation_failed` | the load failed; `details` has the WebKit error domain, code and description |
| `timeout` | the command's `timeoutMs` passed |
| `js_exception` | the script threw; `details` has `message`, `line`, `column`, `stack` when available |
| `not_serializable` | the script's result could not be converted to JSON |
| `bad_path` | absolute path, `..`, or outside `Documents` |
| `not_found` | file or page file does not exist |
| `too_large` | inline payload over the limit; use chunking or the saved file |
| `content_process_terminated` | the page's process died while the command ran |
| `unsupported` | not available on this iOS version or configuration |
| `internal` | anything else; `message` says what |

## Commands

Arguments are in `args`; all are optional unless marked required. Every command also accepts `timeoutMs` (default 30000).

### Session

**`hello`**: identify the client and get the app's state. Send first: a client receives events from its first line on.

| Arg | Type | Notes |
|---|---|---|
| `client` | string | a name for logs, e.g. `"claude-agent"` |
| `replayEvents` | int | when `hello` is the first line: send up to this many buffered events first, then the live stream, so the client sees one stream in `seq` order with no gap or repeat (default 0) |

Result: `{ "app": {"version", "build", "protocol": 1}, "port", "tlsPort" (null unless network access is on), "webview":
<webview.describe result or null>, "lastSeq", "sessionLog": "Logs/session-....jsonl" (null if the log could not be opened) }`

**`ping`**: result `{ "t": <app time> }`. For latency and liveness.

**`events.get`**: buffered events. Args `since` (seq, exclusive), `limit` (default 1000), `types` (array of event names, prefix match:
`"nav."` matches all navigation events). Result `{ "events": [...], "lastSeq" }`.

**`events.clear`**: empties the in-memory buffer (not the session file). Result `{}`.

### Device and app

**`device.info`**: result: `model` (e.g. `iPhone17,1`), `name`, `systemVersion`, `screen` `{width, height, scale}` in points, `safeArea`
`{top, left, bottom, right}`, `orientation`, `userAgent`, `thermalState` (`nominal|fair|serious|critical`), `lowPowerMode`, `battery`
`{level, state}`, `memory` `{physical, availableToApp, appFootprint}` in bytes, `uptime`.

`availableToApp` and `appFootprint` describe the app process only. The page runs in a separate WebKit process whose memory the app cannot
read.

**`device.setOrientation`**: args `orientation` (required: `portrait|portraitUpsideDown|landscapeLeft|landscapeRight`). Replies after the
rotation; result is the new `screen`.

**`ui.overlay`**: args `visible` (bool). Shows or hides the status overlay.

**`app.log`**: args `text`. Writes a marker into the event log as an `app.marker` event (handy to bracket experiments in the session file).

### Web view

**`webview.create`**: creates the web view (replacing any existing one unless `replace: false`).

| Arg | Type | Default | Notes |
|---|---|---|---|
| `url` | string | none | load this after creating (same as a following `webview.load`) |
| `persistent` | bool | `true` | keep website data (cache, OPFS, IndexedDB, service workers) between runs |
| `appBound` | bool | `false` | app-bound mode: needed for service workers; only hosts in `WKAppBoundDomains` load |
| `inspectable` | bool | `true` | allow Web Inspector |
| `contentMode` | string | `mobile` | `mobile` or `desktop` (the user agent and viewport WebKit presents) |
| `customUserAgent` | string | none | replaces the whole user agent |
| `applicationNameForUserAgent` | string | none | appended to the default user agent |
| `layout` | string | `safeArea` | `safeArea` or `fullscreen` |
| `trustAllCertificates` | bool | `false` | accept any TLS server certificate |
| `autoReload` | bool | `false` | reload once after the content process is killed |
| `userScripts` | array | `[]` | `[{source, injectionTime: "start"|"end", mainFrameOnly: bool}]`, injected after the bridge |
| `replace` | bool | `true` | see above |

Result: the `webview.describe` result.

**`webview.describe`**: result: `url`, `title`, `isLoading`, `estimatedProgress`, `canGoBack`, `canGoForward`, `cssSize` `{width,
height}`, `devicePixelRatio`, `options` (as created), `processAlive` (false after a termination until the next load), `lastNavigation`
`{url, finishedAt, ms}`, `terminations` (count this session).

**`webview.memory`**: memory of the page. Result:

- `webContent`: the page's WebKit process: `pid`, `physFootprint` (what iOS's per-process memory limit counts),
  `residentSize`, `lifetimeMaxPhysFootprint`, in bytes; or `error` if the system does not let the app read that process.
- `page.wasm`: the page's WebAssembly memories, tracked by the harness bridge from document start: `count`, `bytes` (total
  current size), `largest`, `shared`. For a wasm application this is most of its memory. null while the process is dead.
- `app`: the harness app's own process, as in `device.info` `memory`.

While a web view exists the app samples `webContent` every 2 s; `webview.terminated` carries the last sample as
`webContentMemory`, which usually shows how close the page was to its limit when iOS killed it.

**`webview.destroy`**: removes the web view. Result `{}`.

**`webview.load`**: navigates.

| Arg | Type | Notes |
|---|---|---|
| `url` | string, required | `http(s)://`, `about:blank`, or `documents:www/index.html` (a file under `Documents`, loaded with read access to its folder; no cross-origin isolation; prefer the static server) |
| `cachePolicy` | string | `default`, `reloadIgnoringCache`, `returnCacheElseLoad` |
| `waitFor` | object | after the load finishes, also wait for `{ "console": "<substring>" }`, `{ "message": {<subset of a page.message payload>} }` or `{ "js": "<expression that becomes truthy>", "pollMs": 250 }` |

Result: `{ url, title, ms, waited: <ms spent on waitFor> }`. Fails with `navigation_failed`, `timeout` or `content_process_terminated`.

**`webview.reload`** (args `ignoreCache`), **`webview.stop`**, **`webview.back`**, **`webview.forward`**: result as `webview.load`.

**`webview.setFrame`**: args `width`, `height` in points (omit both to fill again). Result: the new `cssSize` and `devicePixelRatio`.

**`webview.focus`**: makes the web view first responder. Result `{}`.

**`webview.clearData`**: args `types` (array of `cache`, `cookies`, `localStorage`, `indexedDB`, `serviceWorkers`, `fileSystem`, `all`).
Clears website data in the web view's data store. Result `{}`.

### JavaScript

**`js.eval`**: runs a script in the page.

| Arg | Type | Default | Notes |
|---|---|---|---|
| `script` | string, required | | with `await: true`, a function body: use `return`, may use `await` |
| `await` | bool | `true` | `false` evaluates `script` as an expression and returns its value |
| `args` | object | `{}` | with `await: true`, each key is a local variable in the script |
| `world` | string | `page` | `page` sees the page's globals; `isolated` runs in the harness's own content world |
| `frame` | string | main frame | reserved |

Result: `{ "value": <JSON>, "lossy": <bool> }`.

```jsonc
{"id": 7, "cmd": "js.eval", "args": {"script": "return { ready: !!window.Module, mem: performance.memory?.usedJSHeapSize ?? null }"}}
{"id": 8, "cmd": "js.eval", "args": {"script": "const r = await fetch(url); return r.status", "args": {"url": "/index.html"}}}
```

**`js.addUserScript`**: args as one `userScripts` entry. Applies from the next navigation. Result `{ "count" }`.

**`js.clearUserScripts`**: removes the extra user scripts (the bridge stays). Result `{}`.

### Screenshots

**`screenshot`**

| Arg | Type | Default | Notes |
|---|---|---|---|
| `method` | string | `snapshot` | `snapshot` (WKWebView snapshot, page only) or `window` (what is on screen; use when a WebGPU or WebGL canvas comes out blank) |
| `format` | string | `png` | `png` or `jpeg` |
| `quality` | number | `0.85` | JPEG only |
| `scale` | number | `1` | output pixels per point (the screen's scale gives full resolution) |
| `rect` | object | whole view | `{x, y, width, height}` in CSS pixels |
| `name` | string | timestamp | file name without extension |
| `inline` | bool | `false` | also return the image as base64 (at most 8 MB) |

Result: `{ "path": "Screenshots/<name>.png", "width", "height", "bytes", "base64"? }`.

### Documents files

Paths are relative to `Documents` (e.g. `Screenshots/a.png`).

| Command | Args | Result |
|---|---|---|
| `fs.list` | `path` (default `""`), `recursive` | `{ "entries": [{ "path", "size", "isDir", "modified" }] }` |
| `fs.read` | `path` (required), `offset` (0), `length` (max 16 MB) | `{ "base64", "offset", "length", "size", "eof" }` |
| `fs.write` | `path` (required), `base64` (required), `offset` (0), `truncate` (true when `offset` is 0) | `{ "size" }` |
| `fs.delete` | `path` (required), `recursive` | `{}` |
| `fs.mkdir` | `path` (required) | `{}` |
| `fs.stat` | `path` (required) | `{ "size", "isDir", "modified", "sha256"? }` (`sha256: true` arg to compute) |

For anything over a few MB, `idevicefs` is faster; use `fs.*` when house_arrest is unavailable or over Wi-Fi.

### Files inside the page

These read storage that only the page can reach. `source` is `auto` (default), `provider`, `opfs` or `fetch`; `auto` tries them in that
order (NativeApp.md, "Files from the page").

| Command | Args | Result |
|---|---|---|
| `page.listFiles` | `path` (default `/`), `source` | `{ "source", "entries": [{ "name", "size", "isDir" }] }` |
| `page.readFile` | `path` (required), `source`, `maxBytes` (8 MB) | `{ "source", "size", "base64" }`; `too_large` past `maxBytes` |
| `page.pullFile` | `path` (required), `source`, `dest` (default `PageFiles/<basename>`) | `{ "source", "path": "<dest>", "size" }` after the whole file is written |

`provider` is the page's own `window.__harnessFiles` (`list(path)`, `read(path)`). A page that keeps files in the wasm heap (Unreal's
WasmFS, which keeps `Saved/` in memory on iOS) must provide it for those files to be reachable; without it only OPFS and fetchable URLs
are.

### Input

Coordinates are page CSS pixels from the top left of the viewport. Events are synthetic (`isTrusted` false).

| Command | Args |
|---|---|
| `input.tap` | `x`, `y` (required), `holdMs` (50) |
| `input.swipe` | `fromX`, `fromY`, `toX`, `toY` (required), `durationMs` (300), `steps` (20) |
| `input.key` | `key` (required, a `KeyboardEvent.key` such as `"w"` or `"Escape"`), `code`, `down` / `up` (both by default), `holdMs` |
| `input.text` | `text` (required): `keydown`/`keypress`/`input`/`keyup` per character into the focused element |

Each dispatches pointer and touch events (or key events) to the element under the point and replies when done: `{ "target": "<tag#id.class>" }`.

### Static server

| Command | Args | Result |
|---|---|---|
| `static.status` | | `{ "enabled", "port", "root", "requests" }` |
| `static.start` | `port` (8080), `root` (`www`) | `{ "port", "url": "http://localhost:8080/" }` |
| `static.stop` | | `{}` |

## Events

| Event | Data |
|---|---|
| `app.state` | `state`: `active`, `inactive`, `background` |
| `app.memoryWarning` | `memory` (as in `device.info`) |
| `app.marker` | `text` (from `app.log`) |
| `device.thermal` | `thermalState` |
| `client.connected` / `client.disconnected` | `client`, `count` |
| `webview.created` / `webview.destroyed` | `options` |
| `webview.resized` | `cssSize`, `devicePixelRatio` |
| `webview.terminated` | `url`, `secondsSinceLoad`, `lastConsole` (last 50 entries), `memory` (the app's), `webContentMemory` (the page's process, last 2 s sample) |
| `nav.started` / `nav.committed` / `nav.finished` | `url`, `ms` (since started) for `finished` |
| `nav.failed` | `url`, `domain`, `code`, `description`, `provisional` (failed before commit) |
| `console` | `level` (`log`, `info`, `warn`, `error`, `debug`), `text`, `stack`?, `pageTime`, `frame` (`main` or URL) |
| `console.dropped` | `count` (entries dropped because the page logged faster than the bridge forwards) |
| `page.error` | `message`, `source`, `line`, `column`, `stack`, `pageTime` |
| `page.rejection` | `reason`, `stack`, `pageTime` |
| `page.message` | `payload` (whatever the page passed to `harness.post`), `pageTime` |
| `page.file.progress` | `path`, `bytes`, `total` |
| `download.started` / `download.progress` | `url`, `suggestedName`, `path`, `bytes`, `total` |
| `download.finished` / `download.failed` | `path`, `bytes` / `error` |
| `static.request` | `path`, `range`, `status`, `bytes`, `ms` |

Everything is also in `Documents/Logs/session-<start>.jsonl` (one event per line), which survives the app being killed.

## Workflows

### Run a staged Unreal build from the device

```
idevicefs -b com.epicgames.IOSWebTestHarness rm -r /Documents/www
idevicefs -b com.epicgames.IOSWebTestHarness push -p E:/Proj/Saved/StagedBuilds/Wasm/ /Documents/www/
iproxy 7790 7790 &
```

```jsonc
{"id":1,"cmd":"hello","args":{"client":"agent"}}
{"id":2,"cmd":"static.start","args":{}}
{"id":3,"cmd":"webview.create","args":{"persistent":false}}
{"id":4,"cmd":"webview.load","args":{"url":"http://localhost:8080/index.html?debug=1","timeoutMs":180000,
  "waitFor":{"console":"UE_RUN BOOT ready"}}}
{"id":5,"cmd":"screenshot","args":{"method":"window","name":"ready"}}
```

Unreal's page prints `UE_RUN BOOT <stage>` lines through boot (`runtime_ready`, `engine_init`, `map_loaded`, `first_frame`, `ready`) and
`HARNESS ABORT ...` or `UE_RUN ERROR ...` when it fails. Watch `console` events for both.

### Or from a dev server on the LAN

`webview.load` of `https://<pc-ip>:8800/` works the same. The device must trust the server's certificate (or create the web view with
`trustAllCertificates: true`), and the app must have been granted Local Network access once.

### Detect and diagnose an out-of-memory kill

1. Subscribe by reading events; a kill produces `webview.terminated` (and `js.eval` and other pending commands fail with
   `content_process_terminated`).
2. The event's `lastConsole` and `secondsSinceLoad` show how far the page got. `idevicesyslog` around that time shows the jetsam entry
   for `com.apple.WebKit.WebContent`.
3. `webview.reload` or a new `webview.load` to try again; `webview.describe` counts `terminations`.

### Measure something in the page

```jsonc
{"id":10,"cmd":"js.eval","args":{"script":"const t0=performance.now(); await new Promise(r=>setTimeout(r,5000)); return performance.now()-t0"}}
```

For values the page computes over time, have the page call `harness.post({...})` and watch `page.message`, or poll with `js.eval`.

### Copy a file the game saved

```jsonc
{"id":11,"cmd":"page.listFiles","args":{"path":"/","source":"opfs"}}
{"id":12,"cmd":"page.pullFile","args":{"path":"/QAGame/Saved/Logs/QAGame.log"}}
```

then `idevicefs ... pull /Documents/PageFiles/QAGame.log`.

### Capture a log the page offers as a download

Tap the page's download button (`input.tap`) or trigger it with `js.eval`; wait for `download.finished`; pull the file from
`Documents/Downloads/`.

## Minimal client (Python)

```python
import json, socket, itertools

class Harness:
    def __init__(self, host="127.0.0.1", port=7790):
        self.sock = socket.create_connection((host, port))
        self.file = self.sock.makefile("rwb")
        self.ids = itertools.count(1)
        self.events = []

    def call(self, cmd, **args):
        rid = next(self.ids)
        self.file.write((json.dumps({"id": rid, "cmd": cmd, "args": args}) + "\n").encode())
        self.file.flush()
        while True:
            msg = json.loads(self.file.readline())
            if "event" in msg:
                self.events.append(msg)
            elif msg.get("id") == rid:
                if not msg["ok"]:
                    raise RuntimeError(msg["error"])
                return msg["result"]

h = Harness()
print(h.call("hello", client="agent"))
h.call("webview.create", url="https://example.com")
print(h.call("js.eval", script="return document.title"))
print(h.call("screenshot", method="window", name="example"))
```

## Versioning

`hello` returns `app.protocol` (this document is version 1). New commands and fields may be added without a version change; clients must
ignore unknown fields and events. A change that alters existing behaviour increments the version.
