# DataStore Deployment and Operations

**ScyllaDB remains the recommended default metadata backend.** DataStore is the intended successor and is under active development. This guide covers deploying it alongside Scylla through Galileo, operating its storage and background services, and evaluating direct DataStore access. The current implementation does not yet replace every Scylla-backed feature.

Use the configuration that matches your service version. DataStore settings, replication, and supported operations are still evolving. Start with the [deployment](deployment.md), [authentication](authentication.md), and [namespace](namespaces.md) setup for a working service; the examples here extend that setup.

## Components and Data Layout

DataStore maintains an in-memory view of metadata reconstructed from log segments. It has three table types:

| Table | Keyspace | Partition prefix | Contents |
|---|---|---|---|
| `Ref` | Namespace name | Bucket name | Ref payload or payload hash, plus finalization/deletion state |
| `Blob` | Storage pool | First hash byte, in hexadecimal | Locally known blobs and their sizes |
| `Cid` | Storage pool | First hash byte, in hexadecimal | Content-ID to stored-blob mapping |

An empty namespace storage-pool setting uses the DataStore keyspace `default`. Blob and Cid each have up to 256 prefixes per pool; a Ref partition can be much larger because it contains an entire bucket. Namespace and pool names must resolve consistently on every participating instance.

Segments live locally under `DataStore.RootDir/<table>/<keyspace>/<prefix>/` and in object storage under `Objects/<table>/<keyspace>/<prefix>/<segment-id>.bulk`. They contain metadata, separate from the content-addressed payload blobs. Reconstructing a complete cache entry requires both its metadata and the payload blobs it references.

The current `IDataStoreObjectStore` implementation is `AmazonS3Store`. DataStore therefore requires S3-compatible object storage even though Jupiter supports other backends for payload blobs. Configure the S3 client, credentials, bucket mappings, and permissions explicitly; an Azure-only configuration does not provide DataStore segment storage.

There are two log implementations, selected by `UnrealCloudDDC.DataStoreImplementation`:

| Implementation | Write path | Appropriate use |
|---|---|---|
| `Filesystem` | Append to a local segment; upload closed segments to object storage | Single-instance evaluation. Retain the local disk until its writes have uploaded. |
| `Redis` | Write recent values and pending segment entries to Redis; flush segments through local files into object storage | Multiple instances sharing one regional DataStore |

Redis mode still needs a writable local `DataStore.RootDir` for segment downloads, replay, and upload staging. This directory is separate from `Filesystem.RootDir`, which caches payload blobs, and from `PayloadBuffering.FilesystemTempPayloadRoot`, which buffers requests and stages compact partition rebuilds.

## Consistency and Durability

With Redis logs, ref and content-ID reads consult the recent-value cache so another pod can see a write before its segment reaches object storage. Redis also coordinates segment IDs and flush ownership. Set `UnrealCloudDDC.EventImplementation: Redis` so all instances in the region receive segment notifications. `Local` events are confined to one process.

The recent-value cache expires after `DataStore.PendingValueTTLSeconds`, default 3600 seconds. Pending segment entries have a separate 30-minute expiry in the implementation. Increasing the recent-value TTL does not extend the pending segment expiry. Redis must have enough capacity to retain this pending work; eviction, loss of Redis state, or an extended flush failure can lose writes that have not reached object storage.

The table-log service normally polls every five minutes, flushing known logs and then collecting expired segments. This is a polling interval, not a guaranteed maximum time to persistence: work duration and failures can delay completion. Monitor successful flushes and object-store errors, particularly as delays approach the pending segment expiry. The Redis flush lock has a two-minute lifetime; investigate the warning about holding it beyond that duration.

A successful API write is not a promise that its DataStore segment has already been uploaded. In filesystem mode, recent writes depend on the local log until upload. In Redis mode, they depend on Redis until upload. Galileo can return success based on Scylla while logging a failed DataStore write. Once uploaded, persistent object storage is the basis for reconstructing local DataStore state.

Segment replay and recent-value reads do not provide a distributed transaction or compare-and-swap contract. Segment IDs approximate write order; concurrent writes on different processes can tie at their timestamp granularity. Applications should continue to use Jupiter's existing content-addressed write and ref-finalization protocols.

## Deploying Galileo Alongside Scylla

Galileo wraps the Scylla and DataStore implementations for refs, content IDs, and the blob index. Scylla is the default source for returned results. Galileo writes to both stores and, with `WriteOnly: false`, waits for comparison reads against DataStore. `Repair: true` repairs supported missing or differing records from Scylla.

`Galileo.ReadFromDataStore: true` returns DataStore Ref records, content-ID candidates, blob existence and region lookup results, including misses and errors, while still awaiting Scylla comparisons. Scylla comparison failures are logged without replacing a DataStore result. The toggle overrides `WriteOnly`. Ref comparisons and repairs bypass the Scylla memory cache; the cache only serves Scylla-only reads that skip comparison.

Writes and finalization keep their existing routing. Ordinary ref, bucket and namespace deletes await both stores and propagate deletion failures. Garbage collection uses Scylla for ref and blob-index liveness, independent of the read toggle; storage probes bypass backend index shortcuts, and deletions still update the configured stores. `X-Jupiter-Force-DataStore` retains its separate routing. 

Repairs remain asynchronous and copy Scylla state into DataStore when `Repair` is enabled, so a repairing read can still return the original DataStore miss or differing value. Ref repair fetches inline payloads when the comparison read requested only metadata. Content-ID repair validates single-blob Scylla candidates against physical presence in the root blob store, bypassing index shortcuts, including when the retained DataStore representation matches Scylla but is unavailable. Local deletes drain queued repairs and prevent overlapping reads from scheduling stale repairs for the same ref, bucket or namespace; unrelated refs can still repair. This is not a cross-process transaction.

Forced Relay and Peer checks ask the upstream to check physical storage, bypassing indexes, fallback namespaces and remote-region lookups. Peer checks remain restricted to the filesystem layer. The upstream acknowledges definitive HEAD results with `X-Jupiter-Storage-Checked: true`; an older upstream without this acknowledgement is treated as an inconclusive check. Upgrade upstreams before relying on forced validation through them. S3 errors other than 404 and inconclusive remote checks skip content-ID repair and defer the affected orphan GC decision.

DataStore region lookup reports local presence only; it does not supply Scylla's remote-region directory. Differences without a Scylla source are counted but do not delete DataStore records.

Comparison reads can hydrate partitions and refresh their records, so their latency and memory costs are part of the serving workload. This is useful when evaluating whether DataStore can handle that workload. `WriteOnly: true` selects a write-only evaluation stage; it does not validate DataStore reads or repair old data through those reads.

Apply this **application configuration** to a working Scylla/S3 deployment. Keep its existing authentication, listeners, namespace policies, and leader-election setup. The site, namespace, pool, and bucket names below are examples; replace them consistently.

```yaml
Jupiter:
  CurrentSite: region-a
  ScheduleTimeZone: UTC

UnrealCloudDDC:
  ReferencesDbImplementation: Galileo
  ContentIdStoreImplementation: Galileo
  BlobIndexImplementation: Galileo
  BuildStoreImplementation: Scylla
  ReplicationLogWriterImplementation: Scylla
  DataStoreImplementation: Redis
  EventImplementation: Redis

Scylla:
  ReplicationLogTimeToLive: "7.00:00:00"
  ConnectionString: "Contact Points=scylla.internal;Default Keyspace=jupiter"
  LocalDatacenterName: region_a
  LocalKeyspaceSuffix: region_a

DataStore:
  Enabled: true
  RootDir: /var/lib/jupiter/datastore
  MaxParallelReconcileTasks: 4
  MaxParallelHydrationTasks: 4
  CompactPartitionsEnabled: true
  DehydrationEnabled: false
  BackgroundReadRefreshEnabled: false
  DeferRebuildToSchedule: true
  RebuildCron: "0 1 * * *"

Redis:
  Enabled: true
  ConnectionString: "redis.internal:6379,abortConnect=false"

Galileo:
  WriteOnly: false
  Repair: true

S3:
  ConnectionString: AWS
  BucketName: jupiter-region-a
  CreateBucketIfMissing: false
  SetBucketPolicies: false
  SiteBucketsPerStoragePool:
    my-studio:
      region-a: jupiter-region-a-my-studio
    persistent:
      region-a: jupiter-region-a-persistent

Namespaces:
  Policies:
    my-studio.ddc:
      OnDemandReplication: false
      StoragePool: my-studio
      GcMethod: LastAccess
      SpeculativelyHydrateOnStartup: false
```

The concurrency values above are initial evaluation limits, not hardware-independent sizing recommendations. Configure Redis authentication/TLS and the S3 region/credentials for your environment; `Redis.ConnectionString` supports the [secret reference syntax](configuration.md#secret-reference-syntax).

`SiteBucketsPerStoragePool` is required for DataStore prefix discovery, including a single-region deployment. Include an entry for the current site for **every** pool in use. `persistent` is the built-in pool for `jupiter-internal`; include `default` if namespaces use the empty pool, pointing it at the same bucket used by that empty pool (the base bucket unless overridden). Explicit pool names make this mapping simpler. Pre-create the corresponding buckets when bucket creation is disabled. Permit list, read, write, and delete operations on the segments as well as the normal payload operations. Configure Scylla replication strategies separately for a multi-region Scylla cluster.

Run DataStore services on every process using Galileo or DataStore, including API pods and the dedicated worker. DataStore flushes, hydration, dehydration, and rebuilds are per-process work and are not moved exclusively onto the elected worker. The existing leader election still controls blob replication and the normal leader-gated GC tasks.

## Helm Configuration

Helm values have a different shape from application YAML. Implementation selectors are directly under `config` and `worker.config`; shared namespace policies are under `global.namespaces`. Both roles need their own DataStore, Redis, S3, and Scylla settings.

The following **Helm overlay** adds Galileo to an existing, working AWS-backed release. Keep the base file's authentication, cloud credentials, Scylla connection and replication settings, image versions, and other namespace policies. Both roles must resolve the same site, pool mappings, and regional Redis service.

```yaml
global:
  siteName: region-a
  namespaces:
    Policies:
      my-studio.ddc:
        OnDemandReplication: false
        StoragePool: my-studio
        GcMethod: LastAccess

extraVolumes:
  - name: datastore
    emptyDir: {}
extraVolumeMounts:
  - name: datastore
    mountPath: /var/lib/jupiter/datastore

config:
  ReferencesDbImplementation: Galileo
  ContentIdStoreImplementation: Galileo
  BlobIndexImplementation: Galileo
  BuildStoreImplementation: Scylla
  ReplicationLogWriterImplementation: Scylla
  DataStoreImplementation: Redis
  EventImplementation: Redis
  DataStore: &datastore
    Enabled: true
    RootDir: /var/lib/jupiter/datastore
    MaxParallelReconcileTasks: 4
    MaxParallelHydrationTasks: 4
    CompactPartitionsEnabled: true
  Redis: &redis
    Enabled: true
    ConnectionString: "redis.internal:6379,abortConnect=false"
  Galileo: &galileo
    WriteOnly: false
    Repair: true
  S3:
    SiteBucketsPerStoragePool: &site-buckets
      my-studio:
        region-a: jupiter-region-a-my-studio
      persistent:
        region-a: jupiter-region-a-persistent

startupProbe:
  enabled: true
  periodSeconds: 10
  failureThreshold: 60

worker:
  enabled: true
  startupProbe:
    enabled: true
    periodSeconds: 10
    failureThreshold: 60
  livenessProbe:
    enabled: true
    path: health/live
  readinessProbe:
    enabled: true
    path: health/ready
  config:
    ReferencesDbImplementation: Galileo
    ContentIdStoreImplementation: Galileo
    BlobIndexImplementation: Galileo
    BuildStoreImplementation: Scylla
    ReplicationLogWriterImplementation: Scylla
    DataStoreImplementation: Redis
    EventImplementation: Redis
    DataStore:
      <<: *datastore
      RemoteTables: [] # this example keeps Galileo DataStore execution local
    Redis: *redis
    Galileo: *galileo
    S3:
      SiteBucketsPerStoragePool: *site-buckets
```

The chart applies `extraVolumes` and `extraVolumeMounts` to both roles. Merge these lists with any volumes already in your values file. The example uses a separate ephemeral directory per pod because Redis holds pending writes and flushed segments can be downloaded from object storage. A persistent local volume can reduce restart downloads. For filesystem logs, use storage that survives pod replacement until pending local segments have uploaded; the Redis example's ephemeral-storage assumptions do not apply.

Render the combined values before deployment and inspect both ConfigMaps and pod specs:

```bash
helm template unreal-cloud-ddc ./Helm/UnrealCloudDDC \
  -f base-values.yaml -f region-values.yaml -f datastore-values.yaml \
  > rendered.yaml
```

Check the emitted `UnrealCloudDDC`, `DataStore`, `Redis`, `Galileo`, and `S3` sections for both roles. The API and worker examples allow approximately ten minutes for startup; replace those budgets with measured cold-start time. The worker startup probe is optional and defaults to disabled. Set any Nginx sidecar probe budget separately.

Configure `terminationGracePeriodSeconds` for the API and `worker.terminationGracePeriodSeconds` for the worker when refresh draining and final flushing need more time. Omitted values retain the Kubernetes default. Size each role from measured shutdown and upload times, then verify both rendered pod specs; the worker does not inherit the API grace period.

## Startup, Hydration, and Memory

At startup, the table-log service discovers remote prefixes, reconciles remote and local segment files, and builds in-memory tables. This work completes before the HTTP listeners bind. A startup probe therefore sees a refused connection during reconciliation, not an HTTP readiness response. An undersized probe budget repeatedly restarts the process and starts the work again.

Measure startup using the `Starting data store reconcile with object store` and `Finished data store reconcile with object store in ... ms` log entries. Allow for cold disks and larger datasets when setting `startupProbe.periodSeconds × startupProbe.failureThreshold`, deployment progress deadlines, and any sidecar probes. Readiness after binding does not establish that all DataStore partitions loaded without errors.

### Speculative Startup Hydration

Blob and Cid prefixes are always hydrated at startup. Ref prefixes normally hydrate on first access. Speculative hydration loads a namespace's Ref partitions during startup to reduce the latency of its first requests. Merge this application configuration into an existing DataStore deployment:

```yaml
DataStore:
  Enabled: true
  SpeculativeHydrationEnabled: true
  MaxParallelReconcileTasks: 4
  MaxParallelHydrationTasks: 4

Namespaces:
  Policies:
    my-studio.ddc:
      OnDemandReplication: false
      StoragePool: my-studio
      GcMethod: LastAccess
      SpeculativelyHydrateOnStartup: true
      DehydrationIdleThreshold: "00:00:00"
```

The concurrency values are evaluation starting points. Keep the deployment's writable `DataStore.RootDir`, log/event configuration, object-store mapping, and other namespace settings. Merge the namespace settings into its existing policy; an explicit namespace policy does not inherit a wildcard policy. With Helm, put the DataStore settings under both `config.DataStore` and `worker.config.DataStore`, and the namespace policy under `global.namespaces.Policies`.

The effective opt-in requires `DataStore.SpeculativeHydrationEnabled: true`, which is the default. Turning that global flag off disables speculative Ref startup hydration; it does not disable Blob/Cid startup hydration, request-triggered hydration, or segment-notification processing.

### Memory and Dehydration

`MaxParallelReconcileTasks` limits prefix reconciliation. `MaxParallelHydrationTasks` separately limits startup hydration, across table types and local/remote discovery passes. They do not provide a process-wide limit for every runtime load. In particular, segment notifications can trigger hydration outside the startup limiter. Ref partitions correspond to entire buckets, so a small number of large buckets can still require substantial memory. Size memory for resident partitions, transient replay/rebuild state, concurrent requests, and runtime notification work. `datastore.partition.size` measures stored value bytes, not total process memory.

Use `datastore.startup.reconcile.duration`, `datastore.reconcile.hydration_failures`, and `datastore.partition.load.segments_skipped` together with logs and sample reads. A Ready pod does not prove every partition loaded successfully.

To reclaim idle Ref partitions, enable `DataStore.DehydrationEnabled` and set a positive `DehydrationIdleThreshold` on the namespace. The default threshold is 30 minutes; zero or null prevents dehydration. Blob and Cid partitions remain resident. Effective speculative startup hydration also prevents dehydration for that namespace; with the global speculative gate off, ordinary dehydration eligibility applies again. Dehydration releases memory, not durable segments; a subsequent request pays the reload cost.

## Retention, Refresh, and Rebuilds

DataStore retention differs from Scylla's per-record TTL and last-access tracking. Segment collection uses file/object modification time and the **global** `GC.LastAccessCutoff`, default 14 days. The log service runs this collection independently of `GC.CleanOldRefRecords`, `GC.CleanOldBlobs`, and leader election. Namespace `GcMethod: None` does not exempt DataStore segments from it.

Reads can refresh finalized records whose last log write is more than seven days old. Ref-write/refresh callbacks also refresh their referenced blob records. This keeps active data represented in newer segments. The seven-day refresh threshold is fixed in the current implementation; do not shorten segment retention below it and assume a Scylla-equivalent sliding expiry. A late read or a delayed refresh can have much less than seven days remaining before its backing segment expires.

Collection removes expired segments from local and remote storage. Rebuilding removes records that remain in memory after their segments were collected. With `DeferRebuildToSchedule: true`, the default, that replay waits for `RebuildCron`, default `0 1 * * *`, with up to 900 seconds of per-pod jitter. `Jupiter.ScheduleTimeZone` selects the IANA time zone; empty means UTC. Each pod rebuilds its own state. Setting `DeferRebuildToSchedule: false` returns rebuilds to collection passes and can put expensive replays back into normal serving hours.

The same schedule packs pending Block values and selectively reclaims partially obsolete blocks, including resident partitions with no collected segments. Fully dead blocks retire promptly; ordinary daytime packing does not compact partially live blocks. A retention rebuild takes precedence when both reasons are pending. Collections and writes that remain unfinished are kept for a later pass, and reclamation never hydrates a cold partition. `DeferRebuildToSchedule: false` changes the timing of retention replay only; resident Block reclamation still uses the schedule.

Compact and Block partition rebuilds stage replay payloads in temporary files by default to reduce managed memory use while keeping the existing partition available for reads. Files use the `partition-rebuilds` subdirectory of `PayloadBuffering.FilesystemTempPayloadRoot`. `DataStore.DiskBackedRebuild.Enabled: false` returns subsequent rebuilds to in-memory replay. Cold hydration and incremental merges are unaffected unless Block payload paging is enabled.

Disk-backed rebuilds resolve keys and spool offsets in small metadata pages, avoiding whole-entry-array copies as the replay index grows. Survivor metadata and spool read order also use pages, and Block builds its final directory leaves directly. Replay metadata follows the peak live key count, and packing metadata follows the survivor count; page-reference arrays and Compact's final snapshot columns can still be large, and disk staging does not impose a total-memory bound.

Size `DiskBackedRebuild.MaxSpoolBytes` and `MaxConcurrentSpoolBytes` for available disk headroom alongside other temporary payloads. The limits count all replayed payload bytes, including overwritten and deleted records. Exhausting a limit or encountering a disk error leaves the serving partition and pending rebuild intact for a retry. Temporary files are removed after each attempt; normal temp cleanup protects active spools and removes abandoned ones. A memory-backed temp directory still consumes container memory.

Track both `datastore.rebuild.pending_segments` and `datastore.rebuild.pending_age` for retention debt. These gauges exclude resident Block reclamation; scheduled maintenance logs report its reason and outcome separately. Pending age continuing beyond the scheduled interval plus jitter and expected run duration indicates unfinished work. Inspect failed/skipped partitions and memory or storage errors. A healthy process or a `nothing pending` log line alone is not a recovery check for missing data.

## Background Read Refresh

`DataStore.BackgroundReadRefreshEnabled` defaults to `false`. Enable it with a restart to move refreshes triggered by `FindAsync` into hosted workers. `DataStore.BackgroundRefreshConcurrency` defaults to `8`; `DataStore.BackgroundRefreshMaxAttempts` defaults to `8`. Both limits are clamped to at least one and read at startup. Explicit refreshes and ref-write callbacks remain awaited. Hydration and consistent reads still finish before a read returns.

The Galileo comparison still awaits the DataStore read. Only its keep-alive log write and referenced-blob fan-out move off the read latency path. Use attempt duration, completion latency, failures and abandoned work to observe that maintenance cost; ref-read p99 no longer includes it. Background hydration, including resolver reads and nested blob refreshes, does not increment request-path hydration waits.

### Refresh Scheduling and Consistency

Accepted refreshes survive request cancellation. Repeated reads coalesce into one job per partition/key. Failed jobs retry with exponential backoff and jitter (one second initially, capped at one minute). Attempt exhaustion logs an error, increments `datastore.refresh.abandoned`, and releases the partition reservation so a poison key cannot pin an idle partition indefinitely. Dependency callbacks finish before a refresh is appended, so callback failure or cancellation leaves the old retention evidence due for retry after restart. A small in-memory key/generation marker also lets later reads retry abandoned work. The marker retains no payload and survives dehydration, but not a process restart.

Workers resolve current state under local mutation coordination. A stale read reserves its refresh under the publication lock when selecting the resident response value, before awaiting its consistent Redis read. The worker shares that read result and releases the reservation without appending when Redis reports a different value or tombstone. Pending reads preserve resident records missing from a rebuild's replay, but never replace a replayed update or resurrect a replayed tombstone. Coalesced reads use a concurrent lookup without the publication lock. Read admission uses an atomic reservation; dehydration clears its detached store after publishing the empty replacement and reopening admission.

Redis refreshes skip a known newer recent value, including a tombstone. This is not a distributed compare-and-swap: the existing cross-pod ordering limitations still apply to a write that races the check. No new log format or distributed versioning is introduced.

### Refresh Monitoring

The queue has no capacity limit. Monitor `datastore.refresh.pending`, `datastore.refresh.oldest_age` (seconds), process memory and `datastore.partition.size`. `datastore.refresh.attempt_duration` measures each attempt in milliseconds with `outcome=success|failure|cancelled`; `datastore.refresh.completion_latency` measures admission through successful completion, including queueing and retry backoff. Other instruments are `datastore.refresh.active`, `datastore.refresh.failures`, `datastore.refresh.retries`, `datastore.refresh.rejected`, and `datastore.refresh.abandoned`. Rejected and abandoned are cumulative UpDownCounters; warnings/errors also identify the affected table, keyspace, prefix and key. Shutdown drain expiry is reported by an error log, not a one-shot counter that can disappear at process exit.

Disable `DataStore.BackgroundReadRefreshEnabled` and restart to return read refreshes to the request path.

### Refresh Shutdown and Retention

On shutdown, the table-log poll is cancelled and joined regardless of the host deadline. Refresh draining uses the deadline to cancel queued work and retries, then joins executing callbacks even if they ignore cancellation. Every known log is subsequently flushed unconditionally, even after drain expiry, expiry during an upload, or a different log's upload failure. Kestrel may still be serving: rejected refresh admission emits a warning and increments the rejection metric while returning the already-found record. Flush enumeration follows drain so logs created by completed callbacks are included. Joining a callback that ignores cancellation can exceed the host shutdown deadline; adequate pod termination grace and ingress draining still matter. The final flush cannot run until the callback finishes creating and appending logs. Crashes, forced termination and memory exhaustion can lose pending work; there is no durable queue.

Refresh eligibility remains seven days since the last log write. Segment retention defaults to fourteen days, but a record can already be near expiry when read. Delaying or abandoning work does not reserve remote segments or referenced blobs against GC. Do not treat seven days as a guaranteed queue budget or assume a future read will arrive before expiry.

## Direct DataStore Access and Current Limits

The selectors below make DataStore authoritative for the corresponding interfaces. They are global to the process, not a per-namespace cutover mechanism:

```yaml
UnrealCloudDDC:
  ReferencesDbImplementation: DataStore
  ContentIdStoreImplementation: DataStore
  BlobIndexImplementation: DataStore
  BuildStoreImplementation: Scylla
  ReplicationLogWriterImplementation: Scylla
  DataStoreImplementation: Redis
  EventImplementation: Redis
DataStore:
  Enabled: true
```

Keep the storage, Redis, and namespace configuration from the deployment above. This is an evaluation configuration, not feature parity with Scylla. Review these differences before routing existing workloads to it:

| Area | Current DataStore behavior |
|---|---|
| Builds and block metadata | The persistent implementation remains Scylla. Selecting DataStore for refs does not replace these stores. |
| Replication log/state | There is no DataStore selector for `ReplicationLogWriterImplementation`; retain a persistent log backend such as Scylla. |
| Ref TTL | `UpdateTTL` is unimplemented; writes do not stamp Scylla-style namespace TTL. Keep TTL-dependent builds/symbols on Scylla/Galileo refs. |
| Ref last access | Separate access timestamps are not maintained. Retention uses segment refresh/collection. Do not enable conventional `CleanOldRefRecords` cleanup against direct DataStore refs. |
| Blob region discovery | The DataStore blob index reports local presence, not a directory of remote copies. Preserve Scylla/Galileo blob indexing for build namespaces requiring on-demand remote lookup. Keep on-demand replication disabled for DDC. |
| Blob relationships/statistics | The DataStore blob index does not track incoming ref/blob relationships or bucket statistics. Some enumeration methods are unimplemented. The orphan collector instead checks index presence when reference tracking is unavailable. |
| Content IDs | One stored blob per mapping is supported; mappings to multiple chunk blobs are rejected. Validate existing content before switching this selector. |

Keep consistency-check features that depend on unsupported enumeration or relationship APIs disabled. For a bounded evaluation, turn off automatic deletion until the selected combination's retention behavior has been validated. Disabling conventional GC does not disable DataStore segment collection.

## Remote Table Execution

`DataStore.RemoteTables` selects application tables whose record operations execute on an API service.
An empty list keeps all tables local. `ImportReceipt` always remains local. Configure the owning API
with local tables and enable `DataStore.RefMergeWritesEnabled` on both sides when routing Ref remotely.
Changing table ownership or the endpoint requires a restart.

```yaml
DataStore:
  Enabled: true
  RefMergeWritesEnabled: true
  RemoteTables: [Ref, Blob, Cid]
  RemoteEndpoint: http://jupiter-api:8080/
```

The client uses existing `ServiceCredentials` and global `Auth.Acls` grants on the API:
`ReadDataStore` for reads and `WriteDataStore` for writes, deletions, refreshes and merges.
The endpoint must reach an internal API listener. The remote client always uses Compact Binary,
preserving native record bytes and storage metadata. The API also supports JSON for human debugging.
Requests use the named `DataStore` HttpClient and its timeout across credentials, sending and body
consumption. Connections are pooled; credentials are obtained for every operation.

Selected tables create no local engine or log on the worker. Other tables continue executing locally,
including dependency calls from a local Ref table to remotely owned Blob/Cid tables. Remote failures
propagate rather than triggering local hydration. Only an explicit record-not-found response is a miss.
Requests are not automatically retried: ordinary writes can have committed when a connection fails,
and Ref put/finalize remain read-then-write operations rather than transactions across HTTP requests.

Replication imports stream one record per merge request and retain completion receipts on the worker.
Batching can be added later if replication lag or request volume warrants it. Production rollout still
requires deployment configuration and validation against the intended backend topology and load.

### Helm routing and worker defaults

The chart creates an optional `<fullname>-internal` ClusterIP Service for the API's existing
`internal-http` listener (container port 8080). It selects API pods, excludes workers and uses normal
Kubernetes readiness. The Service exposes the internal listener, including the existing replication
APIs. It has no ingress or external load balancer.

| Helm value | Behavior |
| --- | --- |
| `internalService.enabled` | Defaults to `true`; the Service is created only when the API workload is enabled. |
| `internalService.port` | Defaults to `8080`; changes the Service port while targeting `internal-http`. |
| `worker.config.DataStore.RemoteTables` | Defaults to `[Ref, Blob, Cid]`; ignored when worker DataStore is disabled. An explicit subset or `[]` overrides the default. |
| `worker.config.DataStore.RemoteEndpoint` | Defaults to `http://<fullname>-internal.<namespace>.svc:<port>/`, rendered from the release settings. An explicit absolute HTTP(S) base URL overrides it. |

API table execution remains local by default. Scylla-only workers do not acquire DataStore residency
or a remote dependency merely because the chart supports it. Execution selection leaves the existing
Galileo/Scylla backend selectors, replication mode, replicated-table selection and checkpoint backend
unchanged. Helm values under `config` and `worker.config` remain independent.

Enable remote worker tables in an existing Galileo/DataStore deployment with regional Redis/S3
storage, namespace/pool mappings, writable DataStore roots and credentials configured as described
above. Keep the selected tables local on the API. Remote Ref requires `RefMergeWritesEnabled` on both
the worker and API; enable those writes after the relevant readers are compatible.

For a subset, set `worker.config.DataStore.RemoteTables: [Blob, Cid]`. To retain or restore local
execution, set it to `[]`; deleting the key restores the chart default for DataStore-enabled workers.
Changing ownership requires a worker restart with appropriate local memory and disk capacity.

For a separately installed API or an existing internal Service, set
`worker.config.DataStore.RemoteEndpoint` to its base URL, such as
`http://existing-internal.api-namespace.svc:8080/`. Set `internalService.enabled: false` to omit this
release's internal Service. A worker-only installation (`enabled: false`, `worker.enabled: true`)
requires an explicit endpoint when remote tables are selected. The URL excludes `/api/v2/datastore`;
the client appends the route. Credentials, query strings and fragments are not accepted in the URL.

The defaults are defined in `values.yaml`; the chart renders template expressions in worker
DataStore values and forwards the resulting configuration. The application validates enabled
remote execution at startup. Ensure the endpoint reaches an API with DataStore enabled, the selected
tables local, and merge-aware Ref writes enabled when using remote Ref.

Use the existing `global.ServiceCredentials` for outbound requests. Add `ReadDataStore` and
`WriteDataStore` to the matching worker identity's existing **global `global.auth.Acls` entry**;
these native grants apply across keyspaces. `Auth.Policies` object grants do not substitute for them.
Preserve its other actions, including `ReadTransactionLog` when it reads source segments, and all
other identities when editing Helm lists. See [authentication](authentication.md#global-datastore-replication-grants).
If network policies restrict pod traffic, allow workers to reach API pods on the internal listener.

Deploy compatible API pods, the internal Service and grants first while workers explicitly use
`RemoteTables: []`. Verify every selected API pod, shared-backend visibility, DNS and access before
enabling remote worker tables. Then drain/restart workers without changing their Seed/Merge mode
or deleting receipt state. Observe worker memory, replication backlog and API load before expanding.
To roll back table execution, restore `RemoteTables: []` and drain/restart with adequate local resources;
keep the API support available for workers still using it. Environment-specific values and live rollout
remain separate from the reusable chart change.

### Worker configuration and failures

Remote table selections and their endpoint are ignored when `DataStore.Enabled=false`. Enabling
DataStore activates the configured table ownership and local receipt/checkpoint lifecycle. Startup
logs the effective local and remote table sets and remote endpoint. Table ownership and endpoint changes require a process restart. Remote execution is
independent of the Filesystem/Redis log backend, the Seed/Merge replication mode, and the selection of
tables to replicate. An empty `RemoteTables` list retains local execution.

When DataStore is enabled, `UnrealCloudDDC.ReferencesDbImplementation=DataStore` and Ref executes
remotely, startup rejects these enabled jobs because they require scans that the native HTTP API
does not provide:

| Setting | Required scan |
| --- | --- |
| `GC.CleanOldRefRecords` | Ref records and access times |
| `GC.BlobCleanupServiceEnabled` together with `GC.CleanOldBlobs` | Ref namespaces |
| `ConsistencyCheck.EnableRefStoreChecks` | Ref records |
| `ConsistencyCheck.EnableBlobStoreChecks` | Ref namespaces |
| `Metrics.Enabled` | Ref namespaces and buckets |

These checks allow Galileo and Scylla Ref backends: their scans use Scylla even when Ref point
operations also use remote DataStore. They also allow local Ref with remote Blob/Cid. Existing backend
capabilities still apply; selecting remote execution does not add blob-reference tracking, bucket
statistics or bulk Ref deletion to DataStore. Run required DataStore scans and bulk deletion on an
owning API node, using existing controller access controls. Local DataStore reconciliation, retention,
rebuilds and speculative hydration continue to operate only on locally owned tables, including receipts.

An unavailable remote API does not prevent worker startup or fail its liveness/readiness probes.
Monitor replication errors and backlog/progress as well as process health. Remote calls have the named
HttpClient's end-to-end timeout; failures propagate instead of becoming record misses or creating local
application-table state. Independent jobs can continue while remote-dependent replication is stalled.

Replication retains its existing concurrency and polling settings. Failed imports remain unreceipted
and are retried on a later discovery sweep; individual remote mutations are not retried by the client.
The DataStore high-water mark is observational and does not suppress unfinished imports. An ordinary
write may have committed before its response was lost, so a caller must resolve an uncertain outcome
according to that operation's semantics. During normal shutdown, replication is cancelled and joined
before the local table-log service performs its final flush. Keep existing receipt storage and allow
the shutdown grace period to complete; an abrupt process loss is not equivalent to a normal drain.

Workers and API owners must agree on namespace policies, storage-pool mappings and regional storage.
Visibility across API pods requires their intended shared log/storage backend; separate pod-local
Filesystem logs do not establish it. Validate that topology and the API-first rollout before enabling
production workers.

## Cross-Region Replication

`DataStore.BlobReplicationCheckpointsEnabled` defaults to `false`. Blob replicators keep their checkpoints in the configured replication-log backend unless both this option and `DataStore.Enabled` are `true`. In Helm, set it under `worker.config.DataStore` for workers or `config.DataStore` for API instances that run replication. `Version: DataStore` always uses DataStore checkpoints; legacy `Version: Refs` is unaffected.

Enabling the option reuses an existing DataStore checkpoint, or seeds a missing checkpoint from Scylla when Scylla is the configured replication-log backend. Subsequent Blob checkpoint updates go only to DataStore. Deployments that already used DataStore for Blob checkpoints must explicitly enable the option to keep that behavior; leaving it disabled returns to the legacy checkpoint, which may be stale. There is no automatic reverse migration or fallback on DataStore failure.

DataStore metadata and payload blobs have separate replication paths. Within a region, instances share Redis and segment storage. Across regions, use a separate regional Redis service and explicitly configure transfers between the regional object stores.

`Version: DataStore` with the default `DataStoreReplicationMode: Merge` downloads retained metadata segments from the source's internal API and merges records into ordinary destination regional logs, recording local completion receipts for fully imported source segments. It currently processes Ref and Cid; it deliberately skips the Blob table even when Blob is listed in `DataStoreTableTypes`. Payload replication populates the local blob index when bytes arrive. Continue to configure a `Version: Blobs` replicator for each payload namespace. It replaces legacy Refs replication. Keep on-demand replication disabled for every namespace serving DDC data.

The DataStore replicator discovers keyspace/prefix pairs for each selected table type, then enumerates and imports partitions with bounded parallelism (`MaxParallelReplications`). Segments within each partition are sorted by the typed segment ID and imported sequentially. Successful full-segment receipts skip completed work on later sweeps; failed listings, missing downloads, and failed imports are retried by repeating discovery. It does not use the Refs snapshot bootstrap. Its saved `LastBucket` is an observational high-water mark, not an incremental transfer filter. `SkipSnapshot` and `PageSize` do not provide Refs-style behavior here.

`NamespaceToReplicate` must be a concrete namespace. Ref discovery selects exactly that namespace's keyspace. CID discovery selects the entire source storage pool, including mappings used by other namespaces sharing that pool. The worker rejects discovered keyspaces that differ from the destination namespace's Ref keyspace or normalized CID pool; it does not remap across pools. Shared CID pool transfers can reuse complete-segment receipts from the same source. Payload bytes continue through a separate Blobs replicator.

Deploy source API support before upgrading workers. The updated worker requires the discovery and partition endpoints and does not fall back to the legacy regional inventory. Discovery alone accepts `?namespace=*` or an omitted filter for eligible keyspaces in the configured current-site S3 buckets, using the same bucket mappings as regional enumeration. Replicator selectors instead expand locally as described below; workers send concrete namespace requests, not wildcard discovery requests. Empty or malformed filters are rejected. A concrete namespace without an applicable policy returns 404.

Memory holds the discovery list and each active partition's complete inventory for sorting. Concurrency is bounded, but metadata bytes are not; one very large partition can still require a large response and allocation. This protocol breaks up the serial regional HTTP inventory without eliminating per-partition S3 LIST costs. Measure discovery size/latency, the largest partition inventory, and time to first import before introducing pagination or byte limits.

### Independent namespace and table passes

A DataStore replicator accepts exactly one namespace configuration: the existing `NamespaceToReplicate` value or a nonempty `NamespacesToReplicate` list. Refs and Blobs replicators require the singular setting. Validation checks the bound settings object: blank or malformed entries, empty lists, and both forms together are invalid. The singular setting remains concrete-only. Standard configuration-provider behavior applies; an empty YAML collection may be treated as omitted during binding. Names use normal namespace identity rules; duplicates are removed and ordering has no effect on checkpoint identity. The DataStore list supports these selectors:

- `ue.ddc`: a literal namespace, including names using only the fallback policy, as before.
- `*`, `ue.*`, `*.ddc`: include matching concrete destination `Namespaces:Policies` keys. `*` matches zero or more characters, including dots, across the complete name; multiple stars have no separate meaning.
- `!ue.user-builds`, `!*.temp-builds`: exclude exact names or matches from the union of positive selections. Exclusions always win, regardless of ordering; a later literal cannot re-include a name.

Matching uses normal ASCII case normalization and ordinal identity. Only `*` and one leading `!` are supported, not regex, `?`, character classes or escaping. At least one positive selector and one resolved namespace are required; use `["*", "!*.temp-builds"]`, not an exclusion-only list. Individual unmatched patterns/exclusions are allowed and logged once at startup (exclusions are matched against the positive selection). Concrete policy keys must be lowercase; malformed or mixed-case keys fail wildcard expansion rather than risk a fallback storage-pool mapping. Selector text still accepts ASCII capitals. Wildcard exclusions alone do not enumerate policy keys when all inclusions are literals. A wildcard never instantiates the fallback policy key `*` or includes `jupiter-internal`; the latter can still be explicitly listed. A source-only namespace or a namespace accepted solely by the fallback policy must be explicitly listed or have a named destination policy. This is local startup expansion, not source discovery or hot membership updates.

```yaml
Replication:
  Enabled: true
  Replicators:
    - ReplicatorName: use-to-apne
      Version: DataStore
      SourceSite: use
      NamespacesToReplicate:
        - fortnite.sddc
        - ue.ddc
      DataStoreTableTypes: [Ref, Cid]
      MaxParallelReplications: 64
```

Each configuration runs one Ref job per selected namespace and one CID job per distinct storage pool on the existing poll cadence. A slow CID pass does not prevent subsequent Ref passes or work for another pool. `MaxParallelReplications` is the total partition-worker budget, divided evenly in stable namespace/table order with the remainder assigned to the first jobs; a shared CID job occupies its first namespace's position. The example has four jobs if the namespaces use distinct pools (16 workers each), or three jobs if they share a pool (22, 21 and 21 workers). Unused shares are not borrowed. Each CID pass validates every selected namespace's source mapping before shared inventory and transfer; slow discovery for one member delays that pool's CID work. `-1` resolves to the processor count; options validation resolves the configured pools and rejects a budget that cannot provide one worker per physical job, causing startup to fail with a configuration error. Consolidating two 64-worker configurations into one 64-worker configuration halves their combined budget.

Membership, storage-pool assignments and job budgets take effect after restart. Adding a namespace starts its normal eligible-history scan; removing it stops future work without deleting imported data. A singular configuration and an equivalent singleton list with the same name/source retain the same checkpoint and segment receipts. Namespace status, reset and delete operations remain scoped to the selected namespace.

Ref discovery excludes unlisted namespaces. CID discovery still covers each selected namespace's **whole storage pool**, including mappings associated with unlisted namespaces in that pool. Use separate pools if regional-only metadata must be excluded, and audit other replicators separately. Namespaces sharing a pool within one configuration share CID inventory and transfer in both Seed and Merge modes. Seed retains its object-existence/copy behavior and does not create merge receipts. Use one replicator with `NamespacesToReplicate` for namespaces that should use the same source, mode, age policy and worker budget. Separate replicator entries remain independent and can duplicate shared-pool CID work.

### Wildcard selection and CID pools

To include all named destination namespaces except user-builds and temp-builds for every project:

```yaml
NamespacesToReplicate:
  - "*"
  - "!*.user-builds"
  - "!*.temp-builds"
```

**CID pools are selected after namespace filtering:** a pool is skipped when none of its namespaces are selected, and replicated once in full when any is selected. This also applies to CID-only replication (`DataStoreTableTypes: [Cid]`). If excluded `fortnite.user-builds` and `fortnite.temp-builds` share a dedicated `regional-builds` pool, that pool has no CID work. If included `fortnite.sddc` also uses it, the entire pool replicates, including mappings referenced only by excluded Ref data. Excluded namespaces do not gain status views or checkpoint updates from that shared job. No per-CID Ref ownership filtering occurs; use separate pools if excluded metadata must never cross regions.

Quote wildcard/exclusion strings in YAML. For Fortnite-only exclusions use `"!fortnite.user-builds"` and `"!fortnite.temp-builds"`; the same whole-pool rule applies. Suffix patterns are not namespace-type categories: `!*.user-builds` does not match `fortnite.user-builds.archive` or differently named namespaces.

Adding or removing a named policy, or changing selectors, takes effect after restart. The resolved namespace set, CID pools with their included members, physical job count and worker budget are logged once at construction. Increase the budget if expansion adds more jobs than available workers; the service fails startup rather than silently dropping namespaces or increasing concurrency. Equivalent literal and selector lists retain existing checkpoints and receipts when replicator name/source stay unchanged. Exclusions stop future work after restart without deleting imported data, receipts or checkpoints. Separate Blobs replicators, on-demand transfers and other DataStore replicator entries are unaffected.

Aggregate checkpoints advance after every selected table in that namespace has completed a traversal; they may stay old while a faster table is healthy. Monitor `datastore-replication.pass.duration` (outcomes include completed, completed_with_failures, failed and canceled), `pass.running`, `pass.completed-age`, inventory age/coverage and oldest outstanding age by replicator, namespace and table. Checkpoint-store failures retry independently of imports. A canceled/failed traversal does not complete its checkpoint round. A shared CID traversal contributes to each participating namespace's own round; a source-policy mismatch excludes only that namespace's CID completion. Resetting one namespace invalidates only its own summaries. Physical CID metrics are emitted once under the first namespace in ordinal order for that pool; other namespaces omit CID gauges, while their status still includes the shared running job.

Canary an equivalent singleton list before combining namespaces. Check repeated Ref progress, exclusion of an unlisted namespace and backend/resource limits. Before rolling back, restore a literal list or singular configuration supported by the older binary; retained names and sources preserve checkpoint identity, and segment receipts remain compatible.

The Helm chart accepts `NamespacesToReplicate` on each `config.Replication.Replicators` or `worker.config.Replication.Replicators` entry. Its legacy singular field is `Namespace`; omit that field when supplying the list. `DataStoreTableTypes` and `MaxSegmentAge` are passed through to the service.

### Seeding a Region

Set `DataStoreReplicationMode: Seed` on a `Version: DataStore` replicator to populate a destination before enabling local merging. Seed copies Ref/Cid segment bytes unchanged into the destination object store, preserving their segment IDs. It skips destination files with the same name and size, and retries missing or incorrectly sized files on subsequent sweeps. It does not compare or merge records against local values, or write segment completion receipts.

Use Seed only for initial population. Local writes while seeding can produce record version mismatches because segment replay does not provide the conflict resolution of Merge. Once seeding is complete, change the setting to `Merge` (or remove it) and restart the replicator before accepting local writes. Enable merge-aware Ref writes (`DataStore.RefMergeWritesEnabled`) in every region before using Merge. Merge revisits retained source segments and creates its normal receipts; the seed checkpoint does not skip this work. Switching modes does not repair version disagreements already introduced by concurrent writes.

Seed does not publish segment notifications, which would trigger worker hydration. Reconcile the destination logs and hydrate their partitions, or restart destination readers after seeding, before relying on the copied data. Existing resident readers are not updated by the copy itself. Other DataStore startup, maintenance, and request paths can still hydrate worker partitions independently of the replicator mode.

This avoids replication-driven record hydration and local merge-log writes, but still lists both regions' segment inventories and stages each active download in a temporary file before uploading it. `MaxParallelReplications` bounds active partition transfers, not total inventory memory or temporary bytes. Payload blobs still require their separate Blobs replicator.

```yaml
# One entry under Replication.Replicators (worker.config.Replication.Replicators in Helm):
ReplicatorName: region-a-seed
NamespaceToReplicate: my-studio.ddc # Use Namespace in Helm values.
SourceSite: region-a
Version: DataStore
DataStoreReplicationMode: Seed
MaxParallelReplications: 4
```

Both the worker and API Helm configuration templates pass through `DataStoreReplicationMode`; omitting it preserves Merge.

For example, this **application configuration** on region B pulls metadata and one namespace's payloads from region A:

```yaml
Replication:
  Enabled: true
  Replicators:
    - ReplicatorName: region-a-metadata
      NamespaceToReplicate: my-studio.ddc
      ConnectionString: "https://region-a-internal.example.com"
      Version: DataStore
      DataStoreTableTypes: [Ref, Cid]
      MaxParallelReplications: 4
    - ReplicatorName: region-a-ddc-blobs
      NamespaceToReplicate: my-studio.ddc
      ConnectionString: "https://region-a-internal.example.com"
      Version: Blobs
      MaxParallelReplications: 16
```

Configure `ServiceCredentials` and an active leader as described in [Replication](replication.md). In Helm, put replicators on the worker under `worker.config.Replication` and use `Namespace` instead of `NamespaceToReplicate`. The chart emits `DataStoreTableTypes` when supplied; omitting that option uses the current Ref/Cid behavior. Inspect rendered output instead of assuming every application setting passes through the chart.

The metadata endpoints are internal-only:

| Method | Path | Authorization |
|---|---|---|
| GET | `/api/v1/replication-log/datastore/{type}/prefixes?namespace=ue.ddc` | Global `ReadTransactionLog` |
| GET | `/api/v1/replication-log/datastore/{type}/{keyspace}/{prefix}/segments` | Global `ReadTransactionLog` |
| GET | `/api/v1/replication-log/datastore/{type}/segments` | Global `ReadTransactionLog` |
| GET | `/api/v1/replication-log/datastore/{type}/{keyspace}/{prefix}/{segmentId}` | Global `ReadTransactionLog` |

Namespace filtering selects discovery results; it is not an authorization boundary. Partition enumeration and downloads remain generic and take no namespace filter. ImportReceipt is unavailable. The legacy regional inventory remains available for existing clients.

These endpoints use the legacy global authorization handler, which reads `Auth.Acls` directly. A namespace-scoped `Auth.Policies` grant alone is insufficient. Add a narrowly identified replication principal on the source:

```yaml
Auth:
  Acls:
    - Claims: ["role=datastore-replicator"]
      Actions: [ReadTransactionLog]
```

In Helm this entry belongs under `global.auth.acls`. Retain the normal namespace-scoped `ReadObject` and `ReadTransactionLog` policies for payload replication. Do not expose the metadata endpoints publicly; their permission permits enumeration and download across keyspaces.

## Migration and Rollback

Galileo is a migration and comparison mechanism, not proof that two complete datasets are identical. New writes are mirrored, and supported comparison reads can repair older records. Records that are never read may remain absent. Ordinary ref and bucket/namespace deletions reach both stores; TTL and last-access updates still go only to Scylla through Galileo. A cutover must account for stale DataStore records as well as missing ones.

The planned migration has two paths. For a warm cutover, run Galileo for a full window of live data—typically a few weeks—so new writes and read repairs populate DataStore as older cache entries age out. Alternatively, switch directly to an empty DataStore and accept losing the existing cache; clients regenerate the data. Neither path requires a historical backfill tool.

For a warm cutover:

1. Provision segment storage, regional Redis, local disk, and telemetry while keeping the working Scylla deployment authoritative.
2. Enable DataStore services and Galileo on a bounded deployment. Validate uploads, reads on another pod, segment flushing, and a restart from object storage. Keep comparison reads enabled when measuring DataStore readiness.
3. Exercise the actual workload: compressed content, large Ref buckets, overwrite/finalize behavior, deletes, retention, and any build operations. Inspect DataStore errors even when Galileo served a successful response.
4. Keep Galileo running for the full live-data window with comparison reads and repair enabled. Check that required active records and payloads are available through DataStore. A full window is a workload assumption, not a scan: entries that are never read or rewritten may remain absent, and deletion/TTL differences can leave stale records.
5. Change selectors with a restart only for workloads compatible with the current limits. Keep Scylla for interfaces that still require it.

For a cold cutover, provision empty DataStore state and switch the compatible selectors directly. Expect cache misses and a period of client regeneration; retained payload bytes alone do not preserve their named refs or content-ID mappings. Apply this only to data whose loss is acceptable. Retained builds and symbols still need their supported metadata and payload stores.

Before direct DataStore writes begin, reverting selectors to Scylla restores Scylla serving. After direct writes begin, Scylla may no longer contain the newest state: simply reverting the selector is not a lossless rollback. Establish how those writes will be preserved or replayed before cutover. Do not enable Galileo repair against an older Scylla dataset and assume it repairs in the opposite direction.

## Recovery from Persistent Object Storage and Other Regions

The intended recovery model relies on persistent object storage and surviving regional copies, rather than a separate backup system. Payload and metadata retention still determine which data remains available to recover. Storage persistence does not recreate segments or blobs already deleted by retention or administrative actions.

**Replacing a pod or local disk:** retain the same site identity, namespace policies, and pool-to-bucket mappings. Point `DataStore.RootDir` at a writable directory and allow startup to download retained segments and hydrate them. Keep the regional Redis service available for pending writes. In filesystem mode, preserve local-only segments until they have been uploaded. Do not erase a live DataStore directory as if it were only a payload cache.

**Recovering a region whose object storage survives:** reconnect to that region's buckets and rebuild local state. Restore or reconnect to Scylla for any interfaces still using it; DataStore segments do not contain the Scylla build/block database or its replication-log state. Redis loss can affect the not-yet-flushed write window. Verify actual refs and payloads after startup, including reads through a different pod.

**Building a replacement region from a surviving region:** configure a unique site identity and destination pool mappings, recover the required Scylla metadata through its multi-datacenter setup, and copy retained Ref/Cid segments plus the required payload blobs. The DataStore replicator can discover retained segments regardless of its saved high-water mark. Account for the [seven-day blob replication history and startup/reset window](replication.md#history-window-and-recovery). Falling beyond the retained history misses older uploads; deprecated Refs snapshots should not be used to recover them. Use surviving object-store content or a verified historical transfer path for older payloads before claiming full recovery.

DDC data that is no longer present can be recomputed by clients. Build and symbol data must remain available in persistent storage or another region if it is expected to remain retrievable. Do not remove the surviving source or resume destructive cleanup in a recovering deployment until the required metadata and payloads have been checked together.

## Redis Recent-Value TTL Reduction

`DataStore.RedisValueTTLReductionEnabled` defaults to `false`. When enabled, a successful segment upload and announcement triggers a pass over that segment to shorten matching Redis recent values to at most five minutes remaining. New writes still receive `PendingValueTTLSeconds` (one hour by default), and failed uploads retain their original expiry. A newer different value, a missing key, a nonexpiring key or an already shorter expiry is left untouched. Redis values remain strings, and normal readers are unchanged.

This live toggle controls future TTL reductions. Turning it off does not restore expiry time already removed. The five-minute grace period assumes other pods have downloaded and loaded the segment, after which delayed finalization uses the normal DataStore path. Missed notifications or failed downloads can leave a pod stale past that window; the existing one-hour TTL has the same limitation later. The periodic five-minute flush pass does not reconcile missed notifications. Validate propagation latency and finalize/read errors before enabling this setting across API and worker processes.

Expiry updates use atomic value comparisons, with at most 32 Redis commands outstanding per flush. Failure of this optional cleanup is logged without failing the completed upload. Pending segment hashes and their expiry are unchanged.

## Observability and Routine Operation

DataStore metrics are exported through the normal OpenTelemetry pipeline. `OTEL_TRACE_DATASTORE_REQUESTS=true` additionally enables DataStore spans; metrics do not require that trace flag. Keep `OpenTelemetry.Enabled` enabled to export telemetry.

| Signal | Meaning and use |
|---|---|
| `datastore.startup.reconcile.duration` | Startup reconciliation duration in milliseconds; a startup-only histogram may be lost by some collectors. |
| `datastore.startup.duration`, `datastore.startup.count` | Re-emitted per-operation startup high-water duration in milliseconds and count; distinguish these from a single total startup duration. |
| `datastore.operation.duration` | Operation latency in milliseconds, labeled by `datastore.operation`; includes flush and refresh work. |
| `datastore.partition.size` | Logical value bytes in hydrated partitions by table/keyspace, including paged-out payloads; excludes metadata and is not a resident-memory metric. |
| `datastore.block.resident_payload_bytes` | Retained Block payload bytes with the same table/keyspace labels: pending records, resident packed blocks and cached paged records, including retained retired generations. |
| `datastore.partition.load.duration`, `.entries` | Replay duration and entry count; use load-operation tags to separate hydration and rebuild. |
| `datastore.replay.active`, `.passes`, `.requests` | Executing incremental batches, completed batch outcomes, and requests represented by those batches; requests can coalesce into fewer passes. |
| `datastore.replay.stage.duration` | Per-batch stage totals in milliseconds, including queue, fence, enumeration/decode, key lock, admission, comparison, payload wait, shared read admission/I/O, publication, fold scheduling, and packing. |
| `datastore.replay.records` | Enumerated/applied records and resident/paged Block comparison results, cache hits/misses, joined reads, completed disk-read results, and location retries. |
| `datastore.partition.load.segments_skipped` | Unreadable segments were skipped. Investigate incomplete state; readiness is insufficient. |
| `datastore.partition.hydration.waits`, `.wait.duration` | Request-path cold-partition encounters and wait duration in milliseconds. |
| `datastore.partition.hydration.slow_waits` | Request-path hydration waits strictly longer than 100 ms, counted when each caller's wait ends, including cancellations and errors; labeled by table type, keyspace, initiator/joiner role and outcome. Background hydration and warm reads are excluded. |
| `datastore.rebuild.pending_segments`, `.pending_age` | Collected segments still reflected in resident state, and oldest pending age in seconds. |
| `jupiter.datastore.rebuild.spool_bytes`, `.surviving_payload_bytes` | Appended replay bytes and surviving payload bytes, labeled by `outcome=success|failure`; use to size spool limits. |
| `jupiter.datastore.rebuild.staging_duration`, `.packing_duration` | Disk-staging and snapshot-packing time in seconds, including failed attempts. |
| `datastore.refresh.pending`, `.oldest_age`, `.abandoned` | Background refresh backlog, age in seconds, and work that exhausted retries. |
| `datastore-replication.completed` | Counter of newly completed segment imports (Merge) or copies (Seed), tagged by `replicator` and `namespace`; its rate gives segments per second. Already-completed segments, failures and cancellations do not increment it; new imports containing only merge no-ops do. |
| `datastore-replication.attempts` | Run/table heartbeats and segment visits, including already-completed segments; not successful throughput or replication lag. |
| `datastore-replication.oldest-outstanding-age` | Age in seconds of the oldest known segment not confirmed complete, including in-flight work and failures; zero with no known backlog is emitted only after full inventory coverage. |
| `datastore-replication.inventory-coverage` | Fraction (0–1) of discovered partitions whose inventories have been fully examined in the current or most recent sweep; zero until discovery succeeds. Segment failures still count as examined. |
| `datastore-replication.inventory-age` | Seconds since the oldest discovery or listing request started for the table view; omitted until every discovered partition has an inventory baseline. Failed listings retain their previous timestamps. |

The three replication gauges are tagged by `replicator`, `namespace`, and `datastore.table_type`, without per-partition labels. They observe existing Seed file comparisons or Merge receipt checks as each partition is processed; there are no extra listings or receipt reads. Oldest outstanding age is a partial view during initial catch-up: unvisited segments and partitions can contain older work. Coverage resets at the start of each sweep, then increases as partitions are examined. Read age together with coverage and inventory freshness; an absent lag value means unknown, not zero, and a cached last value in the collector may be stale. Zero lag with full coverage only means the checked inventories have no known outstanding work. Clock skew can also clamp an outstanding segment's age to zero.

A failed segment remains outstanding while healthy work advances; confirmed completions and skips clear it. Successful inventories remove segments or partitions no longer retained by the source. Only a few segment IDs per partition are retained for telemetry; after clearing a previous oldest failure, later failures are rediscovered as the next sweep reaches them. These gauges measure physical segment timestamps, not original record mutation age, and exclude writes not yet published as segments or already removed by source retention. Inventory age includes time spent listing and processing, so a long sweep does not appear newly fresh when it finishes. Gauges stop emitting when the replicator stops or is disposed, and a restarted process rebuilds observations through normal sweeps.

Incremental replay permits one active batch per partition. Announcements arriving after a batch starts coalesce into a subsequent batch, preserving the earliest segment and admission retry requirements. Replay remains inclusive and retains the existing ordering and rebuild handoff behavior; coalescing does not limit concurrent work across different partitions. Admission maintenance retries yield when an announcement already owns replay, allowing the dispatcher to visit other partitions before retrying the busy one.

Replay metrics retain table type and keyspace but omit bucket/segment labels. Stage durations are nested: admission includes comparison, and comparison can include payload wait. Do not sum all stages to estimate wall time. Shared read admission/I/O totals describe completed operations used by a replay, including operations shared with foreground callers; they are not exclusive I/O attribution, and `disk_read_result` is not a process-wide count of unique physical reads. An initial `cache_miss` satisfied by the cache lookup after admission also records `cache_recheck_hit`. Cancellation can end a caller's wait before shared I/O finishes, so unfinished-I/O totals are absent. Completed read admission, I/O and cache recheck results are reported independently of shared-read task completion, including when cache publication is still pending. Slow batches (at least 100 ms including queue time), coalesced batches and non-success outcomes produce an `Incremental replay` log with partition, segment range, batch generation and detailed totals. Queue duration is reported when a batch finishes, not a live replication-lag gauge.

The three request-path hydration metrics (`datastore.partition.hydration.waits`, `datastore.partition.hydration.slow_waits`, and `datastore.partition.hydration.wait.duration`) omit `datastore.prefix` for all table types to limit cardinality. All three retain `datastore.keyspace` and `datastore.table_type`; the keyspace identifies the Ref namespace or Blob/Cid storage pool. The slow-wait count and duration also distinguish initiator/joiner role and success/canceled/error outcome. Use logs or enabled traces for individual bucket and partition details. Other partition metrics retain their existing dimensions.

Hydration streams use the default OpenTelemetry cardinality limit of 2,000 attributed series per instrument and process; the overflow series does not count against this limit. Excess tag combinations are aggregated into `otel.metric.overflow=true` without the original dimensions.

Useful log events include segment flush/upload failures, the Redis flush-lock expiry warning, skipped segment reads, failed startup hydrations, scheduled rebuild failures, and final-flush errors. A DataStore error swallowed by Galileo still matters to migration readiness. Existing-data differences during population are not by themselves evidence of a service regression; track whether the required dataset becomes complete.

For shutdown, drain incoming traffic and allow refresh work and final segment flushing to finish before platform termination. Graceful shutdown attempts to flush every known log after refresh draining. A forced kill can prevent completion. Size pod grace periods using measured worst-case drain and flush times, and verify the worker's rendered pod spec rather than relying on the API's value.

Treat implementation selectors, log/event implementations, enabled services, and in-memory representation changes as restart-required. `CompactPartitionsEnabled` and `BlockPartitions` selection are captured for a table's lifetime; background refresh admission/worker settings also require a restart. Some settings use live options, but that does not make changing the storage topology of a running process supported.

## DataStore Settings

These are the current compiled defaults. Apply deployment-specific values in the application `DataStore` section, or in both `config.DataStore` and `worker.config.DataStore` with Helm.

| Key | Default | Effect |
|---|---|---|
| `Enabled` | `false` | Starts general DataStore maintenance services; Block maintenance follows `BlockPartitions.Enabled`. Does not change metadata selectors by itself. |
| `RootDir` | empty | Writable local directory for segment state and staging, including Redis mode. |
| `PendingValueTTLSeconds` | `3600` | Initial Redis recent-value lifetime; separate from pending segment expiry. |
| `RedisValueTTLReductionEnabled` | `false` | After upload and announcement, shorten matching recent values to at most five minutes remaining. |
| `MaxParallelReconcileTasks` | CPU count | Startup prefix reconciliation concurrency; `-1` allows unlimited parallelism. |
| `MaxParallelHydrationTasks` | CPU count | Startup hydration concurrency; zero or less removes this limit. |
| `SpeculativeHydrationEnabled` | `true` | Global gate for namespace-opted-in Ref startup hydration. |
| `DehydrationEnabled` | `false` | Enables idle Ref partition eviction using namespace policies. |
| `CompactPartitionsEnabled` | `true` | Compact or opted-in Block representation for compatible tables; restart required. |
| `BlockPartitions.Enabled` | `false` | Experimental Block representation for all compatible tables when CompactPartitionsEnabled is true; restart required. |
| `BlockPartitions.MaintenanceBytes` | `268435456` (256 MiB) | Shared scratch and reader-retained allowance; minimum 16 MiB, restart required. |
| `BlockPartitions.MaintenanceConcurrency` | `1` | Maximum admitted maintenance operations sharing that allowance; restart required. |
| `BlockPartitions.PendingBytes` | `134217728` (128 MiB) | Finite positive per-partition pending payload limit, including reserved foreground writes; restart required. |
| `BlockPartitions.PendingEntries` | `65536` | Per-partition pending entry limit, including reserved foreground writes; restart required. |
| `PartitionMergeDeltaBytesBudget` | `536870912` | Pending-write byte budget before folding a compact partition; zero or less disables this byte bound. |
| `PartitionMergeMaxEntries` | `131072` | Pending-entry ceiling before a compact partition fold. |
| `PartitionMergeMinEntries` | `4096` | Minimum pending-entry threshold for the fold cadence. |
| `SegmentReadEntryBatchSize` | `64` | Entry batching during replay; bounded by the reader. |
| `SegmentReadAheadEnabled` | `true` | Prefetches the next segment during ordered replay. |
| `DeferRebuildToSchedule` | `true` | Defers the in-memory rebuild after segment collection to the cron pass. |
| `RebuildCron` | `0 1 * * *` | Retention rebuild and Block reclamation schedule in `Jupiter.ScheduleTimeZone`. |
| `RebuildJitterSeconds` | `900` | Per-pod scheduling jitter window. |
| `DiskBackedRebuild.Enabled` | `true` | Stages replay payloads on disk for Compact and Block partition rebuilds; applies to subsequent rebuilds. |
| `DiskBackedRebuild.MaxSpoolBytes` | `68719476736` (64 GiB) | Maximum appended payload bytes per rebuild, including superseded data; must be positive. |
| `DiskBackedRebuild.MaxConcurrentSpoolBytes` | `137438953472` (128 GiB) | Process-wide allowance for active spools; must be at least `MaxSpoolBytes`. |
| `BackgroundReadRefreshEnabled` | `false` | Runs read-triggered keep-alive refreshes through hosted workers; restart required. See [background read refresh](#background-read-refresh). |
| `BackgroundRefreshConcurrency` | `8` | Concurrent refresh chains; minimum one, read at startup. |
| `BackgroundRefreshMaxAttempts` | `8` | Attempts per admitted refresh; minimum one, read at startup. |

Tune from measurements. Lower startup hydration concurrency when transient memory is the limiting factor; enable Ref dehydration only when the cost of subsequent cold reads is acceptable. Increasing merge budgets reduces the frequency of whole-partition folds at the cost of more pending state. Higher concurrency does not remove the need for memory and disk headroom.

### Experimental block partitions

`DataStore.BlockPartitions.Enabled` defaults to `false`. With `CompactPartitionsEnabled: true`, enabling it selects Block for all single-value tables (Ref, Blob and Cid). Disabling Compact selects Dictionary, and sort-key tables always use Dictionary. Engine and layout are fixed for the lifetime of a table, including newly created partitions and replacement stores after configuration reload; changes require a restart. Startup logs report both requested settings and the selected engine.

Block uses 4 MiB target payload blocks, at most 16,384 records per block and 256-record publication batches with reader handoff. Existing partition merge settings control pending packing; payload mutations and deletions advance Block's cadence, while timestamp/finalization-only updates do not.

Block reserves record slots and pending capacity before foreground log appends. Temporary pending pressure raises `PartitionAdmissionException` before the append; callers can retry after packing progresses. The native record ceiling raises `PartitionCapacityException`. Incremental replay preserves its inclusive segment cursor on pressure and retries automatically. A store replacement waits for admitted writes before publishing. If an object-written callback fails after a successful append, the durable value retains its record slot and the callback remains due for retry even after replay.

HTTP requests that fail because of temporary Block admission pressure return **503 Service Unavailable**. Retry with exponential backoff and jitter; the server does not provide a `Retry-After` estimate. Reference batches keep their HTTP 200 envelope and report 503 on each rejected operation, so inspect each result and retry the failed operations. Admission rejects the affected partition write before its log append; a request spanning multiple stores or operations can already have completed other writes. Galileo continues to report success when Scylla accepts a write even if its secondary DataStore write is rejected.

Packing is queued when the merge cadence is reached or pending storage reaches half its limit. One service-owned packing loop visits each queued partition in turn, packs a bounded block, and continues successful work immediately. Denied work backs off for one second; a 100 ms cancellation interval bounds cooperative packing/reclamation turns and interrupts stalled reader handoffs. A separate single replay loop can finish segments larger than that time slice while packing continues; replay still honors shutdown cancellation and admission pressure. Reclamation deferred from a scheduled attempt is also retried. New partially obsolete blocks still wait for scheduled maintenance. Shutdown cancels and joins both loops before final log flushing, even if joining an executing replay exceeds the host deadline; accepted writes remain recoverable from the same durable logs. Cold hydration and disk rebuild packing wait asynchronously for shared scratch capacity, preserving their private replay state; cancellation releases waiting work. `datastore.block.construction.waiting` reports builders waiting for scratch or reader-retained storage to be released.

Ordinary packing retains the empty pending dictionary's capacity to reduce allocations during later write bursts. Scheduled reclamation releases that capacity even when no payload reclamation remains, and partition clearing releases it as well. Retained slots hold no payloads and are included in `datastore.block.metadata.estimated_bytes`. A delayed schedule can therefore retain metadata capacity after pending payload bytes return to zero.

A payload larger than the packing target or pending-byte allowance uses a dedicated block without an extra payload copy. Admission allows one such oversized write at a time per partition alongside ordinary pending work, and accounts its full reserved bytes; this one-record progress allowance can exceed `PendingBytes`. Ordinary writes retain their separate pending allowance, while additional oversized writes receive a retryable admission rejection until the active oversized reservation or shared retired-reader pressure clears. Cold hydration and disk rebuilds can also exceed `MaintenanceBytes` to load one indivisible record, after all other shared maintenance reservations and retired-reader charges have drained; the full allocation is included in scratch accounting. The limits bound pending work and maintenance overhead, not total datastore or process memory. Size these allowances alongside the resident datastore, concurrent requests and replacement stores.

`datastore.partition.engine` reports the selected engine by table. `datastore.block.*` metrics expose pending and reserved bytes/entries, oldest pending age, retry backlog/outcomes, live/packed/obsolete payloads, estimated metadata, maintenance denials, handoff readers/waits, scratch usage and retired storage. The shared retired total is published once. `jupiter.datastore.block.copied_bytes` and `.duration` report copying and operation duration by table, trigger and outcome; `datastore.maintenance.outcome` reports scheduled results. Metrics use bounded engine/table/reason/outcome dimensions, while retry logs carry keyspace and prefix identifiers. Logical `datastore.partition.size` keeps its existing meaning.

The durable log format and retention rules are unchanged. The current native cold-replay limit is 939,524,096 simultaneous live keys; allocation and available memory can constrain loads sooner. Intermediate replay occupancy can exceed the final survivor count.

To switch back to Compact, drain incoming traffic and shut down normally, allowing refresh draining, Block worker shutdown and final log flushing/upload to complete. Restart with `DataStore.BlockPartitions.Enabled: false` and `DataStore.CompactPartitionsEnabled: true`, using the same durable log storage. Confirm the selected engine in startup logs. The switch changes the in-memory representation and requires no durable-log conversion; the target host still needs enough memory to hydrate the dataset.


### Optional Block payload paging

`DataStore.BlockPartitions.PayloadPaging.Enabled` defaults to `false`. Enabling it keeps immutable Block payloads on local disk and caches requested records in memory. The storage capability is generic (`PagePayloads` internally); the production factory selects it only for Ref tables. Blob and Cid payloads remain resident. Paging requires `CompactPartitionsEnabled: true` and `BlockPartitions.Enabled: true`; all paging settings require a restart.

For a Helm canary, add this to the deployment's values:

```yaml
config:
  DataStore:
    CompactPartitionsEnabled: true
    BlockPartitions:
      Enabled: true
      PayloadPaging:
        Enabled: true
        # MaxDiskBytes: 0 # default: no serving-file ceiling
        # MaxResidentBytes: 8589934592 # default: 8 GiB retained record cache
```

The chart's `values.yaml` defaults `config.DataStore.BlockPartitions.PayloadPaging.RootDir` and `worker.config.DataStore.BlockPartitions.PayloadPaging.RootDir` to `/data/block-page-cache`. Configure worker enablement and quotas separately under `worker.config` if testing paging on workers. Ensure the path is backed by writable ordinary disk on each selected workload; workers do not mount a data volume by default. Override `RootDir` for a different mount. Outside Helm, an absolute `RootDir` is required. Keep it outside `PayloadBuffering.FilesystemTempPayloadRoot`, whose cleanup recursively removes old temporary files; do not alias it into that tree through symlinks or bind mounts.

| `PayloadPaging` setting | Default | Meaning |
|---|---|---|
| `Enabled` | `false` | Page Ref payloads for the process lifetime. |
| `UseFifoAdmission` | `false` | FIFO direct grants for shared payload reads, including foreground, comparison and replay reads; restart required. |
| `RootDir` | Empty; `/data/block-page-cache` in Helm | Dedicated serving directory on local disk. |
| `MaxDiskBytes` | `0` (unlimited) | Optional per-process hard ceiling on payload files, including file headers, retired generations and failed deletions; negative values are invalid. |
| `MaxResidentBytes` | `8589934592` (8 GiB) | Retained payload cache allowance, including an estimated per-entry overhead; zero disables caching. |
| `IdleThreshold` | `1.00:00:00` | Expire cached records after 24 hours without a foreground payload read. Capacity pressure can evict them earlier. |
| `SweepInterval` | `00:05:00` | Periodic idle-cache expiry and failed file-deletion retries; retirement also requests prompt cleanup in bounded batches. |
| `MaxConcurrentReads` | `16` | Maximum admitted file reads. |
| `MaxReadBytes` | `67108864` | In-flight read allowance, including header and possible cache copy. An oversized record runs alone and is charged at its full size. |
| `MaxQueuedReads` | `128` | Maximum additional waiting read requests; excess requests receive retryable admission errors. |

Shared payload-read admission defaults to the broadcast scheduler. Set `DataStore.BlockPartitions.PayloadPaging.UseFifoAdmission: true` to grant queued reads in FIFO order without waking unrelated waiters. Foreground and replay reads share this scheduler with unchanged byte, concurrency and outstanding-request limits. A large or oversized queue head can leave capacity idle until earlier owners drain. Construction and maintenance scratch use a separate budget and retain legacy admission so nonblocking packing and compaction are not excluded by queued construction.

For a regional canary, set `config.DataStore.BlockPartitions.PayloadPaging.UseFifoAdmission: true` (and `worker.config.DataStore.BlockPartitions.PayloadPaging.UseFifoAdmission: true` for workers), then roll all affected processes. Payload-read startup logs report the effective mode. Compare admission latency, queued/active reservations, request tails, replay and maintenance through cold hydration and representative serving load before expanding. To roll back the read scheduler alone, restore `false` and roll the affected processes; do not change admission limits or disable payload paging at the same time. Configuration reload does not switch a live budget's scheduler.

Cold hydration and rebuilds use the disk replay spool even when `DiskBackedRebuild.Enabled` is false. Its byte limits still apply. Surviving payloads are copied in bounded chunks into immutable serving files; replay history and complete serving payloads are not retained in a managed arena. Packing new writes and compacting old blocks also produce cold files. Startup trades additional disk I/O for reduced managed memory, so measure readiness duration on the intended storage.

Keys, timestamps, finalization, lengths, integrity checks and the record-defined serialized header remain resident. `DataStoreRefRecord` declares and validates its header; metadata reads deserialize that same header, so Block has no Ref-specific field layout. Complete serialized records remain on disk for full reads and integrity validation. Metadata-only Ref requests avoid payload reads unless the existing seven-day retention refresh is due. Full reads validate and load only the requested record; refreshes, scans and rebuilds do not warm the foreground cache. Exact serialized-byte comparison still controls duplicate-write suppression. The cache's idle policy does not change durable retention. Cached responses are copied outside the shared cache lock. Evicted arrays remain charged, including their entry overhead, until copying readers release them; if those charges leave insufficient room, a read succeeds without caching its payload.

Serving files are required for the current process: do not remove them as if they were disposable cache entries while it is running. Missing, truncated or corrupt payloads produce service-unavailable errors instead of missing-record responses. Retiring a payload generation requests prompt background eviction of its cached records. Cleanup notifications are coalesced and processed in bounded batches. Files remain owned while captured readers or writers use them; final release requests file cleanup, and failed deletion stays charged until a later retry. Restart reconstructs payload files from the existing durable logs and reclaims abandoned run directories. There is no on-disk format migration or reuse across restarts.

Serving files grow without a configured ceiling by default. `MaxResidentBytes` evicts cached records from memory while preserving their disk payloads for later reads; it does not limit disk usage. A positive `MaxDiskBytes` is an optional hard ceiling, not a disk-cache eviction target. Reaching it can fail hydration or rebuilds, reject direct writes, and stall pending-write packing until space is reclaimed; sustained packing failures can exhaust pending admission. Physical disk exhaustion can cause the same failures even with no configured ceiling.

Budget disk for current payload files, replacement/rebuild generations, reader-held retired files and the separate replay spool, alongside log files and temporary requests. Any configured ceiling applies per process. The 8 GiB resident cache is populated on demand; larger production working sets may benefit from a higher limit. The retained cache, pending writes, read buffers, resident metadata, response arrays and OS file cache are separate memory consumers; `MaxResidentBytes` is not a process-memory limit. `datastore.block.payload.*` metrics report disk bytes, retained payload bytes, admitted read-buffer bytes, requests, cache hits, file-read bytes/duration and read/cleanup errors. `datastore.partition.size` continues to count paged data, tagged by `datastore.table_type` and `datastore.keyspace`; it is the logical serialized-value size, not resident memory. `datastore.block.payload.cache_bytes` reports only retained cached payload arrays across the process, including retired entries and evicted arrays still held by copying readers; it excludes cache-entry overhead, partition metadata, pending/reserved writes and read buffers. `datastore.block.resident_payload_bytes` provides the comparable resident-payload count for Block partitions using the same table/keyspace labels as `datastore.partition.size`. It includes pending record payloads, resident packed blocks (including obsolete rows and reader-held retired blocks), and cached paged payload arrays until both cache ownership and copying readers release them. Rebuilds and cache eviction leave logical size unchanged unless the logical contents change. Resident bytes may exceed logical bytes during replacement or while obsolete/retired payloads are retained. The new metric excludes metadata, cache-entry overhead, construction/read buffers, response copies and OS page cache; it is not total process memory and does not cover Compact or Dictionary stores. Continue observing those separate components and process/container memory. The original cache gauge remains process-wide.

Compare readiness time, GET latency/error rate, managed heap/GC, RSS, container anonymous/file memory and disk occupancy before expanding a canary. To roll back, drain traffic, shut down normally and restart with `PayloadPaging.Enabled: false`; allow enough memory to hydrate resident payloads again.
