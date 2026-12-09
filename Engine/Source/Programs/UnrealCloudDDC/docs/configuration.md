# Configuration Reference

This page is a reference for the configuration sections an operator sets when self-hosting UnrealCloudDDC. Each section lists its purpose, the key properties, and the **compiled-in defaults** (read directly from the settings classes in source).

For task-focused guidance, see the topic pages: [Storage Backends](storage-backends.md), [Namespaces](namespaces.md), [Authentication](authentication.md), [Garbage Collection](garbage-collection.md), and [Replication](replication.md).

## How Configuration Is Loaded

UnrealCloudDDC builds its configuration from several sources. Later sources override earlier ones, so the last source that sets a given key wins:

1. `appsettings.json` — **required**. The shipped file is nearly empty (it only sets `AllowedHosts`). It is *not* where the defaults live.
2. `appsettings.<env>.json` — optional. `<env>` comes from the `ASPNETCORE_ENVIRONMENT` environment variable (default `Production`).
3. `appsettings.<mode>.yaml` — optional. `<mode>` comes from the `JUPITER_MODE` environment variable (default `DefaultMode`). This is the main file operators edit. Example modes shipped in the source tree include `Cache`.
4. `<configRoot>/appsettings.Local.yaml` — optional, reloaded on change. `configRoot` is `/config` on Linux and `<currentDirectory>/config` on Windows.
5. Environment variables.

> **There is no `--Preset` command-line flag.** Profiles are selected entirely through the `JUPITER_MODE` and `ASPNETCORE_ENVIRONMENT` environment variables as described above.

Because `appsettings.json` ships almost empty, the **real defaults are compiled into the settings classes** in the application. The tables on this page list those compiled defaults. Anything you do not set falls back to the compiled default, not to a value in a shipped config file.

The examples below use YAML, since the `appsettings.<mode>.yaml` file is the usual place to put operator configuration.

### Secret Reference Syntax

Sensitive values (connection strings, client secrets, access tokens) can be stored in a secret manager and referenced from configuration instead of being written inline. The conventional syntax is:

| Syntax | Resolves to |
|---|---|
| `aws!<arn>\|<value>` | A value pulled from AWS Secrets Manager at the given ARN |
| `akv!<vault>\|<secret>` | A value pulled from an Azure Key Vault |

For AWS, `aws!<arn>` returns the entire secret string; adding `|<value>` selects a string field from a JSON secret. For Azure, the vault and secret names are both required. These formats are implemented by `Jupiter.Common/Implementation/SecretResolver.cs`.

Resolution is explicit in each consumer, not a general configuration substitution. Supported fields include `Scylla.ConnectionString`, `Redis.ConnectionString`, Azure connection strings, and outbound `ServiceCredentials.OAuthClientId`, `OAuthClientSecret`, and `AccessToken`. Grant the service identity access to the referenced secret store.

## Jupiter

Service identity and the HTTP listener ports. Bound from the `Jupiter` section.

| Key | Default | Purpose |
|---|---|---|
| `CurrentSite` | *(required)* | Name of this site/region. **Must be globally unique across all of your deployments** — it is used as the region/site identity for replication. |
| `PublicApiPorts` | `[80]` | Ports that host **only** public namespaces. |
| `CorpApiPorts` | `[8008]` | Ports that host public **and** private namespaces. |
| `InternalApiPorts` | `[8080]` | Ports that host public and private namespaces plus internal/service endpoints. |
| `HostSwaggerDocumentation` | `true` | Serve the Swagger/OpenAPI documentation UI. |
| `DisableHealthChecks` | `false` | Disable the health-check endpoints. |
| `UseRequestLogging` | `false` | Echo every request to the log (usually better done on the load balancer). |
| `UseDomainSockets` | `false` | Create Unix domain sockets for inter-process communication. |
| `DomainSocketsRoot` | `/tmp/sockets` | Directory where domain sockets are created. |
| `ChmodDomainSockets` | `false` | `chmod` the sockets so any user can access them. |
| `PendingConnectionMax` | *(unset)* | Override the max number of queued TCP connections. |
| `ShowPII` | `false` | Unhide potentially personal information in logs. |

```yaml
Jupiter:
  CurrentSite: "us-east"          # required, globally unique
  PublicApiPorts: [80]
  CorpApiPorts: [8008]
  InternalApiPorts: [8080]
```

See [Authentication](authentication.md) for what each port tier exposes.

## UnrealCloudDDC

The top-level service section that selects which backend implementations to use and tunes core behaviour. Bound from the `UnrealCloudDDC` section.

### Implementation selectors

| Key | Default | Valid values |
|---|---|---|
| `StorageImplementations` | `[Memory]` | `S3`, `Azure`, `FileSystem`, `Memory`, `Relay`, `Peer` (an ordered, layered list) |
| `ReferencesDbImplementation` | `Memory` | `Memory`, `Scylla`, `Mongo`, `Cache`, `Galileo`, `DataStore` |
| `ReplicationLogWriterImplementation` | `Memory` | `Memory`, `Scylla`, `Mongo` |
| `ContentIdStoreImplementation` | `Memory` | `Memory`, `Scylla`, `Mongo`, `Cache`, `DataStore`, `Galileo` |
| `BlobIndexImplementation` | `Memory` | `Memory`, `Scylla`, `Mongo`, `Cache`, `DataStore`, `Galileo` |
| `BuildStoreImplementation` | `Memory` | `Memory`, `Scylla` |
| `LeaderElectionImplementation` | `Static` | `Static`, `Kubernetes`, `Disabled` |
| `ServiceDiscoveryImplementation` | `Static` | `Static`, `Kubernetes` |
| `EventImplementation` | `Local` | `Local`, `Redis` |
| `DataStoreImplementation` | `Filesystem` | `Filesystem`, `Redis` |

`Peer` is experimental and should not be used. MongoDB metadata backends have known performance issues that are not being actively addressed; Scylla remains the recommended default.

`StorageImplementations` is an ordered list. On read, layers are checked in order; on write, data is written to all of them. See [Storage Backends](storage-backends.md) for layering details.

### Behaviour tuning

| Key | Default | Purpose |
|---|---|---|
| `EnableOnDemandReplication` | `true` | Global gate for remote fetches on local misses. Keep the namespace-level opt-in disabled for DDC; it may be enabled for builds. |
| `EnableLastAccessTracking` | `true` | Record when refs are read (required for `LastAccess` GC). |
| `UseLastAccessBackgroundService` | `true` | Use the serialized background worker; `false` selects the legacy timer service. Requires restart. |
| `LastAccessRollupFrequencySeconds` | `900` | Rollup interval, 1–86,400 seconds. The background worker waits for the previous rollup to complete before starting another. |
| `LastAccessWriteDelayMs` | `1` | Background worker: base pause after each attempted last-access write, 1–1,000 ms. |
| `LastAccessMaxWriteDelayMs` | `10` | Background worker: maximum pause after database failures, 1–1,000 ms and at least the base delay. |
| `EnableInlineSmallBlobs` | `true` | Store small blobs inline with the ref instead of in the blob store. |
| `InlineBlobMaxSize` | `32768` | Max size in bytes (32 KB) of a blob that is inlined with the ref. |
| `MaxSingleBlobSize` | *(unset)* | When set, blobs larger than this are partitioned; unset disables partitioning. |
| `EnableBucketStatsTracking` | `false` | Track per-bucket statistics. |
| `RemoveReferencesOnBlobDeletion` | `true` | Remove incoming blob references when a blob is deleted. |
| `RefFinalizeResolveMaxParallel` | *(processor count)* | Parallelism for resolving a ref's dependencies during finalize. |

```yaml
UnrealCloudDDC:
  StorageImplementations:
    - Filesystem
    - S3
  ReferencesDbImplementation: Scylla
  ReplicationLogWriterImplementation: Scylla
  ContentIdStoreImplementation: Scylla
  BlobIndexImplementation: Scylla
  BuildStoreImplementation: Scylla
  LeaderElectionImplementation: Kubernetes
```

### Best-effort last-access tracking

Reference reads coalesce observations in the existing in-memory dictionary. They never wait for a database update. Admission and dispatch both require global tracking, namespace `LastAccessTracking`, and an effective `LastAccess` GC policy; an unset namespace `GcMethod` uses `GC.DefaultGCPolicy`. `doLastAccessTracking=false` still suppresses tracking.

By default (`UseLastAccessBackgroundService=true`), one background worker swaps and processes one dictionary snapshot at a time. Rollups never overlap, even when processing exceeds the configured interval; the next snapshot starts immediately after a slow rollup completes. Touches received during processing go into the active dictionary for the next rollup. There is no pending-key cap, overflow dropping, lease state, or application retry. A failed or missing-reference update does not prevent the rest of the snapshot from progressing.

Each attempted write is followed by a configurable pause, initially 1 ms. Cassandra/Scylla driver errors and backend timeouts (including wrapped errors) double the pause up to the configured maximum, initially 10 ms. Each successful write reduces it by 1 ms toward the base. Missing references and unrelated errors leave the delay unchanged; skipped namespaces do not incur a write delay. Setting the base and maximum equal disables adaptation. These are inter-record pauses, so actual throughput also depends on database latency and timer scheduling; a 1 ms pause permits roughly 1,000 logical attempts/s per pod before those costs. Driver retries and optional legacy-field writes can generate additional database traffic. Settings take effect at startup.

When using the background worker, queued work is abandoned on shutdown without a final flush or extra grace period. An issued operation may finish after shutdown if its backend ignores cancellation. Observation timestamps are captured as atomic UTC ticks and converted to local `DateTime` at the existing store boundary for cleanup and serialization compatibility. Racing local writers may overwrite each other's observations; setters also remain non-monotonic across pods.

Set `UseLastAccessBackgroundService=false` and restart to fall back to the legacy timer service. It retains its fixed 10 ms pause after successful writes and final shutdown flush; the adaptive delay settings do not apply. Its timer callbacks can overlap when processing exceeds the rollup interval. The flag is retained while the background worker is being exercised. Both services use the same tracker and eligibility policy.

Metrics use the `last_access` prefix: `cached_keys` (distinct keys awaiting the next snapshot), `processing_records` (remaining snapshot records, including the current attempt/delay), `coordinators`, `active_operations` (logical store calls), `write_delay` (ms), `attempts`, `writes` (success/missing/failure/skipped/abandoned), and `write_lag`, `backend_duration`, `processing_duration` (seconds). `cached_keys` is available with either service; the remaining metrics and rate-limited error summaries belong to the background worker. A key touched during processing can appear in both key/record gauges. Derive attempted and successful write rates from the counters. Error summaries are limited to one per minute. Monitor backlog, write lag, process memory and Scylla health together: caching is unbounded and the delay adapts to errors, not backlog size.

Compare database traffic, API latency, backlog and memory over representative rollup windows when tuning the delay across pods.

## Auth

Authentication and authorization. Bound from the `Auth` section. See [Authentication](authentication.md) for full guidance.

| Key | Default | Purpose |
|---|---|---|
| `Enabled` | `true` | Switch for authentication. Disabling is for local use only. |
| `DefaultScheme` | `Bearer` | Name of the scheme used by default. Must exist in `Schemes`. |
| `Schemes` | `{}` | Map of scheme name to scheme configuration (see below). At least one scheme is required when `Enabled` is `true`. |
| `Policies` | `[]` | ACL policies for access control. |
| `Acls` | `[]` | Legacy top-level grants. DataStore segment endpoints read these directly, independent of `UseLegacyConfiguration`; see [global grants](authentication.md#global-datastore-replication-grants). |
| `RequireAcls` | `false` | Require ACLs even when auth is disabled (testing). |
| `RemapNameClaim` | `true` | Remap the name claim to the name-identifier claim (required for Okta). |
| `UseLegacyConfiguration` | `false` | Include legacy namespace/root ACLs alongside `Auth.Policies` for scope-based authorization. |

Each entry under `Schemes` has these keys:

| Scheme key | Default | Purpose |
|---|---|---|
| `Implementation` | `JWTBearer` | One of `JWTBearer`, `Okta`, `ServiceAccount`. |
| `JwtAuthority` | `""` | URL of your identity provider (required for `JWTBearer`). |
| `JwtAudience` | `""` | Expected token audience (required for `JWTBearer` and `Okta`). |
| `OktaDomain` | `""` | Okta server URL (required for `Okta`). |
| `OktaAuthorizationServerId` | *(Okta default)* | Okta authorization server id. |
| `AllowedNamespaces` | `[]` | Namespaces this scheme may grant access to; empty means all. |
| `NameClaim` | `""` | Token claim that holds the user's name, for example `preferred_username`. It is the user the audit log records. Empty keeps the default; for `Okta`, `RemapNameClaim` decides. |

```yaml
Auth:
  Enabled: true
  DefaultScheme: Bearer
  Schemes:
    Bearer:
      Implementation: JWTBearer
      JwtAuthority: "https://your-oidc-provider"
      JwtAudience: "unreal-cloud-ddc"
```

## Namespaces.Policies

Per-namespace policy: storage pool, GC method, visibility, and access control. Bound from the `Namespaces` section, under `Policies.<namespace>`. See [Namespaces](namespaces.md).

| Policy key | Default | Purpose |
|---|---|---|
| `StoragePool` | `""` | Named storage pool this namespace's blobs are written to. |
| `GcMethod` | *(unset)* | One of `None`, `LastAccess`, `TTL`, `Always`. The cleanup service falls back to `GC.DefaultGCPolicy`; Scylla/Mongo writers fall back to `LastAccess`. Set `TTL` explicitly when TTL is required. |
| `DefaultTTL` | `14.00:00:00` | Default time-to-live (14 days) for refs when `GcMethod` is `TTL`. Applied at write time; not overridable per ref on write — a build's TTL can only be changed afterwards via the builds `updateTTL` endpoint (requires `UpdateBuildTtl`). |
| `IsPublicNamespace` | `true` | When `false`, the namespace is not accessible on the public port. |
| `OnDemandReplication` | `false` | Fetch missing blobs from a remote region on a local miss. Keep false for namespaces serving DDC data because the added latency is not worthwhile. |
| `LastAccessTracking` | `true` | Record reads for this namespace. |
| `Acls` | `[]` | ACL entries granting actions to claims. |
| `FallbackNamespace` | *(unset)* | Namespace to fall back to on a miss. |
| `MaxFilesystemStorageBytes` | *(unset)* | Per-namespace filesystem quota (requires `Filesystem.PerNamespaceGC`). |
| `AllowOverwritesOfRefs` | `true` | Allow an existing ref to be overwritten. |
| `AllowRedirectUris` | `false` | Allow redirect URIs to be returned for blob reads. |
| `DehydrationIdleThreshold` | `00:30:00` | How long (30 min) a DataStore ref partition of this namespace must be idle before it is dehydrated — evicted from memory, and lazily reloaded from the segment logs on the next access. Only applies when `DataStore.DehydrationEnabled` is set. Zero never dehydrates this namespace. |
| `SpeculativelyHydrateOnStartup` | `false` | Hydrate every DataStore ref partition (one per bucket) of this namespace during startup instead of lazily on the first request that touches each bucket. Implies the namespace is never dehydrated. See [Operations](operations.md) — startup takes longer, so the Kubernetes startup probe budget has to cover it. |

> `LastAccessCutoff` is **not** a namespace-policy key. It is a single global setting under the top-level `GC` section (see below).

```yaml
Namespaces:
  Policies:
    my-studio.ddc:
      OnDemandReplication: false
      StoragePool: "my-studio"
      GcMethod: LastAccess
      IsPublicNamespace: true
    my-game.builds.main.win64:
      StoragePool: "my-studio"
      GcMethod: TTL
      DefaultTTL: "14.00:00:00"
      OnDemandReplication: true
```

## Scylla

ScyllaDB / Cassandra metadata backend. Bound from the `Scylla` section.

| Key | Default | Purpose |
|---|---|---|
| `ConnectionString` | `Contact Points=localhost,scylla;Default Keyspace=jupiter` | Cassandra driver connection string. |
| `LocalDatacenterName` | *(required)* | Datacenter the load-balancing policy sticks to; must match your cluster's datacenter name. |
| `LocalKeyspaceSuffix` | *(required)* | Suffix appended to keyspace names to make them region-unique. |
| `KeyspaceReplicationStrategy` | *(unset)* | Cassandra replication map used when creating the shared metadata keyspace. Configure all participating datacenters. |
| `LocalKeyspaceReplicationStrategy` | *(unset)* | Replication map used when creating this region's transaction-log keyspace. Configure only the local datacenter. |
| `MaxConnectionForLocalHost` | `8` | Max connections opened (max Scylla nodes connected to). |
| `MaxRequestsPerConnection` | `4096` | Max in-flight requests per connection before a new connection is used. |
| `DefaultConsistencyLevel` | `LocalOne` | Consistency level for requests. |
| `ReplicationLogTimeToLive` | `7.00:00:00` | Replication-log retention (seven days). Blobs also starts/resets seven days back; older uploads will be missed after the history expires. See [history and recovery](replication.md#history-window-and-recovery). |
| `UseSSL` | `true` | Use SSL. Only relevant for AWS Keyspaces / Cosmos DB. |
| `UseAWSKeyspace` | `false` | Adjust requests for AWS Keyspaces (managed Cassandra). |
| `UseAzureCosmosDB` | `false` | Use the Azure Cosmos DB Cassandra API. |
| `ReadTimeout` | `-1` | Read timeout in ms; `-1` uses the driver default, `0` disables timeouts. |
| `MaxSnapshotsPerNamespace` | `10` | Legacy snapshot retention limit. Snapshot generation is deprecated and should remain disabled. |
| `AvoidSchemaChanges` | `false` | Disable any schema modifications made by UnrealCloudDDC. |

```yaml
Scylla:
  ReplicationLogTimeToLive: "7.00:00:00"
  ConnectionString: "Contact Points=scylla-host-1,scylla-host-2;Default Keyspace=jupiter"
  LocalDatacenterName: datacenter1
  LocalKeyspaceSuffix: dc1
  KeyspaceReplicationStrategy:
    class: NetworkTopologyStrategy
    datacenter1: "3"
    datacenter2: "3"
  LocalKeyspaceReplicationStrategy:
    class: NetworkTopologyStrategy
    datacenter1: "3"
```

The example assumes three replicas per datacenter. Choose replication factors for your cluster size. Region two uses the same shared strategy, but selects `datacenter2`, a distinct local suffix, and a local strategy containing only `datacenter2`. These maps affect **keyspace creation only**; change existing keyspaces through Scylla's schema/repair procedure. `Default Keyspace` must be present in the connection string or startup fails.

## Mongo

MongoDB metadata backend. **Known performance issues are not being actively addressed; use Scylla for new deployments.** These settings document existing Mongo deployments and are bound from the `Mongo` section.

| Key | Default | Purpose |
|---|---|---|
| `ConnectionString` | `""` *(required)* | MongoDB connection string. |
| `RequireTls12` | `true` | Require TLS 1.2. |
| `CreateDatabaseIfMissing` | `true` | Create the database on first start if it does not exist. |

```yaml
Mongo:
  ConnectionString: "mongodb://user:password@mongo-host:27017"
```

## S3

Amazon S3 (and S3-compatible: MinIO, GCS) blob storage. Bound from the `S3` section.

| Key | Default | Purpose |
|---|---|---|
| `ConnectionString` | `""` *(required)* | Use `"AWS"` for standard AWS S3; an explicit URL for S3-compatible endpoints. |
| `BucketName` | `""` | Bucket blobs are stored in. |
| `StoragePoolBucketOverride` | `{}` | Map from storage pool to an explicit local bucket name. |
| `SiteBucketsPerStoragePool` | `{}` | Map from storage pool to site to bucket name. Required for DataStore discovery even in one region; see [DataStore](datastore.md#deploying-galileo-alongside-scylla). |
| `CreateBucketIfMissing` | `true` | Create the bucket on first start if missing. |
| `SetBucketPolicies` | `true` | Apply bucket access policies. Set `false` for MinIO, which does not support them. |
| `ForceAWSPathStyle` | `false` | Use path-style addressing. Set `true` for MinIO and GCS. |
| `UseChunkEncoding` | `true` | Use S3 chunk encoding. **Set `false` for uploads against GCS.** |
| `UseMultiPartUpload` | `true` | Use multipart uploads. |
| `UseMultiPartDownload` | `true` | Use multipart downloads. |
| `UseArnRegion` | *(unset)* | Use the region from the bucket ARN. |
| `PerPrefixListing` | `true` | Keep S3 list queries within one 2-byte prefix to reduce throttling. |
| `PerPrefixMaxKeys` | `10000` | Max keys returned per list request. |
| `DisablePayloadChecksums` | *(unset)* | Disable payload signing/checksums during upload (requires HTTPS). |

```yaml
S3:
  ConnectionString: "AWS"
  BucketName: my-ddc-blobs
```

When deploying on AWS with an IAM role, set `ConnectionString: "AWS"` and grant the role access to the bucket; the region is inferred from the role or instance metadata.

## Azure

Azure Blob Storage. Bound from the `Azure` section.

| Key | Default | Purpose |
|---|---|---|
| `ConnectionString` | `""` *(required)* | Azure Storage connection string. |
| `StoragePoolConnectionStrings` | `{}` | Per-storage-pool connection string overrides. |
| `StoragePoolContainerOverride` | `{}` | Per-storage-pool container name overrides. |

The container name is derived per storage pool as `jupiter-{StoragePool}` unless overridden via `StoragePoolContainerOverride`.

```yaml
Azure:
  ConnectionString: "DefaultEndpointsProtocol=https;AccountName=...;AccountKey=...;EndpointSuffix=core.windows.net"
```

## Filesystem

Local-disk blob storage, typically used as a fast cache layer in front of S3 or Azure. Bound from the `Filesystem` section.

| Key | Default | Purpose |
|---|---|---|
| `RootDir` | `""` *(required)* | Directory where cached blobs are stored. |
| `MaxSizeBytes` | `524288000` | Max cache size in bytes (500 MB). |
| `TriggerThresholdPercentage` | `0.95` | Fraction of `MaxSizeBytes` at which cleanup is triggered. |
| `TargetThresholdPercentage` | `0.85` | Fraction of `MaxSizeBytes` cleanup reduces the cache down to. |
| `PerNamespaceGC` | `false` | Give each namespace its own dedicated space (enables `MaxFilesystemStorageBytes` per namespace). |
| `MaxParallelCleanups` | `4` | Maximum concurrent namespace cleanups when `PerNamespaceGC` is enabled; set to `1` for serial cleanup. |

```yaml
Filesystem:
  RootDir: /data/cache
  MaxSizeBytes: 536870912000   # 500 GB
```

Use a local NVMe SSD — network-attached storage does not provide sufficient I/O for this workload.

## GC

Garbage collection. Bound from the `GC` section. `LastAccessCutoff` and `DefaultGCPolicy` here are **global** settings. See [Garbage Collection](garbage-collection.md).

| Key | Default | Purpose |
|---|---|---|
| `CleanOldBlobs` | `true` | Delete blobs no longer referenced by any ref. |
| `CleanOldRefRecords` | `false` | Delete refs eligible for GC. |
| `CleanTempFiles` | `true` | Clean up temporary files. |
| `RunFilesystemCleanup` | `false` | Run cleanup of the filesystem cache. |
| `BlobCleanupServiceEnabled` | `true` | Run the blob-cleanup background service. |
| `LastAccessCutoff` | `14.00:00:00` | **Global.** Refs not read within this window (14 days) are eligible for `LastAccess` GC. |
| `DefaultGCPolicy` | `LastAccess` | GC method applied to namespaces whose `GcMethod` is unset. One of `None`, `LastAccess`, `TTL`, `Always`. |
| `BlobCleanupPollFrequency` | `00:10:00` | How often (10 min) filesystem and enabled orphan-blob cleanup check for work; polls are skipped while a cleanup pass is active. |
| `RefCleanupPollFrequency` | `01:00:00` | How often (60 min) ref cleanup runs. |
| `TempCleanupPollFrequency` | `01:00:00` | How often (60 min) temp-file cleanup runs. |
| `TempCleanupMaximumAge` | `06:00:00` | Max age (6 hours) of temp files before cleanup. |
| `OrphanBlobCutoffDurationMinutes` | `60` | How long a blob must exist before it is considered for GC. |
| `OrphanGCMaxParallelOperations` | `8` | Parallelism for orphan blob GC. |
| `OrphanRefMaxParallelOperations` | `8` | Parallelism for orphan ref GC. |
| `WriteDeleteToReplicationLog` | `false` | Record GC deletes in the replication log. |

```yaml
GC:
  CleanOldBlobs: true
  CleanOldRefRecords: false
  LastAccessCutoff: "14.00:00:00"   # global, applies to all LastAccess namespaces
  DefaultGCPolicy: LastAccess
```

## ConsistencyCheck

Background integrity checks. Bound from the `ConsistencyCheck` section. **All checks default to `false`** — they are heavyweight and should only be enabled to diagnose a known data-integrity issue.

| Key | Default | Purpose |
|---|---|---|
| `EnableBlobStoreChecks` | `false` | Verify blobs in object storage. |
| `EnableBlobIndexChecks` | `false` | Verify the blob index. |
| `EnableRefStoreChecks` | `false` | Verify refs. |
| `EnableBlobReferenceChecks` | `false` | Verify blob references. |
| `EnableBuildStoreConsistencyCheck` | `false` | Verify the build store. |
| `AllowDeletesInBlobIndex` | `false` | Allow the check to delete from the blob index. |
| `ConsistencyCheckPollFrequencySeconds` | `7200` | How often (2 hours) checks run. |
| `BlobIndexMaxParallelOperations` | `4` | Parallelism for blob-index checks. |

```yaml
ConsistencyCheck:
  EnableBlobStoreChecks: false
  EnableRefStoreChecks: false
```

## Replication and ServiceCredentials

Cross-region replication and the outbound credentials used to connect to other regions. Bound from the `Replication` and `ServiceCredentials` sections. See [Replication](replication.md) and [Authentication](authentication.md).

`Replication`:

| Key | Default | Purpose |
|---|---|---|
| `Enabled` | `false` | Start replicating other instances into this one. |
| `ReplicationPollFrequencySeconds` | `60` | How often to poll for new replication events (minimum 15). |
| `Replicators` | `[]` | List of replicator definitions. |

Each `Replicators` entry:

| Key | Default | Purpose |
|---|---|---|
| `ReplicatorName` | `""` *(required)* | Unique name within the cluster; used for state tracking. |
| `NamespaceToReplicate` | `""` *(required)* | Namespace replicated for Refs/Blobs. For DataStore this is a state/control identity and does not restrict transferred keyspaces. |
| `ConnectionString` | `""` | URL of the remote (source) instance. |
| `SourceSite` | *(unset)* | Site name of the peer being replicated. |
| `Version` | `Refs` | Set `Blobs` explicitly for payloads; the compiled default `Refs` is legacy and should not be used. `DataStore` handles metadata segments. See [strategies](replication.md#replication-strategies). |
| `DataStoreTableTypes` | *(unset; considers all table types)* | DataStore segment types to consider; the current replicator always skips Blob. Not emitted by the Helm chart. |
| `MaxParallelReplications` | `64` | Max replications in parallel (`-1` for one per CPU). |
| `PageSize` | `1000` | Legacy Refs response page size; does not tune Blobs. |
| `EnableMultipartReplications` | `false` | Use multipart transfers where supported. |
| `SkipSnapshot` | `false` | Legacy Refs option. Does not control Blobs/DataStore; snapshot generation is deprecated and should not be enabled. |

`ServiceCredentials` — outbound OAuth client credentials used when this instance calls another (e.g. for replication):

| Key | Default | Purpose |
|---|---|---|
| `OAuthLoginUrl` | *(unset)* | Token endpoint; empty disables login (assumes an unprotected service). |
| `OAuthClientId` | `""` | OAuth client id. |
| `OAuthClientSecret` | `""` | OAuth client secret. |
| `OAuthScope` | `cache_access` | Scope requested. |
| `SchemeName` | `Bearer` | Authentication scheme used for the token. |
| `AccessToken` | *(unset)* | Static access token to use instead of OIDC. Can be a secret reference. |

```yaml
Replication:
  Enabled: true
  Replicators:
    - ReplicatorName: us-east-to-eu-west-ddc
      Version: Blobs
      NamespaceToReplicate: my-studio.ddc
      ConnectionString: "https://us-east-internal-endpoint"

ServiceCredentials:
  OAuthLoginUrl: "https://your-oidc-provider/oauth2/token"
  OAuthClientId: "my-client-id"
  OAuthClientSecret: "my-client-secret"
  OAuthScope: "cache_access"
```

> `ServiceCredentials` (outbound credentials this instance uses) is a different section from `ServiceAccounts` (inbound pre-shared tokens this instance accepts). See the [ServiceAccounts](#serviceaccounts) section below.

## ServiceAccounts

Inbound, pre-shared service-account tokens this instance accepts. Bound from the `ServiceAccounts` section. These are opaque tokens compared by **string equality** (no signing key) — they are long-lived shared secrets and are intended for development/evaluation only. To use them, also configure an `Auth` scheme whose `Implementation` is `ServiceAccount`. The `Authorization` header prefix for these tokens is `ServiceAccount` (not `Bearer`).

| Key | Default | Purpose |
|---|---|---|
| `Accounts` | `[]` | List of accounts, each with a `Token` and a list of `Claims`. |

Each account: `Token` (required) is the pre-shared secret; `Claims` is a list of `name:value` strings (colon separator) granted to requests presenting that token.

```yaml
ServiceAccounts:
  Accounts:
    - Token: "a-long-random-secret-string"
      Claims:
        - "group:ci-agents"

Auth:
  Schemes:
    ServiceAccount:
      Implementation: ServiceAccount
```

## PayloadBuffering

How incoming request bodies are buffered. Bound from the `PayloadBuffering` section.

| Key | Default | Purpose |
|---|---|---|
| `MemoryBufferSize` | `2147483647` | Requests smaller than this many bytes (`int.MaxValue`) are buffered in memory; larger ones are buffered to a temp file. |
| `FilesystemTempPayloadRoot` | `<temp>/temp-payloads` | Directory for temporary buffered files (`%TEMP%/temp-payloads` or `/tmp/temp-payloads`). |

```yaml
PayloadBuffering:
  FilesystemTempPayloadRoot: /data/temp-payloads
```

## Nginx

Offload blob downloads to nginx via the `X-Accel-Redirect` mechanism. Bound from the `Nginx` section.

| Key | Default | Purpose |
|---|---|---|
| `UseNginxRedirect` | `false` | Enable nginx redirect offload. |
| `NginxRootPath` | `/nginx-blobs` | Internal nginx location prefix the redirect points at. |
| `RequiredNginxHeader` | `X-Jupiter-XAccel-Supported` | Request header that must be present for a redirect to be used. |

```yaml
Nginx:
  UseNginxRedirect: true
  NginxRootPath: /nginx-blobs
```

## Kubernetes

Kubernetes-based leader election (used when `LeaderElectionImplementation: Kubernetes`). Bound from the `Kubernetes` section.

| Key | Default | Purpose |
|---|---|---|
| `Namespace` | `""` *(required)* | Kubernetes namespace the lease ConfigMap lives in. |
| `PodName` | `""` *(required)* | This pod's name. |
| `ConfigMapName` | `jupiter-leader-configmap` | ConfigMap used as the leader lock. |
| `PeerPodLabelSelector` | `app.kubernetes.io/name=unreal-cloud-ddc` | Label selector used to discover peer pods. |
| `LeaseDuration` | `00:00:15` | Lease duration (15 s). |
| `RenewDeadline` | `00:00:10` | Renew deadline (10 s). |
| `RetryPeriod` | `00:00:02` | Retry period (2 s). |

The experimental Peer backend uses same-region service discovery and should not be enabled. For interpreting an existing static discovery configuration, peers are listed under `ServiceDiscovery` (`ServiceDiscoveryImplementation: Static`):

```yaml
ServiceDiscovery:
  Peers:
    - "https://ddc-pod-1:8080"
    - "https://ddc-pod-2:8080"
```

## Snapshot

**Deprecated: Refs snapshot generation has known issues and should not be used.** Keep `Snapshot.Enabled: false` and use `Version: Blobs`. These settings are retained as a reference for existing configurations.

| Key | Default | Purpose |
|---|---|---|
| `Enabled` | `false` | Keep false; snapshot generation is deprecated. |
| `SnapshotStorageNamespace` | `jupiter-internal` | Namespace snapshots are stored in. |
| `MaxCountOfNamespacesToSnapshotInParallel` | `1` | Parallelism across namespaces. |

## Metrics

Background metrics calculation. Bound from the `Metrics` section.

| Key | Default | Purpose |
|---|---|---|
| `Enabled` | `false` | Calculate metrics in the background. Adds database load — only enable if you use them. |
| `PollFrequency` | `06:00:00` | How often (6 hours) metrics are recalculated. |

```yaml
Metrics:
  Enabled: false
```

## Upstream (Relay)

The upstream instance used by relay mode (`StorageImplementations` containing `Relay`). Bound from the `Upstream` section.

| Key | Default | Purpose |
|---|---|---|
| `ConnectionString` | *(required)* | URL of the upstream UnrealCloudDDC instance. |

```yaml
Upstream:
  ConnectionString: "https://central-instance-url"
```

Relay mode is generally **not recommended**; for local network caching of DDC data, [Zen Shared DDC](https://github.com/EpicGames/zen) is a better-supported solution.

## DataStore and Galileo

Scylla remains the recommended default. DataStore is its intended successor and is under active development. The full [DataStore deployment and operations guide](datastore.md) covers prerequisites, both application and Helm examples, retention, migration, and recovery.

### DataStore

See the [DataStore settings table](datastore.md#datastore-settings) for all current keys and compiled defaults. `DataStore.Enabled` starts maintenance services; the metadata selectors choose which interfaces use the store. A writable `RootDir` is required with both filesystem and Redis logs. `CompactPartitionsEnabled` defaults to `true`.

### Galileo

Tiered metadata storage on top of Scylla and a data store. Bound from the `Galileo` section.

| Key | Default | Purpose |
|---|---|---|
| `WriteOnly` | `false` | Write to the data store but read only Scylla, unless `ReadFromDataStore` is enabled. |
| `ReadFromDataStore` | `false` | Return DataStore point-read results, including misses and errors, while retaining blocking Scylla comparisons and Scylla-to-DataStore repairs; overrides `WriteOnly`. Garbage collection uses Scylla liveness and ordinary ref deletes reach both stores. |
| `Repair` | `true` | Repair inconsistencies, treating Scylla as authoritative. |

### Redis / Event

Redis backing for the DataStore and the event system. Bound from the `Redis` section; the event system is selected via `UnrealCloudDDC.EventImplementation: Redis`.

| Key | Default | Purpose |
|---|---|---|
| `ConnectionString` | *(required)* | Redis connection string. |
| `Enabled` | `false` | Enable Redis. |
