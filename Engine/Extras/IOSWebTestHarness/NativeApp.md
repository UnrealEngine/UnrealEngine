# IOSWebTestHarness: native iOS app specification

This document is the brief for building the app. Hand it to an agent on a Mac with Xcode. The wire protocol the app serves is in
[Protocol.md](Protocol.md); implement it exactly as written there. This document covers what the app is, how it is built, and how each
command must behave on the device.

## Purpose

An agent on a PC or Mac must be able to run a web page (Unreal Engine's Wasm/WebGPU build in particular) on a real iPhone or iPad and debug
it with no person tapping the screen: load a URL, run JavaScript in the page, read the console, take screenshots, notice when iOS kills the
page, and copy files off the device.

The app is a single full-screen `WKWebView` plus a TCP command server. The PC reaches the server over USB with `iproxy` (libimobiledevice's
usbmuxd port forwarder) and reads and writes the app's `Documents` directory with `idevicefs`. Both tools are in
`Engine/Extras/ThirdPartyNotUE/libimobiledevice/` (`Mac/` and `x64/`).

Why a WKWebView: its pages run in the same WebKit content process as Safari's, with the same JavaScript, WebAssembly and WebGPU engine, so
what works or fails here works or fails in Safari. Unlike Safari, the host app can see the page's console, learn when its content process
is killed, and drive it from code.

## Platform and project

| Item | Value |
|---|---|
| Language | Swift 5.9+ (no third-party dependencies) |
| UI | UIKit, one `UIViewController` hosting the web view; no storyboard needed beyond the launch screen |
| Deployment target | iOS 17.0. Detect newer APIs at run time (`#available`); WebGPU needs iOS 26 |
| Devices | iPhone and iPad, all orientations |
| Bundle identifier | `com.epicgames.IOSWebTestHarness` (configurable; `idevicefs -b` and the docs use it) |
| Signing | Development signing with the team's account; the app is installed with Xcode or `ideviceinstaller`, never shipped |
| Frameworks | `WebKit`, `Network`, `UIKit`, `os`, `UniformTypeIdentifiers` |

Project layout (suggested):

```
IOSWebTestHarness/
  App/            AppDelegate.swift, SceneDelegate.swift, Info.plist
  Server/         HarnessServer.swift (NWListener), Connection.swift (line framing), Router.swift (command dispatch)
  Web/            WebViewController.swift, WebViewConfig.swift, Bridge.swift (+ Bridge.js), NavigationDelegate.swift, Downloads.swift
  Features/       Screenshot.swift, Files.swift, PageFiles.swift, DeviceInfo.swift, StaticServer.swift, Input.swift
  Log/            EventLog.swift (ring buffer + JSONL file)
  Resources/      Bridge.js
```

## Info.plist

| Key | Value | Why |
|---|---|---|
| `UIFileSharingEnabled` | `YES` | exposes `Documents` to `idevicefs` (house_arrest `VendDocuments`) and Finder |
| `LSSupportsOpeningDocumentsInPlace` | `YES` | with the key above, lets `idevicefs -f` and the Files app see `Documents` |
| `NSAppTransportSecurity` / `NSAllowsArbitraryLoads` | `YES` | test servers use plain HTTP or private certificates |
| `NSAllowsLocalNetworking` (inside ATS) | `YES` | the page loads from LAN dev servers (e.g. `https://192.168.x.y:8800/`) |
| `NSLocalNetworkUsageDescription` | "Loads test pages from your development machine." | iOS asks before LAN access; the agent cannot answer the prompt, so a person accepts it once on first launch |
| `WKAppBoundDomains` | `["localhost"]` plus up to 9 dev hosts | a WKWebView only runs **service workers** for app-bound domains; used only when the web view is created with `appBound: true` |
| `UIRequiresFullScreen` | `YES` | no Split View or Slide Over resizing the page under test |
| `UIStatusBarHidden` | `YES` | full-screen page |
| `UISupportedInterfaceOrientations(~ipad)` | all | the protocol can request an orientation |
| `UIBackgroundModes` | none | the app is only expected to work in the foreground |

## Lifecycle

1. **Launch**: read `Documents/harness.json` if present (schema below), create `Documents/Logs/`, `Documents/Screenshots/`,
   `Documents/Downloads/`, `Documents/PageFiles/`, `Documents/www/`. Start the command server. Set
   `UIApplication.shared.isIdleTimerDisabled = true` so the screen does not lock during a run.
2. **No web view yet**: show a status screen with the app version, the command port, the number of connected clients, the device's IP
   addresses, and the last 20 log lines. It must be readable at a glance by a person helping out.
3. **`autoload`** in `harness.json`: create the web view with its options and load its URL without waiting for a client, so a run can start
   from the config file alone.
4. **Foreground/background**: emit `app.state` events. When the app goes to the background iOS suspends it and the content process with
   it; that is expected, not an error.
5. **Content process killed**: see "Web content process termination". The app itself must keep running and keep serving.

`Documents/harness.json` (every field optional):

```json
{
  "port": 7790,
  "bind": "loopback",
  "token": "",
  "tlsPort": 7791,
  "staticServer": { "enabled": true, "port": 8080, "root": "www" },
  "autoload": { "url": "http://localhost:8080/index.html", "webview": { "inspectable": true } },
  "eventLogLimit": 20000
}
```

## Command server

- `Network.framework` `NWListener` on TCP, port 7790 by default (`harness.json` `port`).
- The command port accepts only connections arriving on the loopback interface, which is where usbmuxd delivers `iproxy`
  connections. `bind: "any"` (with a `token` of at least 16 characters) adds a second listener on `tlsPort` (default `port + 1`) for network clients:
  TLS 1.2 with a pre-shared key derived from the token (Protocol.md, "Over the network"). The token never crosses the network.
- Any number of clients at once. Every client receives every event. Commands from different clients run in arrival order.
- Framing, message shapes, every command and event: Protocol.md. Unknown commands get an `unknown_command` error, never a disconnect.
- All WebKit and UIKit work runs on the main thread. Network I/O runs on a serial background queue. A command that waits (navigation,
  `js.eval` with `await`, screenshots) must not block the main thread: complete its reply asynchronously.
- Each command has a timeout (its `timeoutMs` argument, or 30 s). On timeout reply with a `timeout` error; late results are dropped.
- A malformed line (not JSON, or no `cmd`) gets an error reply with `id` null and the connection stays open. The exception is
  a client's first line: if it does not start with `{` (an HTTP request from a web page, say), the connection is closed.

## The web view

### Creation (`webview.create`)

Build a fresh `WKWebViewConfiguration` from the command's options (Protocol.md lists them and their defaults). Requirements:

- `websiteDataStore`: `.default()` for `persistent: true` (keeps caches, OPFS, IndexedDB, service workers between runs), otherwise
  `.nonPersistent()`.
- `mediaTypesRequiringUserActionForPlayback = []` and `allowsInlineMediaPlayback = true`, so audio (WebAudio, `<audio>`) can start with no
  tap. Required for unattended audio testing.
- `limitsNavigationsToAppBoundDomains = appBound`. Service workers only work when this is true and the host is in `WKAppBoundDomains`.
- `preferences.isElementFullscreenEnabled = true`. `defaultWebpagePreferences.preferredContentMode` from `contentMode`
  (`mobile`/`desktop`).
- `isInspectable = inspectable` (iOS 16.4+), so Safari's Web Inspector on a Mac can attach (`ios_webkit_debug_proxy` on Windows may
  too, but it is unverified on recent iOS; nothing in the harness depends on it).
- `customUserAgent` / `applicationNameForUserAgent` when given.
- Add the bridge user script (below) at document start in all frames, then any extra user scripts from the command.
- Register the message handler `harness` with `WKScriptMessageHandlerWithReply` in the page content world.
- The view fills the safe area by default; `layout: "fullscreen"` covers the whole screen (`contentInsetAdjustmentBehavior = .never`).
- Only one web view at a time. `webview.create` when one exists replaces it (destroy, then create) unless `replace: false`, which returns
  `webview_exists`.

### Navigation

- `WKNavigationDelegate` emits `nav.started`, `nav.committed`, `nav.finished`, `nav.failed` events with the URL and, for failures, the
  `NSError` domain, code and description.
- `webview.load` replies when the navigation finishes or fails, or at `timeoutMs`. With `waitFor` (a console substring or a JavaScript
  expression) it also waits for that condition after the load; this is how the agent waits for "the game is ready", which happens long
  after `didFinish`.
- TLS: `didReceive challenge` uses default handling unless `trustAllCertificates: true` was given at creation, in which case it accepts the
  server trust for any host. Dev servers here use a private CA that may or may not be installed on the device.
- `decidePolicyFor navigationResponse`: a response the web view cannot show, or one with `Content-Disposition: attachment`, becomes a
  download.

### The bridge (Bridge.js)

A script injected at document start in every frame. It must not change page behaviour beyond what is listed:

- Wraps `console.log/info/warn/error/debug` to forward each call (level, the arguments stringified, up to 16 KB per entry, with a stack for
  errors) to the native side, then calls the original.
- `window.addEventListener('error')` and `'unhandledrejection'` forward message, source, line, column and stack.
- Defines `window.harness = { post(obj), version }`. `post` sends any JSON-serialisable value to the app, which emits it as a
  `page.message` event. Pages can use this for structured markers ("ready", benchmark results).
- Implements the page-side half of `page.readFile` and `page.listFiles` (see "Files from the page").
- Batches messages: at most one `postMessage` per animation frame or per 50 ms, whichever comes first, so a page logging thousands of
  lines a second does not stall. Overflow beyond 2,000 queued entries is dropped and counted in a `console.dropped` event.
- Messages carry a monotonic sequence number and `performance.now()` so ordering and timing survive batching.

### JavaScript execution (`js.eval`)

- `await: false`: `evaluateJavaScript(_:in:in:)`.
- `await: true` (default): `callAsyncJavaScript(_:arguments:in:in:)`, so the script can `await` and `return` a value.
- The result must be JSON. Convert the WebKit result (`NSNumber`, `NSString`, `NSArray`, `NSDictionary`, `NSNull`, `NSDate`) to JSON; for
  anything else return its description and `"lossy": true`. JavaScript exceptions become an `js_exception` error carrying the
  `WKJavaScriptExceptionMessage`, line and column from the `NSError` user info.
- `world: "page"` (default) runs in the page's world, so it sees the page's globals. `world: "isolated"` runs in a dedicated
  `WKContentWorld` named `harness`.

### Downloads

Use `WKDownload` (iOS 14.5+). Every download goes to `Documents/Downloads/<suggested filename>` (a numeric suffix when the name exists) and
emits `download.started`, `download.progress` (at most every 500 ms) and `download.finished` or `download.failed`. This captures files the
page offers with `<a download>` or blob URLs, such as Unreal's "download log" button.

### Web content process termination

`webViewWebContentProcessDidTerminate(_:)` emits `webview.terminated` with: the time, the URL, the seconds since the last navigation
finished, the last 50 console entries, and the app's memory figures (`DeviceInfo`). On iOS this is almost always the memory limit
(jetsam). Then:

- `autoReload: false` (default): leave the web view as it is (blank). The agent decides what to do.
- `autoReload: true`: reload once; a second termination within 60 s does not reload again.

Also forward `UIApplication.didReceiveMemoryWarningNotification` as `app.memoryWarning`. Note that this only reflects the app's own process;
the web content process has its own budget, which the app cannot read.

## Screenshots (`screenshot`)

Implement both methods; the caller picks one, default `snapshot`:

- `snapshot`: `WKWebView.takeSnapshot(with:)`. Fast, page only. May miss WebGPU or WebGL canvas content on some iOS versions.
- `window`: `UIGraphicsImageRenderer` over the key window with `drawHierarchy(in:afterScreenUpdates: true)`. Captures what is on screen,
  including GPU canvases, and the status overlay if shown.

Output PNG (default) or JPEG (`quality` 0-1), optionally scaled (`scale`, relative to the screen's points) and cropped (`rect`, page CSS
pixels). Always save to `Documents/Screenshots/<name or timestamp>.<ext>`; also return the bytes inline as base64 when `inline: true` and
the encoded size is at most 8 MB.

## Files

### Documents (`fs.*` commands)

The app's `Documents` directory is the shared area between the agent and the app. `idevicefs` reaches it over USB, but the protocol also
provides `fs.list`, `fs.read`, `fs.write`, `fs.delete`, `fs.mkdir` so an agent can work without house_arrest (for example over Wi-Fi). All
paths are relative to `Documents`; reject absolute paths and `..` with `bad_path`. `fs.read` and `fs.write` move at most 16 MB per call,
base64-encoded, with an `offset` for chunking.

### Files from the page (`page.readFile`, `page.listFiles`, `page.pullFile`)

Pages keep files where native code cannot reach them: OPFS, IndexedDB, or (for Unreal) the WasmFS file system inside the wasm heap. The
bridge reads them from inside the page and streams them to the app, which writes them under `Documents/PageFiles/`.

Sources, tried in this order when `source` is `auto`:

1. `provider`: the page's own hook `window.__harnessFiles` if it exists, an object with
   `list(path) -> Promise<[{name, size, isDir}]>` and `read(path) -> Promise<Uint8Array|ArrayBuffer|Blob>`. A page that knows its storage
   (Unreal can expose WasmFS here) provides this.
2. `opfs`: `navigator.storage.getDirectory()` and the path's handles.
3. `fetch`: a `fetch()` of the path as a URL relative to the page, which goes through the page's service worker and HTTP cache.

Transfer: the bridge reads the file and sends it in 1 MB base64 chunks through the `harness` handler; the app appends them to a temporary
file and renames it when the last chunk arrives. Progress is emitted as `page.file.progress`. A transfer is cancelled if the page navigates
or its process dies.

## Static server (optional, recommended)

A minimal HTTP/1.1 server (`NWListener`, GET and HEAD, `Range` support) on `127.0.0.1:8080` serving `Documents/www/`. Every response carries
`Cross-Origin-Opener-Policy: same-origin`, `Cross-Origin-Embedder-Policy: require-corp` and `Cross-Origin-Resource-Policy: same-origin`, so
pages get `SharedArrayBuffer` and wasm threads. Serve a `<file>.br` with `Content-Encoding: br` when it exists and the request accepts it.
`localhost` is a secure context, so no TLS is needed.

This lets an agent push a whole staged build with `idevicefs push` and run it with no network at all. Log each request as a
`static.request` event (path, range, status, bytes, milliseconds).

## Device information (`device.info`)

Model identifier (`utsname`), marketing name if known, iOS version, screen size and scale, safe-area insets, orientation, WebKit user agent
(from a throwaway `WKWebView`), app version and build, thermal state, Low Power Mode, battery level and state, `os_proc_available_memory()`,
the app's `phys_footprint` (from `task_vm_info`), physical memory, and the uptime. Emit `device.thermal` when the thermal state changes.

## Input (`input.*`)

There is no public API to synthesise real touches. Provide:

- `input.tap`, `input.swipe`, `input.key`: synthetic DOM events dispatched by the bridge (`pointerdown/move/up`, `touchstart/move/end`,
  `keydown/keyup`) at page CSS coordinates. They are not trusted events (`isTrusted` is false). Most game input handlers accept them.
- `webview.focus`: make the web view first responder so keyboard events reach it.
- Audio does not need a gesture with the media configuration above. Some page APIs (fullscreen, pointer lock) still require a trusted
  gesture and cannot be driven unattended.

## Orientation and layout

`device.setOrientation` uses `UIWindowScene.requestGeometryUpdate` (iOS 16+) and replies when the size change is done. `webview.setFrame`
resizes the web view inside the window (for testing small viewports). Emit `webview.resized` with the new CSS size and device pixel ratio.

## Event log

- Every event goes into an in-memory ring buffer (`eventLogLimit`, default 20,000) and is appended to `Documents/Logs/session-<UTC start
  time>.jsonl`, one JSON object per line, flushed at least once a second and immediately for `webview.terminated` and errors.
- The file is the post-mortem record: if the app itself is killed, the agent pulls the newest session file with `idevicefs`.
- Keep at most 20 session files; delete the oldest at launch.

## Status overlay

A small translucent label in a corner, off by default (`ui.overlay`), showing the command port, connected clients, the web view's state and
the last console line. Useful when a person is watching; it appears in `window` screenshots, so keep it off for image comparisons.

## Out of scope

- App Store or TestFlight distribution, background execution, push notifications.
- Any UI beyond the status screen and overlay.
- Network interception or proxying. The page's own network activity is visible through its console, the static server's log, or Web
  Inspector.

## Acceptance checklist

The agent building the app should verify each item on a device, with `iproxy 7790 7790` running on the Mac:

1. `hello` and `device.info` answer over `iproxy`; the status screen shows the client.
2. `webview.create` then `webview.load` of `https://example.com` reply with `nav.finished`; `webview.describe` shows the URL and title.
3. `js.eval` of `return 6*7` returns 42; `js.eval` of `throw new Error('x')` returns a `js_exception` error with the message.
4. A page calling `console.error('hi')` produces a `console` event with level `error`; `harness.post({a:1})` produces a `page.message`.
5. `screenshot` with each method saves a PNG under `Documents/Screenshots/` and `idevicefs -b <bundle> pull` retrieves it.
6. `fs.write` then `fs.read` round-trips a 20 MB file in chunks.
7. A page that writes an OPFS file can have it copied with `page.pullFile`; the file in `Documents/PageFiles/` matches byte for byte.
8. A page with `<a download href="blob:...">` clicked by `input.tap` produces `download.finished` and the file in `Documents/Downloads/`.
9. A page that allocates memory until it is killed (`let a=[];setInterval(()=>a.push(new Uint8Array(64<<20).fill(1)),100)`) produces
   `webview.terminated`; the app keeps serving, and `webview.reload` brings the page back.
10. With the static server on and a folder pushed to `Documents/www/`, a page there reports `crossOriginIsolated === true` and can create a
    `SharedArrayBuffer`.
11. `webview.create` with `appBound: true` on `http://localhost:8080/` can register a service worker.
12. The session JSONL file contains every event from the steps above.
