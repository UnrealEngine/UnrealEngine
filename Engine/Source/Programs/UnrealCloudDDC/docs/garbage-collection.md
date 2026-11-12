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

## Filesystem cache usage estimates (experimental)

`Filesystem.UsageTracking.Mode` defaults to `Legacy`. Set it to `Observe` to
record successful blob publications, replacements and deletions in memory while
the existing filesystem cleanup continues to enforce quotas using full scans.
The mode and cache root are selected at process startup; restart to change them.

Set the mode to `Tracked` to use complete, fresh estimates for local filesystem
GC. An existing cache without a checkpoint works immediately through inventory
fallback; a prior Observe deployment is not required.

```yaml
Filesystem:
  UsageTracking:
    Mode: Observe
    MaxReconciliationAge: "2.00:00:00"
    MaxRestoredCheckpointAge: "00:30:00"
```

For Helm, set `config.Filesystem.UsageTracking.Mode` for API pods and
`worker.config.Filesystem.UsageTracking.Mode` for workers with filesystem storage.

Observe and Tracked modes publish OpenTelemetry gauges on the service's existing meter:

| Metric | Unit | Meaning |
|---|---|---|
| `filesystem.usage.estimated_bytes` | `By` | Estimated committed blob bytes, labelled by `namespace`. |
| `filesystem.usage.coverage` | `1` | Fraction of hash directories with a known baseline, labelled by `namespace`. |

Only committed files in the filesystem store's blob layout count toward the estimate.
Upload temporary files and payload staging outside the blob cache are excluded.
Legacy quota scans still count all files inside the cache root and can reclaim
abandoned uploads without changing the committed-blob estimate. Cleanup skips
temporary files owned by active uploads in the same process and defers failed
deletions to a later invocation. The estimate is
logical file length, not allocated device space; an unlinked file held by a reader
can still consume physical space.

Accounting keeps namespace totals and allocates compact pages only for hash
directories with nonzero accounting. A background worker discovers existing
namespaces and measures one hash directory per namespace turn, including empty
or removed hash directories. Deleted namespaces are reset to zero and removed
from the scan and checkpoint schedule until they are recreated. Non-namespace
directories such as `lost+found` are ignored during discovery.
It runs in Observe and Tracked modes whenever filesystem storage is
configured. The existing blob-cleanup service starts this maintenance independently
of eviction polling, GC enablement and leadership. Readiness does not
wait for a blob inventory.

The worker yields after about 1,000 entries or 50 ms of filesystem work and uses
an approximate 10% duty budget. Directory enumeration continues across yields.
Completed measurements replace the corresponding leaf estimates even when writes
occur during enumeration: reconciliation does not require a quiet directory.
This deliberately accepts temporary scan-time drift, corrected by subsequent
passes. A mutation with an unknown outcome during a scan keeps that directory's
coverage incomplete until a later measurement; ordinary concurrent writes do
not prevent completion. Coverage is the fraction of directories with a measured baseline; it is
not a statistical confidence level or a guarantee of an exact current total.

Additional OpenTelemetry gauges describe recovery and scan uncertainty:

| Metric | Unit | Meaning |
|---|---|---|
| `filesystem.usage.scan_churn_bytes` | `By` | Sum of absolute byte deltas during the most recent scan of each measured directory, labelled by `namespace`. Adds and deletes both contribute even when their net change is zero. |
| `filesystem.usage.checkpoint_age` | `s` | Age of the last successfully saved checkpoint, labelled by `namespace`; absent before the first successful save or restore. |
| `filesystem.usage.reconciliation_age` | `s` | Age of the last completed namespace sweep or known-empty baseline; absent before either occurs. This is not the age of the oldest individual leaf observation. |

Tracked mode uses the existing filesystem GC polling, controlled by
`GC.BlobCleanupPollFrequency`, `GC.BlobCleanupServiceEnabled` and
`GC.RunFilesystemCleanup`. `CalculateDiskSpaceUsedAsync` selects an eligible
estimate, otherwise it runs the existing recursive disk scan. Accounting and
checkpoints continue when eviction is disabled.

Blob cleanup polls every 10 minutes by default and skips polls while the previous
pass is active. This shared interval also controls orphan-blob cleanup when enabled.
With per-namespace quotas, up to `Filesystem.MaxParallelCleanups`
namespaces are cleaned concurrently (4 by default); each namespace retains its
own serial age-cutoff scans and deletion loop.

An estimate is eligible when all hash directories have measured baselines, its
byte count is nonnegative, and its last reconciliation is within
`MaxReconciliationAge` (48 hours by default). A newly created, known-empty namespace
also has a valid baseline. Coverage measures directories rather than bytes, so a
fractional value is not used to extrapolate total size. If any namespace is
unknown or ineligible, global quota mode uses a whole-cache inventory. Per-namespace
quota mode chooses independently for each namespace.

Incomplete or stale accounting uses the existing scan on each GC size check,
while background reconciliation continues building or repairing its baseline.
The existing trigger/target percentages, namespace quota overrides, age windows,
five-pass limit and deletion accounting apply. Within each pass, GC subtracts
successful deletions from the size selected at the start of that pass. A full
scan of a large cache can still take considerable time.

At restore time, checkpoints older than `MaxRestoredCheckpointAge` (30 minutes by
default), or with stale/future reconciliation timestamps, retain their
provisional bytes but require new baseline measurements. Rewriting a checkpoint
does not restore its lost coverage. A recent unfinished first sweep has no completion
timestamp; its partial coverage and cursor are preserved so it can resume, while
GC uses inventory fallback. A checkpoint-write failure during uptime does
not invalidate otherwise fresh live accounting. Both age limits must be positive.

The sizing trace records `filesystem.usage.source` as `estimate` or `scan`.
Filesystem GC decision logs also carry a structured `UsageSource` property with
those same values, paired with `UsedDiskSize`. This applies when cleanup starts,
skips a pass below the trigger, or reports reaching the target. Existing message
templates are preserved. The source describes the sizing decision; a log saying
cleanup is running indicates eviction was triggered. The separate
`Ran blob cleanup` summary reports the number deleted across the whole invocation
and has no single source because namespaces or passes can use different sources.
Existing GC disk-usage logs contain the selected value, so in Tracked mode a
dashboard based on those logs is no longer an independent measurement of actual
usage. Diagnostic callers can request `CalculateDiskSpaceUsedAsync(forceScan: true)`
to measure actual files. A cache containing only temporary files does not trigger
committed-estimate GC; separate temporary-file cleanup is unchanged.

Scan churn indicates possible error from overlapping mutations. It does not
include external writers, changes since a crashed process's checkpoint, or every
possible source of drift. The metric decreases as later quiet scans replace
previously busy measurements. A zero reading with incomplete coverage does not
mean the cache is empty.

Every approximately five minutes, independently of 30-second namespace discovery,
the worker saves totals, leaf coverage, scan churn and the next leaf cursor for
every existing namespace, including unchanged ones. Checkpoints encode only
nonzero leaf values with variable-length integers and compact coverage flags;
snapshot pages and I/O buffers are pooled. The compact format is version 1.
Checkpoints are CRC32-checksummed and replaced atomically in `<RootDir>/.filesystem-usage`, so
preserving the cache root also preserves its accounting metadata. This directory
is excluded from namespace discovery, size scans and eviction. A small
`.filesystem-usage-id` file in the cache root binds checkpoints to that cache and
is also excluded from size scans and eviction. Initialization and subsequent
checkpoint saves remove metadata temporary files older than one hour, recovering
space left by interrupted writes while allowing overlapping writes to finish.

The first maintenance iteration or Tracked size calculation restores bounded metadata
asynchronously; store construction performs no checkpoint I/O and readiness does
not wait for restoration.
Writes reported while restoration is pending are retained and merged into the
saved baseline. A namespace already reset or measured is not overwritten.
Missing, corrupt or mismatched checkpoints fall back to background inventory;
failed metadata writes are retried on the next save. Shutdown attempts a final
save for up to five seconds, but recovery does not depend on graceful shutdown. Checkpoint lag remains approximate and is
repaired by reconciliation. Checkpoints copy accounting a page at a time, so
concurrent mutations can leave them with values from slightly different times.
Partial inventories resume at the saved leaf cursor. Unexpected maintenance
failures are logged and retried after 30 seconds.
Cancelling an in-progress scan retains its previous estimate and coverage;
actual measurement failures still mark that directory uncertain.

Namespace deletion remains best effort with concurrent uploads. Partial deletion
invalidates coverage, and subsequent scans repair the estimate. Accounting assumes
a single mutating process per cache root; brief rolling-deployment overlap and
external changes can introduce drift which later scans repair.

Tracked eviction is opt-in. Observe mode continues to use
legacy full scans for quota decisions, with the same namespace overrides,
global/per-namespace selection and GC enable flags.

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
