# Replication

## Overview

UnrealCloudDDC replicates data between regions by following a **transaction log** — an ordered record of every object written or deleted in a namespace. A replicator in the destination region reads the log from the source region and copies the referenced blobs locally.

Each region has regional object storage. With Scylla, refs, content IDs, blob locations, builds, and blocks use a metadata keyspace replicated by Scylla between datacenters; the transaction log uses a local keyspace. Jupiter's blob replicators copy payload bytes and do not replace database-level metadata replication. Blob transfers are asynchronous, so metadata can arrive before its content. See [Scylla configuration](configuration.md#scylla).

[DataStore replication](datastore.md#cross-region-replication) provides a separate path for DataStore metadata segments. Scylla remains the recommended default.

Each region must be given a globally unique identity via `Jupiter.CurrentSite`. This value is the site/region name used throughout replication (for example, as the `SourceSite` of a replicator) and must be unique across every deployment that participates in the same cluster.

**Use `Version: Blobs` for payload replication.** It fully replaces the legacy Refs strategy with a more efficient transfer path. Refs replication and its snapshot generation are deprecated and should not be used.

## Replication Modes

### Speculative Replication

In speculative replication, the destination region proactively copies every blob written in the source region, regardless of whether anyone in the destination has requested it.

**Recommended for DDC namespaces.**

DDC data (shaders, meshes, animations) can always be rebuilt locally if missing — but rebuilding is expensive. Proactively replicating means data is already present when a user requests it, avoiding both the rebuild cost and the latency of fetching from a remote region.

```yaml
Replication:
  Enabled: true
  Replicators:
    - ReplicatorName: us-east-to-eu-west
      Version: Blobs
      NamespaceToReplicate: my-studio.ddc
      ConnectionString: "https://us-east-internal-endpoint"
```

### Idle blob downloads

`Replication.Replicators[].BlobReadIdleTimeout` limits each pending response body read for `Version: Blobs`; the default is `00:02:00`. Downloads can take longer overall as long as reads keep completing. Every multipart response has its own deadline. Set it to `null` to disable it; otherwise use a duration from 1 through 4,294,967,294 milliseconds. Changes require restarting or replacing the replicator. In Helm, set this field on the entry under `config.Replication.Replicators` or `worker.config.Replication.Replicators`; omit it for the default, or specify `null` to disable it.

An idle read cancels the current bucket, waits for its operations to finish, and leaves its checkpoint unchanged. The existing scheduler retries on a later poll. The warning includes the blob, source, time bucket, range and received bytes; `blob-replication.download-idle-timeouts` counts these failures by replicator and namespace. This deadline covers response body reads, not destination uploads, local writes or replication-log writes.

### On-Demand Replication

In on-demand replication, blobs are only fetched from a remote region when a local user actually requests them. If the blob is not found locally, the service looks it up in the **blob index** to discover which peer regions hold a copy, then fetches it from the peer with the lowest measured latency. There is no single "configured remote region" for on-demand replication — any peer region that holds the blob can serve it, and attempts a fetch from the closest candidate. A remote `404` allows another candidate to be tried, but an HTTP/network failure can terminate the fetch; unreachable regions are not guaranteed to be skipped.

**Recommended as a fallback for builds namespaces. Do not enable on-demand replication for namespaces serving DDC data**: the added request latency is not worth the remote fetch. Keep their namespace policy `OnDemandReplication: false` and use background blob replication instead.

On-demand replication is gated by **two** settings, both of which must be enabled for a request to trigger a fetch:

- `UnrealCloudDDC.EnableOnDemandReplication` — global switch, **default `true`**.
- `Namespaces.Policies.<namespace>.OnDemandReplication` — per-namespace switch, **default `false`**.

Because the per-namespace setting defaults to off, on-demand replication is effectively opt-in per namespace even though the global switch is on by default:

```yaml
Namespaces:
  Policies:
    my-game.builds.main.win64:
      OnDemandReplication: true
```

Configure cross-region endpoints with `Cluster.Peers`, using names that match `Jupiter.CurrentSite`:

```yaml
Cluster:
  Peers:
    - Name: region-a
      FullName: Region A
      Endpoints:
        - Url: https://region-a-internal.example.com
          IsInternal: true
    - Name: region-b
      FullName: Region B
      Endpoints:
        - Url: https://region-b-internal.example.com
          IsInternal: true
```

Use the same peer catalog on both regions. In Helm it lives under `global.cluster`. Keep the endpoint suitable for service-to-service traffic first: `SourceSite` resolution uses the first configured endpoint. Ensure those URLs are reachable from the other regions and grant the outbound service identity access. Same-region pod discovery uses `ServiceDiscovery` instead; see [Operations](operations.md#peer-discovery). Direct DataStore blob indexing reports local presence only, so retain Scylla/Galileo indexing for on-demand region discovery.

### Combining Both Modes

For builds, it is common to use speculative replication as the primary mechanism and on-demand replication as a fallback. Unlike DDC data, build artifacts cannot be reconstructed locally — if speculative replication has not yet copied a blob when a user requests it, on-demand replication allows the request to succeed by fetching from a peer region that already holds it.

```yaml
Replication:
  Enabled: true
  Replicators:
    - ReplicatorName: us-east-to-eu-west-builds
      Version: Blobs
      NamespaceToReplicate: my-game.builds.main.win64
      ConnectionString: "https://us-east-internal-endpoint"

Namespaces:
  Policies:
    my-game.builds.main.win64:
      OnDemandReplication: true   # fallback if speculative hasn't caught up
```

## Configuration

### Replicator Settings

Replication is disabled by default (`Replication.Enabled` defaults to `false`). Each replicator entry defines a one-directional replication relationship, pulling from one source region into this region. Blobs and the legacy Refs strategy are namespace-scoped; DataStore selects configured namespaces (including wildcard/exclusion lists) and their metadata storage pools.

```yaml
Replication:
  Enabled: true
  Replicators:
    - ReplicatorName: "us-east-to-eu-west-ddc"   # unique name within the cluster, used for state tracking
      NamespaceToReplicate: my-studio.ddc
      ConnectionString: "https://us-east-internal-endpoint"
      Version: Blobs
```

Key replicator fields:

| Setting | Default | Description |
|---|---|---|
| `ReplicatorName` | (required) | Unique name for this replicator within the cluster. Used as the key for persisting replication state. |
| `NamespaceToReplicate` | (required unless a DataStore list is supplied) | Concrete namespace on source and destination. DataStore Ref discovery selects this namespace; CID discovery selects its entire storage pool. |
| `NamespacesToReplicate` | (none) | DataStore-only namespace selectors, instead of the singular setting: `*` matches named destination policies and leading `!` excludes matches, regardless of order. Membership changes require restart. A pool replicates in full if any selected namespace uses it; see [DataStore replication](datastore.md#cross-region-replication). |
| `ConnectionString` | (required unless using `SourceSite`) | URL of the source region's internal endpoint; alternatively use `SourceSite` with `Cluster.Peers`. |
| `SourceSite` | (none) | Optional `CurrentSite` name of the source peer. |
| `Version` | `Refs` | The compiled default is legacy. Set `Blobs` explicitly for payload replication; see [Replication Strategies](#replication-strategies). |
| `DataStoreMaxParallelReplicationsPerJob` | `null` | Opts DataStore jobs into lending idle capacity within this replicator; a positive value caps each job at the greater of this value and its fixed share, bounded by the total `MaxParallelReplications` budget. |
| `SkipSnapshot` | `false` | Legacy Refs option. Has no effect on the recommended Blobs strategy; leave snapshot generation disabled. |

Multiple replicators can be defined to replicate multiple namespaces or to replicate from multiple source regions. For DataStore namespaces sharing a source and settings, prefer one `NamespacesToReplicate` configuration so CID pool work is shared.

In Helm values, set `DataStoreMaxParallelReplicationsPerJob` on the selected entry under `worker.config.Replication.Replicators` for a separate worker, or `config.Replication.Replicators` when replication runs in the API service. Both ConfigMaps preserve an explicit value; omit it or set it to `null` to leave lending disabled.

DataStore capacity lending is disabled when `DataStoreMaxParallelReplicationsPerJob` is unset or `null`. For a conservative experiment, retain `MaxParallelReplications: 256` and set `DataStoreMaxParallelReplicationsPerJob: 8` on the selected DataStore replicator, then restart the worker. With 50 physical jobs and six backlogged jobs whose fixed shares total 32, those six can use up to 48 slots while other jobs are idle. Eight is an initial experiment, not a measured optimum. Remove the per-job setting (or set it to `null`) and restart to restore fixed shares; receipts and checkpoints need no migration. Zero and negative ceilings are invalid, and the total budget must still provide at least one worker for every physical job. A CID pool counts once regardless of its namespace aliases. Regional values are unchanged by this feature.

Each job retains its fixed share as a service entitlement. Waiting jobs below their shares receive capacity in round-robin order before borrowing jobs; within a job, lanes wait in arrival order. Capacity is returned after inventory collection and after each complete segment, so a long partition yields without restarting discovery or completing its traversal. A newly waiting job below its share receives a turn within at most the physical job count in subsequent grants. This bounds scheduling turns, not elapsed time: a slow download, import, or existing partition-lock wait keeps its slot until completion, timeout where applicable, or cancellation. Imports are not canceled to reclaim capacity. Separate configured replicators have independent budgets.

At most the effective per-job limit of partition lanes and capacity requests exist per job. Before fetching an inventory, a lane acquires separate inventory admission, held until its partition finishes. Each job retains admission for its fixed share, and all jobs together may borrow at most one additional `MaxParallelReplications` budget of inventories. This caps retained inventories at twice the total budget while allowing returning jobs to fetch their reserved share. Lanes waiting for inventory admission hold no inventory; lanes waiting for segment processing hold no downloaded segment or Merge buffer. Individual inventory sizes remain governed by the existing replication protocol, so this count limit is not a byte limit. Active inventory and segment operations together still never exceed `MaxParallelReplications`.

Segment downloads apply the HTTP client timeout through response-body reads, the final EOF check and transport retries; a timeout releases capacity and leaves the failed prefix for the next pass. Pass cancellation is propagated as cancellation rather than a timeout.

When lending is enabled, `datastore-replication.capacity.active`, `.waiting`, and `.borrowed` report leased slots, waiting lanes, and slots above fixed shares. `datastore-replication.capacity.wait.duration` records acquisition latency in seconds, including uncontended acquisitions. These use `replicator`, physical owner `namespace`, and `datastore.table_type` labels. Discovery passes are excluded from active slots. `datastore-replication.inventories.active`, `.waiting`, `.borrowed` and `.wait.duration` report the separate retained-inventory admission pool with the same labels. Compare these with completed segments/traversals and Merge outcomes, CPU, request latency, memory, temporary disk, and failures before widening a pilot.

For DataStore, `NamespacesToReplicate: ["*", "!*.user-builds", "!*.temp-builds"]` selects named destination namespace policies except those suffixes across all projects. **CID still replicates each whole pool needed by any included namespace**, including mappings belonging only to excluded namespaces; excluded-only pools are skipped. Suffix exclusions do not match names such as `fortnite.user-builds.archive`. The fallback policy `*` and internal namespace are not expanded; explicitly list fallback-only/source-only namespaces. An exclusion-only or empty resolved selection fails startup, as does a worker budget smaller than the resolved job count. Quote selectors in YAML, restart after policy/selector changes, and leave Blobs replication configured separately. See the [full selection contract](datastore.md#wildcard-selection-and-cid-pools).


Credentials used when connecting to the source region are configured globally via the `ServiceCredentials` section (not per replicator):

```yaml
ServiceCredentials:
  OAuthLoginUrl: "https://your-oidc-provider/oauth2/token"
  OAuthClientId: "my-client-id"
  OAuthClientSecret: "my-client-secret"
  OAuthScope: "cache_access"      # default
```

`ServiceCredentials` describes the **outbound** OAuth client credentials this instance uses when it calls another service (such as the source region during replication). Alternatively, set a static `AccessToken` instead of the OAuth fields. See [Authentication](authentication.md) for the full set of fields.

### Replication Strategies

The `Version` field selects the replication strategy:

| Strategy | Recommendation | Behavior |
|---|---|---|
| `Blobs` | **Recommended for payload replication.** Fully replaces Refs more efficiently. | Follows the blob transaction log and copies payloads directly, avoiding ref dependency walks. |
| `Refs` | **Legacy; do not use.** | Walks the ref transaction log and resolves dependencies. It remains the compiled default, so set `Version: Blobs` explicitly. |
| `DataStore` | Use alongside Blobs when replicating DataStore metadata. | Copies retained Ref/Cid segments separately from payloads; see [DataStore replication](datastore.md#cross-region-replication). |

```yaml
Replication:
  Enabled: true
  Replicators:
    - ReplicatorName: us-east-to-eu-west-ddc
      NamespaceToReplicate: my-studio.ddc
      ConnectionString: "https://us-east-internal-endpoint"
      Version: Blobs
```

### History Window and Recovery

Blob replication has a **seven-day history window by default**. A region that falls more than seven days behind will miss blobs submitted outside that window. Older cache data is generally no longer relevant, so ongoing blob replication is preferred over recovering the full historical dataset. This window limits discovery of past uploads; it does not itself delete payloads already present in object storage.

The source's Scylla replication-log retention defaults to seven days. The equivalent explicit application settings are:

```yaml
Scylla:
  ReplicationLogTimeToLive: "7.00:00:00"

Snapshot:
  Enabled: false
```

In Helm, the retention setting belongs under both `config.Scylla` and `worker.config.Scylla`. Keep `worker.config.Snapshot.Enabled: false` if the worker has snapshot settings.

A new Blobs replicator, or one whose cursor has expired, starts **seven days back**. Preserve replication state and monitor lag before it reaches the history limit. Resetting the cursor does not backfill older uploads. If you change log retention, it affects new log entries and does not restore expired events; it also does not change the fixed seven-day startup/reset lookback.

**Refs snapshot generation is deprecated, has known issues, and should not be enabled.** Use Blobs replication instead. `SkipSnapshot` is a legacy Refs setting and does not change Blobs history. The current chart's handling of that flag is irrelevant when `Version: Blobs` is selected.

For retained builds or symbols that must remain retrievable beyond the available history, preserve their existing object-store content or copies in surviving regions. Recovery of required older payloads needs a separate verified transfer path; deprecated snapshots are not the recommended recovery mechanism. DataStore replication can enumerate retained Ref/Cid segments, but those segments do not contain the payload blobs.

### Poll Cadence and Throughput

`Replication.ReplicationPollFrequencySeconds` controls how often the replicator polls the source for new events. The default is `60` seconds and the minimum allowed value is `15`.

```yaml
Replication:
  Enabled: true
  ReplicationPollFrequencySeconds: 60   # default; minimum 15
  Replicators:
    - ReplicatorName: us-east-to-eu-west-ddc
      Version: Blobs
      NamespaceToReplicate: my-studio.ddc
      ConnectionString: "https://us-east-internal-endpoint"
```

Tune Blobs throughput with `MaxParallelReplications` (default `64`) and monitor replication lag, network traffic, and object-store throughput. `PageSize` belongs to the legacy Refs paging path; it does not tune Blobs replication. See [Configuration](configuration.md).

### Recommended Topology: Hub-and-Spoke

While replication can be configured in any topology, a **hub-and-spoke pattern** is generally recommended. One region — typically where CI runs — is designated as the hub, and all other regions replicate from it.

When CI produces most writes, direct pulls from its region reduce the number of replication relationships, duplicate reads, and operational cost. A full mesh also provides direct CI-to-region paths; it does not inherently add a hop. If clients write on spokes, configure how those writes reach the hub and other spokes, or accept that they remain local. On-demand fallback may be used for builds, but should stay disabled for DDC.

This is not a strict requirement — any topology that satisfies your latency and redundancy needs is valid — and the choice should account for write locations, traffic cost, and regional outages.

### Full Multi-Region Example

A two-region setup where each region replicates DDC data from the other:

**Region A configuration:**
```yaml
Jupiter:
  CurrentSite: region-a

Scylla:
  ReplicationLogTimeToLive: "7.00:00:00"

Snapshot:
  Enabled: false

GC:
  LastAccessCutoff: "14.00:00:00"

Replication:
  Enabled: true
  Replicators:
    - ReplicatorName: region-b-to-a-ddc
      Version: Blobs
      NamespaceToReplicate: my-studio.ddc
      ConnectionString: "https://region-b-internal-endpoint"

Namespaces:
  Policies:
    my-studio.ddc:
      OnDemandReplication: false
      StoragePool: "my-studio"
      GcMethod: LastAccess
      IsPublicNamespace: true
```

**Region B configuration:**
```yaml
Jupiter:
  CurrentSite: region-b

Scylla:
  ReplicationLogTimeToLive: "7.00:00:00"

Snapshot:
  Enabled: false

GC:
  LastAccessCutoff: "14.00:00:00"

Replication:
  Enabled: true
  Replicators:
    - ReplicatorName: region-a-to-b-ddc
      Version: Blobs
      NamespaceToReplicate: my-studio.ddc
      ConnectionString: "https://region-a-internal-endpoint"

Namespaces:
  Policies:
    my-studio.ddc:
      OnDemandReplication: false
      StoragePool: "my-studio"
      GcMethod: LastAccess
      IsPublicNamespace: true
```

`LastAccessCutoff` is a single global setting under the top-level `GC:` section — it is not a per-namespace policy key. See [Garbage Collection](garbage-collection.md).

## Deletes

`GC.WriteDeleteToReplicationLog: true` records cleanup deletes, but the current Refs and Blobs replicators **skip deleted events**. It does not cause remote payload deletion. Scylla metadata deletion propagates through the shared database; regional orphan cleanup removes unneeded payloads according to its own settings. DataStore has separate segment retention and Galileo deletion limitations described in the [DataStore guide](datastore.md#retention-refresh-and-rebuilds).

## Authentication for Replication

The replicating instance connects to the source region's **internal port** and requires a token with the following permissions on the replicated namespace:

- `ReadTransactionLog`
- `ReadObject`

This token is supplied by the `ServiceCredentials` section described above. Since replication runs machine-to-machine, OIDC client credentials (`OAuthLoginUrl` / `OAuthClientId` / `OAuthClientSecret` / `OAuthScope`) are the recommended approach; a static `AccessToken` is also supported.

DataStore segment endpoints instead require a global `ReadTransactionLog` grant through `Auth.Acls`, independent of `UseLegacyConfiguration`; see [DataStore authorization](datastore.md#cross-region-replication).

See [Authentication](authentication.md) for how to configure cross-region credentials.

## Internal Replication APIs

Replication is driven by two API groups that are served on the **internal port only** (they are protected by an internal-API filter). **Never expose these endpoints to the public internet.** They are used by replicators to read the transaction log, and by operators to inspect or reset replicator state.

### Replication-Log Enumeration API

Route prefix `api/v1/replication-log`. The Blobs strategy reads the blob log here. Refs incremental and snapshot routes are retained for legacy compatibility; snapshot generation is deprecated and has known issues.

| Method | Path | Required ACL action | Purpose |
|---|---|---|---|
| `GET` | `snapshots/{ns}` | `ReadTransactionLog` | Deprecated Refs snapshot listing. |
| `POST` | `snapshots/{ns}/create` | `WriteTransactionLog` | Deprecated snapshot generation; do not use. |
| `GET` | `incremental/{ns}` | `ReadTransactionLog` | Legacy Refs transaction-log events; use Blobs instead. |
| `GET` | `blobs/{ns}/{replicationBucket}` | `ReadTransactionLog` | Read the blob transaction log for a replication bucket. |

### Replicator-State Control API

Route prefix `api/v1/g`. This API inspects and manipulates the persisted state of the replicators running on this instance — useful for diagnosing or resetting a replicator that has become stuck.

| Method | Path | Required ACL action | Purpose |
|---|---|---|---|
| `GET` | `{ns}` | `ReadTransactionLog` | Return the current state of every replicator for the namespace (offset, generation, last bucket/event, last run time, count of running replications). |
| `POST` | `{ns}/{replicatorName}/{offset}` | `WriteTransactionLog` | Set a replicator's blob-log offset (used by the `Blobs` strategy). |
| `POST` | `refs/{ns}/{replicatorName}` | `WriteTransactionLog` | Set a legacy Refs replicator's position (`LastBucket` / `LastEvent`). |
| `DELETE` | `{ns}` | `WriteTransactionLog` | Reset persisted state; Blobs resumes using its startup lookback, which can skip older events. See [History Window and Recovery](#history-window-and-recovery). |

## Monitoring Replication

Replication metrics are exported through OTLP; see [Operations](operations.md#metrics-and-observability).

| Instrument | Interpretation |
|---|---|
| `replication.active` | Legacy Refs measurements; not used by Blobs. |
| `blob-replication.active`, `blob-replication.attempts` | Blob transfer activity and attempts. Activity alone does not establish successful catch-up. |
| `blob-replication.queue-length` | Distance in replication time buckets, not seconds or an event count. |
| `datastore-replication.completed` | Successful metadata-segment completion counter for Merge and Seed, tagged by `replicator` and `namespace`; use its rate for segments per second. Skips and failures are excluded. |
| `datastore-replication.attempts` | Replicator heartbeats and segment visits, including skips; does not measure successful throughput or lag. |
| `datastore-replication.oldest-outstanding-age` | Oldest known unresolved segment age in seconds; partial until inventory coverage reaches 1. |
| `datastore-replication.inventory-coverage`, `datastore-replication.inventory-age` | Fraction of discovered partitions examined in the sweep, and age in seconds of the oldest discovery/listing backing the view. Use both to assess lag; missing lag is unknown, not zero. |

The DataStore gauges are tagged by `replicator`, `namespace`, and `datastore.table_type` and reuse the existing replication loop. They describe retained, published segments; see [DataStore metrics](datastore.md#observability-and-routine-operation) for coverage, freshness, and retention limitations.

Inspect each named replicator through the [state API](#replicator-state-control-api), compare its last processed bucket/event with the source and current time, and correlate stalls with transfer errors. For DataStore, the saved high-water mark does not limit the next pass; every retained segment is considered again. Test actual refs and payloads in the destination before declaring recovery complete.

The health endpoints are static and do not reflect replication progress. For region replacement and older payload recovery, see [Operations](operations.md#region-recovery).
