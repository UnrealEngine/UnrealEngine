# Architecture

## Overview

UnrealCloudDDC is a content-addressed storage service. Every object stored is identified by an **IoHash** of its contents — a custom Unreal Engine identifier that is the first 20 bytes of a BLAKE3 hash. Identical data is deduplicated within a storage pool in a region, including across namespaces sharing that pool. Other pools and regions retain their own copies. This makes UnrealCloudDDC highly efficient for workloads like derived data caches where the same compiled output may be produced by multiple machines independently.

UnrealCloudDDC consists of three logical layers:

1. **Metadata layer** — tracks references (named pointers to blobs), the replication log, and the blob index. ScyllaDB is recommended. MongoDB has known performance issues that are not being actively addressed; DataStore/Galileo are the evolving successor path. Build/block metadata still requires Scylla for persistence.
2. **Blob storage layer** — stores the actual binary content. Stored in S3-compatible object storage or Azure Blob Storage, with an optional local filesystem cache on each node.
3. **Service layer** — the UnrealCloudDDC process, which exposes HTTP APIs, runs background replication, performs garbage collection, and coordinates across instances via leader election.

## Data Model

### Content-Addressed Blobs

All binary data is stored as blobs identified by their content hash. Uploading the same bytes twice results in the same blob identifier and no duplicate storage. Blobs are immutable once written.

### Compact Binary

Every ref stores its payload as a **Compact Binary** object. Compact Binary is a proprietary binary key-value format used throughout Unreal Engine. It is conceptually similar to JSON — a structured object with named fields — but uses a binary encoding with a significantly richer type system, making it more compact and efficient to parse than text-based formats.

A key feature of Compact Binary is the **attachment** concept: a field value can be an IoHash that references another piece of data by content address. This is the mechanism by which a ref in UnrealCloudDDC references blobs in the blob store — the Compact Binary object stored with the ref contains attachment fields whose IoHash values identify the associated blobs.

```
Ref (namespace/bucket/key)
  └── Compact Binary object
        ├── field: "name"  → "MyShader"
        ├── field: "hash"  → IoHash (attachment → blob in blob store)
        └── field: "hash2" → IoHash (attachment → blob in blob store)
```

Compact Binary can be transmitted as binary data using its MIME type (`application/x-ue-cb`), or serialised to JSON for debugging and tooling purposes. Most production clients use the binary format directly for efficiency.

### Wire Formats

UnrealCloudDDC supports several content types on the refs API, giving clients control over how the response is structured:

| MIME type | Name | Description |
|---|---|---|
| `application/x-ue-cb` | Compact Binary | The raw Compact Binary object. Attachment fields contain IoHash values; blobs must be fetched separately via the blobs API. |
| `application/x-ue-cbpkg` | Compact Binary Package | A bundle containing the root Compact Binary object together with all its referenced blobs in a single response. Avoids multiple round trips, but because multiple blobs are merged into one response body, zero-copy I/O is not possible with this format. |
| `application/x-jupiter-inline` | Inlined Payload | For refs that contain exactly one blob: returns the raw blob content directly, with the blob's IoHash in the `X-Jupiter-InlinePayloadHash` response header. More specialised than `cbpkg` and limited to the single-blob case, but still in active use because it allows zero-copy I/O via Nginx `X-Accel-Redirect`. |
| `application/x-ue-comp` | Compressed Buffer | An Oodle-compressed payload (Unreal's Compressed Buffer format). Used when blob data has been stored in compressed form. |
| `application/json` | JSON | The Compact Binary object transcoded to JSON. Less efficient than the binary formats but useful for debugging and tooling. |

### References

A reference (ref) is a named record stored at a `namespace / bucket / key` address. Each ref contains a Compact Binary object, whose attachment fields identify the associated blobs in the blob store. Refs are the primary way clients read and write named data — a client writes a ref by name and later retrieves it by the same name to get the associated blob data.

### The Namespace / Bucket / Key Hierarchy

```
namespace
  └── bucket
        └── key → blob(s)
```

See [Namespaces, Buckets, and Keys](namespaces.md) for how to structure these for your deployment.

## Storage Stack

For blob data, UnrealCloudDDC uses a layered storage stack. The backends in the stack are configured by the `StorageImplementations` setting (valid values: `S3`, `Azure`, `FileSystem`, `Memory`, `Relay`, `Peer`). The order in which they are listed defines the stack order, and **the last store in the list is the authoritative root store** — the durable source of truth. Any earlier `FileSystem` or `Memory` store is treated as a cache layer in front of it.

A read travels through the stack in order: each layer is tried, and on a miss the request falls through to the next layer. A typical stack looks like this:

```
Client Request
      │
      ▼
┌─────────────────────┐
│  Local Cache        │  FileSystem / Memory store (NVMe recommended)
│  (per-node disk)    │  — serves repeated reads without hitting object storage
└────────┬────────────┘
         │ miss
         ▼
┌─────────────────────┐
│  Root Store         │  S3 / Azure Blob Storage (the last store in the list)
│  (authoritative)    │  — the durable source of truth
└────────┬────────────┘
         │ miss (blob known to exist elsewhere)
         ▼
┌─────────────────────┐
│  Cross-region       │  On-demand replication fallback
│  on-demand fetch    │  — builds fallback; disable for DDC namespaces
└─────────────────────┘
```

On write, blobs are written to **every** store in the configured stack, **in order, sequentially** — not in parallel. The blob is written to each cache layer and then to the root store; the root store write makes it durable. (When a request opts out of caching via `bypassCache`, the `FileSystem`/`Memory` cache layers are skipped and only the root store is written.)

### Peer fetch vs. cross-region on-demand replication

Two distinct mechanisms can satisfy a read that misses the local layers. They are easy to confuse but are not the same thing:

1. **Peer store (same region, experimental).** This backend fetches from sibling pods discovered through service discovery. **It should not be used** and is excluded from the recommended stack above. Keep `Peer` out of `StorageImplementations`.

2. **Cross-region on-demand replication.** This is a miss-triggered fallback that reaches into *other regions*. When a blob is not found locally, UnrealCloudDDC consults the blob index to discover which regions currently hold the blob, ranks those regions by measured latency, and fetches the blob from the closest one (then stores it locally). This path is only taken when on-demand replication is enabled both globally (`EnableOnDemandReplication`, default `true`) and for the namespace (the `OnDemandReplication` namespace-policy key); otherwise a local miss is a miss. **Do not enable this for namespaces serving DDC data**: the added request latency is not worthwhile. Use background blob replication to make DDC data available ahead of requests.

## Ports

UnrealCloudDDC exposes three sets of ports with different trust levels. The port sets are configured by the `Jupiter.PublicApiPorts`, `Jupiter.CorpApiPorts`, and `Jupiter.InternalApiPorts` settings (each is a list of ports):

| Setting | Default | Name | Purpose |
|---|---|---|---|
| `PublicApiPorts` | `[80]` | **Public** | Internet-facing. Serves **public namespaces only**. Requests for a private (non-public) namespace on a public port are rejected. |
| `CorpApiPorts` | `[8008]` | **Corp** | Serves both public and private namespaces. Intended for use behind a VPN or corporate network. |
| `InternalApiPorts` | `[8080]` | **Internal** | Service-to-service communication. Serves both public and private namespaces, and is the only port set on which the replication / transaction-log and other internal endpoints are exposed. Should never be exposed outside the cluster. |

For **namespace access**, the only distinction that matters is **public vs. non-public**: a namespace flagged `IsPublicNamespace` is reachable on any port, while a private namespace is reachable on the corp and internal ports but never on a public port. The corp and internal port sets are therefore equivalent as far as namespace reachability goes.

The internal port set is special for a different reason: endpoints marked internal-only (such as replication and transaction-log enumeration) are served *only* on `InternalApiPorts` and return `404` on any other port. The replication transaction log allows broad enumeration of all content in a namespace, so its authorization grants should be limited to service identities that require enumeration. Replication traffic between regions travels on this port set.

In production, each port set typically binds a secondary port for HTTP/2 alongside the primary HTTP/1.1 port — for example `PublicApiPorts: [80, 8081]`, `CorpApiPorts: [8008, 8082]`, `InternalApiPorts: [8080, 8083]`, with matching Kestrel endpoints.

## Background Services

UnrealCloudDDC runs several background services:

- **Replication service** — reads the transaction log from remote regions and copies blobs locally (speculative mode), or fetches blobs on demand when requested.
- **Garbage collection** — removes blobs and refs that have expired based on last-access or TTL policy.
- **Consistency checks** — optionally verify that the blob index, blob stores, and ref store agree with one another. These checks are **off by default** and must be opted into via the `ConsistencyCheck` settings (`EnableBlobStoreChecks`, `EnableBlobIndexChecks`, `EnableRefStoreChecks`, etc., all default `false`). When none are enabled, no consistency-check work runs.
- **Last-access tracking** — records when refs were last read, used by the last-access GC policy.
- **Leader election** — coordinates background tasks so that only one instance in a cluster runs GC at a time.
- **Peer status** — monitors the health of other regions.

## Multi-Region Architecture

A typical multi-region UnrealCloudDDC deployment looks like this:

```mermaid
flowchart LR
  subgraph A[Region A]
    APIA[Jupiter API / worker]
    DBA[Scylla datacenter A]
    OA[Regional object storage A]
    APIA --> DBA
    APIA --> OA
  end
  subgraph B[Region B]
    APIB[Jupiter API / worker]
    DBB[Scylla datacenter B]
    OB[Regional object storage B]
    APIB --> DBB
    APIB --> OB
  end
  DBA <-->|Scylla metadata replication| DBB
  APIA <-->|Jupiter blob replication via internal API| APIB
```

Scylla replicates the shared metadata keyspace across datacenters. Transaction logs and associated state use regional local keyspaces. Jupiter replicators copy payload blobs between object stores via the internal API; they do not populate isolated regional Scylla databases. For the separate DataStore metadata-segment path, see [DataStore deployment and operations](datastore.md).
