---
name: ConcertInsightsServer
purpose: 'Program-only subclass of `FTraceControls` that runs inside the Multi-User server, forwards trace requests, and tears the trace down if the originating client disconnects.'
status: experimental
status_remark: 'enabled by editing `Engine/Programs/UnrealMultiUserSlateServerConfig/DefaultEngine.ini`; not discoverable in the plugin browser'
---

## Status

Much of this code is an experiment and should be re-reviewed before making modifications.

## Usage Notes

- `Type: Program`; loads only in Concert server programs (`UnrealMultiUserServer` / `UnrealMultiUserSlateServer`). It is not loaded in the editor and must not be listed in a `.uproject`.
- Records the originating client's endpoint GUID for each running synchronized trace. When that client disappears (either via clean leave or timeout), the server broadcasts `FConcertTrace_StopSyncTrace` to all remaining peers so orphan traces do not run forever.
- Enabled by adding `+ProgramEnabledPlugins=ConcertInsightsServer` to the program's `DefaultEngine.ini`; there is no per-`.uproject` enable path.

## Dependencies

- Private: `ConcertInsightsCore`, `ConcertSyncServer`. Must not depend on editor modules — the host program builds with `bCompileAgainstEngine = false`.

## Adding new code

- Any new code? Not currently — this module needs to be revisited as a way of tracing messages between multiple clients before it grows.
- Change to the shared message protocol or the `FTraceControls` base class? That belongs in `ConcertInsightsCore`, not here.
- Editor-side behavior? That belongs in `ConcertInsightsClient`; this module loads only in server programs.

## See also

- `../../ConcertInsightsCore/README.md` — the base class and shared message types.
- `../../ConcertInsightsClient/README.md` — the editor-side sibling.
- `../../README.txt` — plugin-level setup steps.
