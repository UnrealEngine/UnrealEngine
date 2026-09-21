# Garbage Collection

## Overview

UnrealCloudDDC accumulates data over time as new blobs and refs are written. Garbage collection (GC) removes data that is no longer needed, keeping storage costs under control. GC is configured per namespace and runs automatically as a background service.

Conventional ref/orphan cleanup is leader-gated. Filesystem eviction and DataStore segment maintenance run per process.

The conventional ref TTL and last-access behavior below applies to Scylla/Mongo-backed refs. DataStore uses [segment retention, read refresh, and rebuilds](datastore.md#retention-refresh-and-rebuilds); `GcMethod: None` and disabled conventional cleanup do not stop DataStore segment collection.

Set each namespace's `GcMethod` explicitly. Although the cleanup service falls back to `GC.DefaultGCPolicy`, Scylla/Mongo writers fall back directly to `LastAccess`. Setting only the global default to `TTL` does not stamp TTL on writes.

## GC Methods

A namespace's GC behaviour is set by its `GcMethod` policy key. The value is one of the four members of the `StoragePoolGCMethod` enum: `None`, `LastAccess`, `TTL`, or `Always`.

The cleanup fallback is `GC.DefaultGCPolicy` (default `LastAccess`); use explicit namespace policies for write-time TTL as described above.

### LastAccess

With `LastAccess`, a ref is deleted when it has not been read for longer than the configured cutoff period. Blobs that are no longer referenced by any ref are then eligible for deletion.

**Recommended for DDC namespaces.** DDC data that has not been accessed in two weeks is unlikely to be requested again — machines that need it will rebuild it locally. Last-access GC keeps the most relevant data and automatically discards stale entries.

```yaml
Namespaces:
  Policies:
    my-studio.ddc:
      OnDemandReplication: false
      GcMethod: LastAccess

GC:
  LastAccessCutoff: "14.00:00:00"   # 14 days (days.hours:minutes:seconds) — global, applies to all LastAccess namespaces
```

### TTL

With `TTL`, a ref is deleted a fixed amount of time after it was written, regardless of whether it has been accessed.

**Recommended for builds and symbols namespaces.** Build artifacts have a natural lifecycle tied to your release or development cadence. A fixed TTL ensures storage does not grow unboundedly even if old builds are never explicitly deleted.

```yaml
Namespaces:
  Policies:
    my-game.builds.main.win64:
      GcMethod: TTL
      DefaultTTL: "14.00:00:00"   # 14 days
```

There is no per-ref custom TTL at the initial write — every ref written to a `TTL` namespace is stamped with the namespace's `DefaultTTL`. A custom TTL can only be applied **afterwards**, on builds, via the builds `updateTTL` endpoint (`POST {ns}/{bucket}/{buildId}/updateTTL`), which requires the `UpdateBuildTtl` ACL permission.

TTL deletion is enforced by the metadata store itself at write time — Scylla applies the TTL with `USING TTL` and MongoDB stores an `ExpireAt` timestamp backed by an expiry index. Because the datastore reaps expired refs on its own, `TTL` GC continues to work even when the ref cleanup background services are disabled. The ref cleanup service is only responsible for `LastAccess` and `Always` namespaces (see [Blob GC](#blob-gc)).

### None

With `None`, garbage collection is disabled for the namespace — no refs are ever removed by GC. Use this for namespaces whose contents must be retained indefinitely, or to explicitly opt a namespace out of the global default policy.

### Always

With `Always`, refs in the namespace are always cleaned up regardless of last-access time. This is intended as an opt-in for aggressively clearing out old or deprecated data and is not a normal steady-state setting.

## Recommended Settings

| Namespace type | GC method | Recommended retention |
|---|---|---|
| DDC (`.ddc`) | `LastAccess` | 14 days |
| Builds (`<project>.builds.<branch>.<platform>`) | `TTL` | 14 days |
| Symbols (`.symbols`) | `TTL` | 14 days |

These are starting points. Adjust based on your team size, build frequency, and storage budget. 

## Blob GC

Deleting a ref does not immediately delete the underlying blobs — a blob may still be referenced by other refs in the same namespace (or across namespaces that share a storage pool). The blob GC service runs separately and removes blobs that are no longer referenced by any ref.

`CleanOldBlobs` and `CleanOldRefRecords` are **global** GC toggles under the top-level `GC:` section — they switch the cleanup background services on or off across the whole deployment. They are not per-namespace settings.

```yaml
GC:
  CleanOldBlobs: true         # default true — removes unreferenced (orphan) blobs
  CleanOldRefRecords: false   # default false — must be enabled for LastAccess/Always ref deletion
```

- **`CleanOldBlobs`** defaults to `true`. It runs the orphan-blob cleanup that removes blobs no longer referenced by any ref. This is a global operation that scans all namespaces. (The blob-cleanup background service is additionally gated by `BlobCleanupServiceEnabled`, default `true`; see [Configuration](configuration.md) for the full toggle set.)
- **`CleanOldRefRecords`** defaults to `false` and must be **explicitly enabled** for `LastAccess` and `Always` ref deletion to run at all. Because the ref cleanup deletes ref records system-wide, enable it in **exactly one region** of a multi-region deployment; running it in more than one region duplicates the work.

To exclude a single namespace from ref GC, do not toggle these global flags — instead set that namespace's policy `GcMethod` to `None`. Namespaces using `TTL` are likewise never touched by the ref cleanup service; their expiry is handled by the datastore (see [TTL](#ttl)). Orphan blob cleanup remains global and is governed by `CleanOldBlobs`.

For tuning the cleanup poll frequencies (`BlobCleanupPollFrequency`, `RefCleanupPollFrequency`) and the orphan-blob grace period (`OrphanBlobCutoffDurationMinutes`), see [Configuration](configuration.md).

## Last-Access Tracking

For `LastAccess` GC to work, UnrealCloudDDC must record when each ref is read. This is handled by the last-access background service, which batches access timestamps and writes them to the metadata store asynchronously.

There is a small window between a read and when the access time is recorded. The size of this window is on the order of the rollup frequency, controlled by `LastAccessRollupFrequencySeconds` (default `900`, i.e. 15 minutes). In practice this does not affect GC behaviour — the window is minutes while the cutoff period is days.

## Consistency Checks

UnrealCloudDDC can run consistency checks to verify that:

- The blob index matches what is actually stored in object storage
- Refs do not point to missing blobs
- The build store (if used) is internally consistent

Consistency checks are configured under their own top-level `ConsistencyCheck:` section — **not** under `GC:`. They are a set of individual feature flags (for example `EnableBlobStoreChecks`, `EnableBlobIndexChecks`, `EnableRefStoreChecks`, and `EnableBuildStoreConsistencyCheck`), each of which defaults to `false`:

```yaml
ConsistencyCheck:
  EnableBlobStoreChecks: false
  EnableBlobIndexChecks: false
  EnableRefStoreChecks: false
  EnableBuildStoreConsistencyCheck: false
```

Consistency checks are **not enabled by default**. They are heavyweight operations and should only be enabled when you need to diagnose or recover from a known data integrity issue. Running them continuously on a production deployment is not recommended.

For the full set of consistency-check flags and their tuning parameters, see [Configuration](configuration.md).
