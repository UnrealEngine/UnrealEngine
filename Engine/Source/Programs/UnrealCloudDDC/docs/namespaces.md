# Namespaces, Buckets, and Keys

UnrealCloudDDC organises all stored data in a three-level hierarchy: **namespace → bucket → key**. Understanding this hierarchy is important for planning your deployment, access control, and retention policies.

## Namespaces

A namespace is the top-level container. Its primary purposes are:

- **Access control** — permissions are configured per namespace, so data that should be accessible to different sets of users should live in different namespaces.
- **Storage isolation** — each namespace can be assigned to a named storage pool, which controls which object storage bucket the blobs are written to.
- **Retention policy** — garbage collection rules (TTL or last-access) are configured per namespace.

### Storage Pools and Deduplication

The `StoragePool` setting on a namespace controls which underlying object storage bucket is used. This has two implications:

- **Separate tenants should use separate storage pools** so that one tenant's data is physically isolated from another's. This also makes it straightforward to delete all data for a tenant.
- **Separate projects for the same tenant can share a storage pool**, which enables deduplication across projects. If two projects produce identical blobs (e.g. the same compiled shader), only one copy is stored.

The storage pool — not the namespace — is the physical and deduplication boundary. Blobs are addressed by their content hash within the bucket backing the pool, so two namespaces that share a storage pool store only one copy of any blob whose content is identical, while namespaces in different pools never share storage.

For the S3 backend, the bucket a pool writes to is derived from the configured base bucket name and the pool name. By default the bucket is `{BucketName}` when the pool name is empty, or `{BucketName}-{StoragePool}` when a pool is set (for example a base bucket `jupiter` and pool `my-studio` write to `jupiter-my-studio`). The default storage-pool name is the empty string; DataStore uses `default` as its keyspace name for that empty pool. These defaults can be overridden per pool (and per region) in the S3 backend configuration — see [Storage Backends](storage-backends.md).

### Namespace Naming Convention

There is no required naming scheme. DDC and symbols namespaces commonly use `<project>.<type>`. **Builds namespaces normally include both branch and platform**, following:

```
<project>.<type>.<branch>.<platform>
```

For example, a project called `ue` could use:

| Namespace | Purpose |
|---|---|
| `ue.ddc` | Derived data cache (compiled shaders, meshes, animations, etc.) |
| `ue.builds.main.win64` | Main-branch builds for Win64 |
| `ue.builds.main.ps5` | Main-branch builds for PS5 |
| `ue.builds.release.win64` | Release-branch builds for Win64 |
| `ue.symbols` | Debug symbols (PDB files) |

The type component distinguishes retention policies, while the branch and platform components let build access and replication be configured for each combination. These are naming conventions, not fields inferred by the service; build metadata still supplies its own project, branch, and platform.

### Private Namespaces

A namespace is **public by default** — `IsPublicNamespace` defaults to `true`, so unless you explicitly set it to `false` the namespace is reachable on the public-facing port. Flagging a namespace as `IsPublicNamespace: false` prevents it from being accessed via the public-facing port; such namespaces are only accessible on the corp port or higher. See [Authentication](authentication.md) for details on the port access model.

## Buckets

A bucket is a subdivision within a namespace. It is intended for separating **types of content** within the same namespace:

- In a **DDC namespace**, buckets typically represent the type of derived data: shaders, static meshes, animations, textures, and so on.
- In a **builds namespace**, the branch and platform are already part of the namespace name. Buckets provide a further subdivision chosen by the client; use stable names appropriate to that client.

UnrealCloudDDC does not enforce any particular naming scheme for buckets, but it does assume that the set of bucket names is **finite and reasonably stable**. Bucket names should not be dynamically generated (e.g. based on a timestamp or commit hash), as this would create unbounded growth in the number of buckets.

## Keys

A key identifies a specific record within a bucket. The exact key type depends on which API you are using:

- **v1 refs / DDC API** (`my-studio.ddc` and similar) — the key is a **RefId**, a 40-character lowercase-hex identifier in IoHash format (the same content-addressed scheme used for blobs: the first 20 bytes of a BLAKE3 hash). The Unreal Engine DDC client derives keys from the source asset hash, build settings, and target platform, so the same derived data always maps to the same key regardless of which machine produced it.
- **v2 builds API** (`my-game.builds.main.win64` and similar) — the key is a **buildId**, a `CbObjectId`: a 12-byte client-chosen ObjectId, typically generated with `CbObjectId.NewObjectId()`. It is **not** an IoHash and is **not** a hash of the build descriptor — the client picks the id and the service stores the build under it.

## Example Structure

```
my-studio.ddc
  └── shaders
        └── abc123def456...   (content hash as key)
  └── staticmesh
        └── 9f8e7d6c5b4a...

my-game.builds.main.win64
  └── builds                 (example client-selected bucket)
        └── a1b2c3d4e5f6...   (client-chosen build id, a CbObjectId)

my-game.builds.main.ps5
  └── builds
        └── a1b2c3d4e5f6...

my-studio.symbols
  └── win64
        └── 7c8d9e0f1a2b...
```

## Namespace Policy Configuration

With authentication enabled, every namespace needs either an explicit entry in `Namespaces.Policies` or a wildcard `"*"` policy. An ACL grant does not create a storage policy. An explicit policy replaces the wildcard policy; it does not inherit or merge its fields. Repeat the required pool and retention settings in each explicit entry.

[DataStore](datastore.md) maps the empty storage pool to its `default` keyspace and uses global segment retention rather than Scylla-style per-ref TTL.


Namespace policies are configured in the service's YAML configuration. A full example:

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
      DefaultTTL: "14.00:00:00"         # 14 days
      IsPublicNamespace: true
      OnDemandReplication: true

    my-studio.symbols:
      StoragePool: "my-studio"
      GcMethod: TTL
      DefaultTTL: "14.00:00:00"
      IsPublicNamespace: true

GC:
  LastAccessCutoff: "14.00:00:00"   # 14 days — global, applies to all LastAccess namespaces
```

See [Garbage Collection](garbage-collection.md) for guidance on choosing a GC method.

### Other Namespace Policy Keys

The example above covers the most common keys. A namespace policy supports several additional keys worth knowing about:

| Key | Default | Purpose |
|---|---|---|
| `StoragePool` | `""` (empty) | Name of the storage pool whose bucket backs this namespace. An empty value maps to the base bucket; see [Storage Pools and Deduplication](#storage-pools-and-deduplication). |
| `GcMethod` | unset | How garbage collection treats this namespace — one of `None`, `LastAccess`, `TTL`, or `Always`. Cleanup falls back to `GC.DefaultGCPolicy`; Scylla/Mongo writers fall back directly to `LastAccess`, so set `TTL` explicitly when required. `Always` always GCs refs in the namespace (used to opt in to aggressively cleaning out old data); `None` disables conventional ref expiry; it does not exempt DataStore segments from collection. See [Garbage Collection](garbage-collection.md). |
| `DefaultTTL` | `14.00:00:00` (14 days) | Lifetime stamped on refs at write time when `GcMethod: TTL` is used. It is not overridable per ref on write; a build's TTL can be changed afterwards via the builds `updateTTL` endpoint. |
| `IsPublicNamespace` | `true` | Whether the namespace is reachable on the public-facing port. See [Private Namespaces](#private-namespaces). |
| `OnDemandReplication` | `false` | Fetch missing blobs from another region at read time. Keep false for every namespace serving DDC data: the added request latency is not worthwhile. May be enabled as a fallback for builds. |
| `AllowOverwritesOfRefs` | `true` | Default permission to overwrite an existing ref key. A client can override `false` with `X-Jupiter-Allow-Overwrite: true`; this is not an immutable-storage guarantee. |
| `LastAccessTracking` | `true` | Whether reads record a last-access timestamp. Required for `LastAccess` GC; can be disabled for namespaces that do not use last-access GC to reduce metadata writes. |
| `FallbackNamespace` | unset | If set, reads that miss in this namespace are served by reading through to the named fallback namespace. |
| `PopulateFallbackNamespaceOnUpload` | `true` | When a `FallbackNamespace` is configured, also write uploads through to the fallback namespace so it stays populated. |
| `Acls` | empty | Legacy per-namespace authorization rules. Prefer the global ACL configuration; see [Authentication](authentication.md). |
| `DehydrationIdleThreshold` | `00:30:00` (30 min) | How long a ref partition of this namespace may be idle before it is dehydrated — evicted from memory and lazily reloaded from the segment logs on the next access. Zero never dehydrates the namespace. Only applies to the experimental DataStore backend, and only when `DataStore.DehydrationEnabled` is set. |
| `SpeculativelyHydrateOnStartup` | `false` | When `true`, every ref partition of this namespace (one per bucket) is hydrated during startup rather than on first use, moving a potentially large per-bucket cost off the request path. Requires the global `DataStore.SpeculativeHydrationEnabled` gate. When effective, prevents dehydration and makes startup take longer — see [Operations](operations.md) for the effect on the Kubernetes startup probe. Only applies to the experimental DataStore backend. |

This is not the complete list. For every namespace-policy key and the full set of global `GC:` and backend settings, see [Configuration](configuration.md).
