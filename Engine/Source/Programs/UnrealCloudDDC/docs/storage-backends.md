# Storage Backends

UnrealCloudDDC separates storage into two categories: **metadata storage** (references, blob index, replication log) and **blob storage** (binary content). Each has its own set of backend options.

## Metadata Backends

### ScyllaDB (Recommended)

ScyllaDB is the recommended metadata backend for production deployments. It provides high throughput, low latency, and horizontal scalability.

UnrealCloudDDC creates two kinds of Scylla keyspace on first start: a replicated metadata keyspace for refs, content IDs, the blob index, builds, and blocks, and a regional local keyspace for the transaction log and associated state. In a multi-region deployment, Scylla replicates the metadata between datacenters; Jupiter replicators copy payload blobs between regional object stores. Isolated regional databases do not gain ref or build metadata by enabling blob replication.

Configuration:

```yaml
Scylla:
  ReplicationLogTimeToLive: "7.00:00:00"
  ConnectionString: "Contact Points=scylla-host-1,scylla-host-2;Default Keyspace=jupiter"
  LocalDatacenterName: datacenter1   # must match your ScyllaDB datacenter name
  LocalKeyspaceSuffix: dc1           # appended to keyspace names to make them region-unique
```

Set `KeyspaceReplicationStrategy` for the shared metadata datacenters and `LocalKeyspaceReplicationStrategy` for the local transaction-log keyspace. These settings only affect keyspace creation. See the [multi-datacenter example](configuration.md#scylla) and connection tuning in Configuration.

### MongoDB

MongoDB supports refs, content IDs, the blob index, and replication logs, but **has known performance issues that are not being actively addressed**. It is not recommended for new deployments; use Scylla as the default. Build and block metadata have no Mongo implementation. The settings below are retained for existing deployments.

Configuration:

```yaml
Mongo:
  ConnectionString: "mongodb://user:password@mongo-host:27017"
```

### DataStore and Galileo

DataStore is the intended successor to the current metadata stores and is under active development. **Scylla remains the recommended default.** Galileo runs DataStore alongside Scylla, mirrors new writes, and can repair supported records during comparison reads. See the full [DataStore deployment and operations guide](datastore.md) for prerequisites, Helm values, migration over a full live-data window, retention, replication, and recovery.

### Backend Combinations

| Workload | Persistent metadata configuration |
|---|---|
| DDC with Scylla (recommended) | Select `Scylla` for refs, content IDs, blob index, and replication log. |
| DDC with Mongo (not recommended) | Known performance issues are not being actively addressed. Supports those four interfaces, but no persistent build store. |
| Builds and symbols | Retain `Scylla` for build/block metadata (`BuildStoreImplementation`) and supported ref TTL operations. |
| Galileo migration | Select `Galileo` for refs, content IDs, and blob index; keep Scylla for builds and replication logs. |
| Direct DataStore | Check the [current limits](datastore.md#direct-datastore-access-and-current-limits) before switching each interface. |

Selectors are independent and default to memory. Configure every metadata interface used by the workload, including content IDs for compressed data. The [configuration example](configuration.md#unrealcloudddc) selects the complete Scylla combination.

## Blob Storage Backends

### Amazon S3 (Recommended)

S3 is the primary production blob storage backend for AWS-hosted deployments.

Configuration:

```yaml
S3:
  ConnectionString: "AWS"   # use "AWS" for standard AWS S3; use an explicit URL for S3-compatible endpoints
  BucketName: my-ddc-blobs
```

When deploying on AWS with IAM roles (recommended), set `ConnectionString: "AWS"` and grant the pod's IAM role access to the bucket. The AWS region is inferred from the role or instance metadata.

`BucketName` is the base bucket. The actual bucket used for a blob is derived from the namespace's `StoragePool`: a non-empty storage pool is appended as a suffix (for example, storage pool `my-studio` against `BucketName: my-ddc-blobs` resolves to `my-ddc-blobs-my-studio`), and an empty storage pool uses `BucketName` unchanged. For a multi-region deployment you must declare the per-region bucket names for each storage pool under `S3.SiteBucketsPerStoragePool`; without it, UnrealCloudDDC can only resolve buckets for the local site (`Jupiter.CurrentSite`).

Deep S3 tuning options — `UseChunkEncoding` (set to `false` when targeting Google Cloud Storage), `ForceAWSPathStyle`, `CreateBucketIfMissing`, `SetBucketPolicies` (disable for MinIO), and the `SiteBucketsPerStoragePool` / `StoragePoolBucketOverride` maps — are documented in [Configuration](configuration.md).

IAM permissions required on the S3 bucket:

```json
{
  "Effect": "Allow",
  "Action": [
    "s3:GetObject",
    "s3:PutObject",
    "s3:DeleteObject",
    "s3:ListBucket"
  ],
  "Resource": [
    "arn:aws:s3:::my-ddc-blobs",
    "arn:aws:s3:::my-ddc-blobs/*"
  ]
}
```

### Azure Blob Storage (Recommended)

Azure Blob Storage is the primary production blob storage backend for Azure-hosted deployments.

Authentication is via an Azure Storage **connection string only**. The connection string itself embeds the account name and key (`AccountName=...;AccountKey=...`); there is no separate `AccountName` setting and no managed-identity or workload-identity support.

Configuration:

```yaml
Azure:
  ConnectionString: "DefaultEndpointsProtocol=https;AccountName=...;AccountKey=...;EndpointSuffix=core.windows.net"
```

There is no `ContainerName` setting. The container is derived automatically from the namespace's `StoragePool`: a non-empty storage pool produces `jupiter-{StoragePool}` (for example, storage pool `my-studio` uses container `jupiter-my-studio`), and an empty storage pool uses the container `jupiter`. To use a specific container name for a storage pool instead, set it per-pool under `Azure.StoragePoolContainerOverride`. You can also point individual storage pools at a different storage account with `Azure.StoragePoolConnectionStrings`. See [Configuration](configuration.md) for these maps.

### Filesystem (Local Cache)

The filesystem backend stores blobs on a local disk. In production it is used as a **cache layer** in front of S3 or Azure — not as the authoritative store. It provides fast local reads and reduces load on object storage.

Configuration:

```yaml
Filesystem:
  RootDir: /data/cache
  MaxSizeBytes: 536870912000   # 500 GB in bytes
```

> **Raise `MaxSizeBytes` for production.** The default is only **500 MB** (`524288000` bytes), which is far too small for a real cache. Set it to the amount of cache disk you have provisioned, as shown above.

Set `GC.RunFilesystemCleanup: true` on every process with a filesystem cache. The compiled default is false; a dedicated worker cannot evict another pod's local files. With cleanup enabled, `MaxSizeBytes` is enforced by a background eviction loop using two watermarks. When usage crosses `TriggerThresholdPercentage` (default `0.95`, i.e. 95% of `MaxSizeBytes`), eviction begins and removes least-recently-used blobs until usage drops to `TargetThresholdPercentage` (default `0.85`).

**Hardware recommendation:** Use a local NVMe SSD for the cache directory. Network-attached storage (NFS, EFS, Azure Files) does not provide sufficient I/O performance for this workload. The cache is per-node and is lost if the pod or node is recycled — this is expected behaviour, the cache simply warms up again from object storage.

### Multiple Storage Backends (Layered)

UnrealCloudDDC supports configuring multiple storage backends in a layered stack. A typical production configuration uses the filesystem as a fast local cache in front of S3:

```yaml
UnrealCloudDDC:
  StorageImplementations:
    - FileSystem
    - S3
```

The valid `StorageImplementations` values are `S3`, `Azure`, `FileSystem`, `Memory`, `Relay`, and `Peer`. Value parsing is case-insensitive (so `Filesystem` also works), but `FileSystem` is the canonical spelling.

On read, UnrealCloudDDC walks the stack in order and the first store that has the blob wins (first-hit-wins). Every store traversed *before* the hit — the earlier, faster layers — is then populated with the blob, so subsequent reads are served from the fast cache. On write, the blob is written to **every** store in the stack; writes are performed sequentially, one store after another, in the declared order.

### Relay / Cache Mode

In relay mode, UnrealCloudDDC does not store blobs itself — it forwards all reads and writes to an upstream UnrealCloudDDC instance.

**This mode is not recommended.** For local network caching of DDC data, [Zen Shared DDC](https://github.com/EpicGames/zen) is a simpler and better-supported solution. Relay mode is documented here for completeness.

```yaml
UnrealCloudDDC:
  StorageImplementations:
    - FileSystem
    - Relay

Upstream:
  ConnectionString: "https://central-instance-url"
```

### Peer (Experimental — Do Not Use)

The `Peer` backend is experimental and should not be used. Keep it out of `StorageImplementations`; use a local filesystem cache backed by S3 or Azure instead.

For interpreting an existing configuration: Peer fetches from other Jupiter pods in the same region using service discovery and outbound service credentials. It is separate from cross-region blob replication.

### In-Memory (Testing Only)

An in-memory backend is available for testing and development. All data is lost on restart.

```yaml
UnrealCloudDDC:
  StorageImplementations:
    - Memory
```
