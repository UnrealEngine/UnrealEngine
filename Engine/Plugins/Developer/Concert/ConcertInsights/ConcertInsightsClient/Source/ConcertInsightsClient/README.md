---
name: ConcertInsightsClient
purpose: 'Editor-side subclass of `FTraceControls` plus the Multi-User status-bar entry that starts and stops a synchronized Insights trace across every peer.'
status: experimental
status_remark: 'must be enabled per-project in `.uproject`; not discoverable in the plugin browser'
---

## Status

Much of this code is an experiment and should be re-reviewed before making modifications.

## Usage Notes

- Editor-only (`Type: Editor` in the `.uplugin`). Attempting to load it in a program or cooked build is unsupported.
- Auto-registers on `IConcertClientSession::OnSessionStarted` / `OnSessionStopped`; the status-bar entry is a no-op unless a Concert session is active.
- Trace requests fan out through Concert's `SendCustomRequest` to every reachable endpoint (server + all peer clients). No opt-in is required from peers; a peer that lacks the sibling `ConcertInsightsServer` / `ConcertInsightsClient` will simply respond `Rejected`.

## Dependencies

- Public: minimal. Private: `ConcertInsightsCore`, `ConcertSyncClient` (for session lifetime hooks), `EditorTraceUtilities`, `ToolMenus`, `ConcertSharedSlate`.
- Must not depend on server-only modules; the sibling `ConcertInsightsServer` is a separate program-only module.

## Adding new code

- Any new code? Not currently — this module needs to be revisited as a way of tracing messages between multiple clients before it grows.
- Change to the shared message protocol or the `FTraceControls` base class? That belongs in `ConcertInsightsCore`, not here.
- Server-side behavior? That belongs in `ConcertInsightsServer`; this module is editor-only.

## See also

- `../../ConcertInsightsCore/README.md` — base `FTraceControls` and the shared message types.
- `../../ConcertInsightsServer/README.md` — the server-side counterpart.
- `../../README.txt` — plugin-level setup instructions and known limitations.
