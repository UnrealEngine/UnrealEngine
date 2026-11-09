# IOSWebTestHarness app

The native iOS app specified in [../NativeApp.md](../NativeApp.md), serving the protocol in [../Protocol.md](../Protocol.md).
Swift, UIKit + WebKit + Network.framework, no third-party dependencies. The Xcode project uses file-system-synchronized
groups, so new source files in `IOSWebTestHarness/` are picked up without editing the project.

```
App/
  IOSWebTestHarness.xcodeproj
  IOSWebTestHarness/
    App/        AppDelegate, SceneDelegate, Harness (startup), Info.plist
    Core/       JSON + Args, Reply + HarnessError, Paths (Documents rules), Config (harness.json)
    Server/     HarnessServer (NWListener), Connection (line framing), Router (dispatch, timeouts), Commands
    Web/        WebHost (the WKWebView, navigation, bridge messages, termination), WebViewConfig, WebViewController, Downloads
    Features/   Screenshot, Files (fs.*), PageFiles (page.*), DeviceInfo, StaticServer, Input
    Log/        EventLog (ring buffer + session JSONL)
    Resources/  Bridge.js
Tools/
  harness.py      Python client library and CLI
  acceptance.py   runs the NativeApp.md acceptance checklist
```

## Prebuilt IPA

`../Bin/IOSWebTestHarness.ipa` is a Release build, development-signed with the Epic Games International S.a.r.l. team's
wildcard profile, so it installs only on devices registered with that team:

```
xcrun devicectl device install app --device <udid> ../Bin/IOSWebTestHarness.ipa
#   or: ideviceinstaller -i ../Bin/IOSWebTestHarness.ipa
```

Rebuild it after changing the source:

```
xcodebuild -project IOSWebTestHarness.xcodeproj -scheme IOSWebTestHarness -configuration Release \
  -destination 'generic/platform=iOS' -derivedDataPath /tmp/iwth-rel -allowProvisioningUpdates build
mkdir -p /tmp/ipa/Payload && cp -R /tmp/iwth-rel/Build/Products/Release-iphoneos/IOSWebTestHarness.app /tmp/ipa/Payload/
(cd /tmp/ipa && zip -qry IOSWebTestHarness.ipa Payload) && cp /tmp/ipa/IOSWebTestHarness.ipa ../Bin/
```

## Build and install

Requires Xcode 16 or later (built and tested with Xcode 26.3). The deployment target is iOS 17.0.

**Device.** The project signs with Epic Games International S.a.r.l. (`96DBZ92D3Y`) automatically; its wildcard
"iOS Team Provisioning Profile: *" covers the bundle ID. Run from Xcode, or from the command line:

```
xcodebuild -project IOSWebTestHarness.xcodeproj -scheme IOSWebTestHarness -configuration Release \
  -destination 'id=<udid>' -derivedDataPath build -allowProvisioningUpdates build
xcrun devicectl device install app --device <udid> build/Build/Products/Release-iphoneos/IOSWebTestHarness.app
#   or: ideviceinstaller -i build/Build/Products/Release-iphoneos/IOSWebTestHarness.app
```

To use another bundle identifier, add `PRODUCT_BUNDLE_IDENTIFIER=...` and pass the same value to `idevicefs -b`.

On first launch a person must accept the Local Network prompt once (only needed for LAN dev servers), and the device must
be trusted by the computer. Then connect over USB. `--usb` makes the tools talk to usbmuxd directly (a Unix socket on
Mac/Linux, `127.0.0.1:27015` on Windows), with no iproxy:

```
python3 ../Tools/harness.py --usb hello
python3 ../Tools/acceptance.py --usb --kill memory --idevicefs ../../ThirdPartyNotUE/libimobiledevice/Mac/idevicefs
```

`iproxy` works too (`iproxy 7790 7790 &`, then connect to `127.0.0.1:7790`), as long as it has the partial-send fix in
`libusbmuxd/tools/iproxy.c` (`send_all`). Without it, iproxy drops the rest of a buffer whenever the device accepts only
part of a write (it logs `only sent 82076 from 114324 bytes`), so requests over about 32 KB arrive corrupted and get no
reply. Both `Mac/iproxy` and `x64/iproxy.exe` (and `itcpconnect`) in `ThirdPartyNotUE/libimobiledevice` have the fix:
sync that folder.

**Simulator.** The simulator shares the Mac's network, so port 7790 can be reached directly with no `iproxy`:

```
xcodebuild -project IOSWebTestHarness.xcodeproj -scheme IOSWebTestHarness -sdk iphonesimulator -derivedDataPath build build
xcrun simctl install booted build/Build/Products/Debug-iphonesimulator/IOSWebTestHarness.app
xcrun simctl launch booted com.epicgames.IOSWebTestHarness
python3 ../Tools/acceptance.py --kill simulator
```

## Status

All 12 acceptance items pass on an iPhone 15 Pro running iOS 26.2.1, over USB (`--usb`), with `idevicefs` pulls and a
real jetsam kill. They also pass on the iOS 26.4 simulator (iPhone 17 Pro), where item 9 kills the WebContent process
from the Mac. A QAGame Wasm/WebGPU build loaded from a LAN dev server (`trustAllCertificates: true`) booted to
`UE_RUN BOOT ready` in about 31 s on the iPhone, and `screenshot` with `method: "window"` captures the WebGPU canvas.

## Where the app differs from or adds to the spec

- **`WKAppBoundDomains` is not in Info.plist.** With that key present, WebKit refuses navigations to non-app-bound hosts in
  any web view that uses user scripts or message handlers (the bridge), including web views created with
  `appBound: false`. Loading `https://example.com` failed with "Attempted to navigate away from an app-bound domain or
  navigate after using restricted APIs". Without the key, every host works, and `appBound: true` still enables service
  workers (verified on `localhost` and `https://example.com` in the simulator, and on `localhost` on an iPhone with
  iOS 26.2.1).
- **OPFS needs `persistent: true`.** In a non-persistent data store WebKit fails every OPFS call with `UnknownError`.
  `page.*` with `source: opfs` reports this with a hint.
- The static server is on by default (`localhost:8080`, root `www`) unless `harness.json` disables it.
- Network access (`bind: "any"` with a `token` of at least 16 characters) is a separate TLS 1.2 listener on `tlsPort` (7791)
  using a pre-shared key derived from the token with PBKDF2, so the token never crosses the network and all traffic is encrypted (Protocol.md, "Over the
  network"). The plain command port 7790 accepts loopback only. `harness.py --host <ip> --token <token>` connects this way;
  it needs Python 3.13 or later.
- `screenshot` with `inline: true` over 8 MB still succeeds. It leaves out `base64` and adds `inlineError`.
- `js.eval` with `await: false` returns `null` with `lossy: true` for values WebKit cannot convert (`undefined`,
  functions, DOM nodes). With `await: true` such values give `not_serializable`.
- `alert` is dismissed, `confirm` answers true and `prompt` answers its default text. Each emits a `page.dialog` event.
  `target=_blank` and `window.open` load in the single web view.
- `userScripts[].mainFrameOnly` defaults to true.
- A connection whose first line is an HTTP request line is closed without running anything, so a web page (including
  one in the harness's own web view) cannot drive the command port with a `fetch` POST. Events are sent to a client only
  after its first line, which should be `hello`, as Protocol.md says.
- Arguments are type-checked strictly: booleans must be JSON `true`/`false`, integers must be whole numbers, `base64`
  must be valid base64, and paths may not pass through symbolic links. `timeoutMs` is capped at 24 hours.
- `screenshot` clips `rect` to the view and refuses output over 16384 pixels per side or 64 megapixels. Unnamed
  screenshots get a counter suffix, and the result has `complete` (false if UIKit could not draw the whole window).
- The screen never dims or locks while the app is in the foreground (re-asserted on every activation, since iOS resets
  it in the background); `device.info` reports `keepAwake`. In the background, or with the screen locked by hand, iOS
  suspends the app as for any other, and its sockets stop working: connected clients are dropped, and the listening
  sockets, though they still look open, accept nothing. So each time the app returns to the foreground it replaces the
  command and static server listeners and emits `server.reopened`; clients reconnect then.
- Audio plays with no tap (media and Web Audio need no user gesture) and regardless of the Ring/Silent switch: the
  app's audio session uses the `playback` category. `device.info` reports `audio` (category, output volume).
- `webview.memory` reports the page's memory: the WebKit content process footprint (read with `proc_pid_rusage` on the
  process id from WebKit SPI; on a device iOS may refuse, and the result then says so) and the page's WebAssembly memories
  (tracked by the bridge). `webview.terminated` includes the last footprint sample. `webview.describe` has `processId`.
- Extra commands: `commands.list`, `webview.memory`. Extra events: `app.launched`, `app.warning`, `app.autoload`, `client.hello`, `server.reopened`,
  `page.dialog`, `server.error`, `static.error`, `device.lowPowerMode`. Some results carry extra fields (for example
  `device.info` has `isSimulator`, `idiom`, `app`, `appUptime`). Clients should ignore unknown fields, as Protocol.md
  says.
