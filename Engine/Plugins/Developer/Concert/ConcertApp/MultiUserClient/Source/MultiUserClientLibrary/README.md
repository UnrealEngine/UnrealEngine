---
name: MultiUserClientLibrary
purpose: 'Blueprint / scripting wrapper for Multi-User: session lifecycle delegates, presence queries, and a typed custom-event send/receive path.'
status: production
status_remark: 'plugin ships `IsBetaVersion=true`'
---

## Usage Notes

- Only Blueprint-safe module in the Multi-User plugin. Ships as `Runtime` type so it links into packaged games, but almost all functionality is gated on `WITH_CONCERT` — in shipping builds without Concert the API is stubbed and calls are no-ops. Do not rely on runtime behavior of these functions outside the editor.
- Public entry points are `UMultiUserSubsystem` (editor engine subsystem exposing session-change delegates) and `UMultiUserClientStatics` (static Blueprint library). Do not expose `IConcertSyncClient` or any Concert C++ type through Blueprint from this module.
- `K2_SendCustomEvent` / `K2_ExtractEventData` use `CustomThunk`; they must serialize arbitrary USTRUCTs at runtime via Blueprint reflection. Any new custom-thunk function needs its `execFoo` written by hand — Blueprint's default generator cannot infer the struct type.

## Dependencies

- Editor / Concert-enabled targets: depends on `MultiUserClient` (private) and the Concert sync stack.
- Runtime / Concert-disabled targets: depends on `ConcertReplicationScripting` and stubbed Concert headers only. No editor modules on either path.
- Must not link editor modules from public headers — this module is compiled into packaged builds and any editor include in `Public/` breaks the runtime target.

## Adding new code

- Blueprint-callable function? `UMultiUserClientStatics` (add as a static). Prefer growing the library over adding a second UObject.
- New event / delegate observers should care about? `UMultiUserSubsystem` — hang the delegate off the subsystem, not off a new UObject singleton.
- Struct that Blueprint needs to see? `USTRUCT(BlueprintType)` in `Public/`.
- Anything that requires a real `IConcertSyncClient` handle? Route through `MultiUserClient` privately; never expose the sync client itself.

## Deviations

- `WITH_CONCERT` is inverted in this module's `.Build.cs` compared to most: it is *defined* everywhere the API is real and *undefined* in shipping-without-Concert builds. Callers rely on this being a hard compile-out — do not add runtime `if (!WITH_CONCERT)` branches that ship code paths in Concert-disabled builds.

## See also

- `../MultiUserClient/README.md` — the C++ replication and session client this module wraps.
- `../../../ConcertScripting/ConcertReplicationScripting/Source/ConcertReplicationScripting/README.md` — sibling Blueprint layer for replication-property metadata (queried, not called, by this module).
