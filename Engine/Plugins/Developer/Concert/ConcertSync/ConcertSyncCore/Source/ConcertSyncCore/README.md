---
name: ConcertSyncCore
purpose: 'Shared sync layer above `Concert`: replication wire-format, transaction/package activity types, authority arbitration data, activity ledger schema, and history-analysis utilities.'
status: production
status_remark: 'plugin ships `IsBetaVersion=true`'
---

## Usage Notes

- Message types under `Public/Replication/Messages/` and activity structs under `EConcertSyncActivityEventType` are wire-format contracts. Fields may only be added — reordering, renaming, or changing the size of an existing field breaks live sessions and archived-session restore. Version-gate anything else.
- Muted activities carry `EConcertSyncActivityFlags::Muted` and must never be forwarded to clients; the server-side ledger keeps them for history editing but the wire path drops them.
- Authority is server-arbitrated. `AuthorityConflict` carries `bConflictResolved` / `bLocalAuthority` — clients read those, they do not vote.
- `FConcertSyncActivitySummary` is a plain C++ type using virtual dispatch (`CreateDisplayText`), not a `UObject`. This is deliberate; see Deviations.
- ConcertSyncArchives provides core serialization code for transaction events. UObjects are referenced by name (`FName` converted to `FString`) rather than through standard engine serialization. Transient property types are ignored.
- Hosts implementations for cloud-based and file-based package transfers.
- Hosts the layer that saves session data into the SQL database; see `FConcertSyncSessionDatabase`. Async file handling keeps long-running operations off the game thread.

## Dependencies

- Public: `Core`, `CoreUObject`, `Concert`. Private: `ConcertTransport`, `Json`, `SQLiteCore`, `TraceLog`. `Engine` is a *conditional* private dep gated on `Target.bCompileAgainstEngine`; do not promote it to public.
- Must not depend on `UnrealEd`, `Slate`, `RHI`, or anything editor-only. The ledger and message types are consumed by the standalone server (`UnrealMultiUserServer`) as well as the editor.

## Adding new code

- New replication wire message? `Public/Replication/Messages/`. Bump any version constants that gate it.
- Extending the transaction data sent over the wire? See `ConcertTransactionEvents.h`.
- New activity kind? Add to `EConcertSyncActivityEventType` and add the paired `FConcertSync*Activity` struct; the summary and database schema both grow.
- New replication filter / property-selection primitive? `Public/Replication/Misc/` alongside the existing property-chain utilities.
- Editor-only display / customization? Wrong module — that belongs in `ConcertSharedSlate` or `ConcertClientSharedSlate`.
- Need to update the database table with new type information? See `ConcertSyncSessionDatabase.cpp`

## Deviations

- `FConcertSyncActivitySummary` and its subclasses use virtual dispatch on plain C++ types instead of `UObject` reflection. Reason: summaries are serialized into the activity ledger and must round-trip across engine versions without reflection drift; a `UObject` layout change would silently invalidate archived sessions.

## Performance Expectations

- History-analysis (dependency-graph construction over activities) is worst-case quadratic in activity count and is intended for on-demand editor use, not per-frame or per-tick work.

## See also

- `../../../ConcertMain/Source/Concert/README.md` — the session protocol beneath this sync layer.
- `../../ConcertSyncClient/README.md`, `../../ConcertSyncServer/README.md` — client/server sync implementations that speak this format.
- `../../ConcertSyncTest/README.md` — the automation coverage for everything here.
