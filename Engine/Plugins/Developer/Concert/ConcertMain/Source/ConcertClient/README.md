---
name: ConcertClient
purpose: 'Client-side session join, discovery, and lifecycle management for the Concert protocol; produces `IConcertClient` instances that other Concert layers (e.g. `ConcertSyncClient`) build on.'
status: production
status_remark: 'plugin ships `IsBetaVersion=true`'
---

## Usage Notes

- The supported entry point is `IConcertClientModule::Get().CreateClient(InRole)`. `FConcertClient` is private; do not link against it.
- Clients are created with a *role* (e.g. `"MultiUser"`, `"DisasterRecovery"`). The role gates which session filters and connection tasks apply; two roles in one process are supported and expected.
- Pre-connection validation (dirty packages, source control state, version checks) is extensible via `FOnConcertClientSessionGetPreConnectionTasks` — add tasks there rather than blocking inside the connect call site.
- Client `FConcertClientInfo` is mutable during a session (avatar class changes across PIE, display-name edits). Consumers must subscribe to update events instead of caching a snapshot.
- Denied at runtime for server programs via `.uplugin` `ProgramDenyList`. Editor is the only supported host.
- Also hosts client specific settings panel. 

## Dependencies

- Public: `Core`, `CoreUObject`, `Concert`, `ConcertTransport`, `GameplayTags`. `GameplayTags` is on the public surface because roles compose from tags.
- Private: `Engine`. Do not add `UnrealEd` or editor-only modules here — this module is shared with any process that hosts a client (including future non-editor hosts); editor plumbing lives in `ConcertSyncClient` or higher.

## Adding new code

- New client-facing API? Add to `Public/IConcertClient.h` (or a sibling header on the public surface). The concrete `FConcertClient` stays private.
- New pre-connection check? Register through `FOnConcertClientSessionGetPreConnectionTasks`, not by adding a call inside the connection path.
- Session-lifetime state that other clients / server need to observe? Move it to `Concert` (wire messages) — this module implements protocol, it does not extend it.

## See also

- `../Concert/README.md` — protocol/message definitions this client speaks.
- `../ConcertServer/README.md` — sibling server; no direct dependency between the two, they communicate via messages only.
- `../../ConcertSync/ConcertSyncClient/README.md` — the higher-level editor-facing client that most callers should use instead of `IConcertClient` directly.
