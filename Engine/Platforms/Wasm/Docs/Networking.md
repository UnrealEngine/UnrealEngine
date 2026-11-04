# Networking on Wasm

- **HTTP:** off by default (`bUseNullHttp=true` in `BaseWasmEngine.ini`): the null HTTP module answers every request with a
  failure, so engine code that probes HTTP does not stall. An HTTP module over `fetch` is planned (WEB-25); until then a game
  that needs a backend calls JavaScript from the page (the page hooks in [PageContract.md](PageContract.md)).
- **Sockets, UDP, multiplayer:** browsers have no raw sockets. The web build's socket layer sends each UDP datagram as a
  WebSocket message to a small relay, `Build/Tools/web/ws_relay.py`, which forwards it as real UDP to the server, so the
  engine's UDP net driver, sessions and travel work unchanged against an ordinary listen or dedicated server (setup:
  [GettingStarted.md](GettingStarted.md), multiplayer). There is no TCP and no listening socket. Online subsystems, Steam
  and EOS sockets do not run.
- **Voice:** libOpus ships prebuilt for wasm32 and wasm64 (`Build/ThirdParty/libOpus`, linked by
  `libOpus_Wasm.Build.cs`), so Voice (through OnlineSubsystemUtils) no longer misses `opus_*` at link. Voice chat needs an
  online subsystem, which the browser does not have (above). The Opus audio decoder is on: a wave set to
  Opus compression cooks as OPUS and plays.
- **Cross-origin rules:** the page is cross-origin isolated (COEP `require-corp`), so every file it loads from another origin
  (a CDN, an analytics script, an image) must send `Cross-Origin-Resource-Policy: cross-origin` or CORS headers, or it is
  blocked. Fetches to another origin need CORS. Embedding the game in another site needs that site isolated too and the
  iframe's `allow="cross-origin-isolated"`.
- **The page's own server traffic:** the engine reads containers with Range requests and the service worker caches whole
  files; both need the host rules in [Deploy.md](Deploy.md).
