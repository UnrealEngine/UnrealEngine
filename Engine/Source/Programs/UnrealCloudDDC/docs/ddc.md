# Derived Data Cache

## Overview

The DDC API stores and retrieves Unreal Engine derived data — the results of compiling and processing raw assets (shaders, static meshes, animations, textures, etc.) into platform-specific binary formats. This data is derived from source assets and can always be rebuilt locally if missing, which influences how replication and retention are configured compared to [builds](builds.md).

DDC objects are stored as named references (refs) at a `namespace / bucket / key` address. Each ref points to one or more content-addressed blobs containing the compiled data.

## How the DDC API Works

The Unreal Engine DDC client follows this pattern for each asset:

1. **Check** — before building an asset, the engine checks whether a usable ref already exists for the derived key (which encodes the source asset hash, build settings, and target platform). This is a `HEAD` or `GET` request to `/api/v1/refs/{namespace}/{bucket}/{key}`. A `HEAD` returns `200` only when the ref and all of its content are present in the local region (see [References](#references) below).
2. **Hit** — if the ref exists, the engine downloads the associated blob(s) and skips the build step.
3. **Miss** — if the ref does not exist, the engine builds the asset locally, uploads the resulting blob(s) to `/api/v1/refs/{namespace}/{bucket}/{key}/blobs/{id}`, then stores a ref pointing to them via `PUT /api/v1/refs/{namespace}/{bucket}/{key}`.

Because the data can always be rebuilt, a cache miss is not an error — it only costs build time.

## API Endpoints

### References

| Method | Path | Description |
|---|---|---|
| `GET` | `/api/v1/refs/{namespace}/{bucket}/{key}` | Retrieve a ref and its associated blobs |
| `HEAD` | `/api/v1/refs/{namespace}/{bucket}/{key}` | Check whether a ref and all of its content are present locally without downloading |
| `PUT` | `/api/v1/refs/{namespace}/{bucket}/{key}` | Store a ref and return missing dependencies (`needs`) |
| `POST` | `/api/v1/refs/{namespace}/{bucket}/{key}/finalize/{hash}` | Resolve dependencies and finalize an existing ref |
| `DELETE` | `/api/v1/refs/{namespace}/{bucket}/{key}` | Delete a ref |
| `DELETE` | `/api/v1/refs/{namespace}/{bucket}` | Delete all refs in a bucket |
| `DELETE` | `/api/v1/refs/{namespace}` | Delete all refs in a namespace |
| `GET` | `/api/v1/refs` | List accessible namespaces |

A `HEAD` on a ref is more than a simple existence check. The service resolves the ref's payload **and** every blob it references, then confirms that all of that content is present in the local region. It returns `404` if the ref is not finalized, or if the referenced payload or any inline or referenced blob is missing locally. A `200` therefore means the ref and its complete content are fully available in this region — which is what makes `HEAD` a reliable cache-hit check. (The ref record is replicated ahead of its blob content, so a ref can exist before its data has arrived; `HEAD` accounts for this.)

### Upload and Finalization Protocol

A normal Compact Binary ref upload uses `Content-Type: application/x-ue-cb` and the required `X-Jupiter-IoHash` header containing the 40 hexadecimal digits of the payload's IoHash. Buffered uploads require `Content-Length`; a chunked request without a known length is not supported on this path. The key identifies the named ref; it is distinct from the payload hash.

`PUT` returns `needs`, a list of missing content IDs or blob hashes. HTTP success alone does not mean the ref is finalized. Upload those dependencies, then `POST .../finalize/{hash}` with the ref payload hash. Repeat if the response still lists missing dependencies. A ref with all dependencies available can finalize during the initial PUT. Reads reject unfinalized refs, and `HEAD` additionally checks local content availability.

For raw binary payloads, `Content-Type: application/octet-stream` is also supported: Jupiter stores the bytes and creates a Compact Binary wrapper. The upload header hashes the raw bytes; the resulting ref payload hash identifies the wrapper. The namespace policy `AllowOverwritesOfRefs` defaults to true. A caller can also explicitly allow the write with `X-Jupiter-Allow-Overwrite: true`; this is an override even when the namespace setting is false. If neither allows replacement, a conflicting write returns `409` with the existing Compact Binary payload.

### Ref-Scoped Blobs

| Method | Path | Purpose |
|---|---|---|
| `PUT` | `/api/v1/refs/{namespace}/{bucket}/{key}/blobs/{id}` | Upload raw bytes or an Unreal compressed buffer; requires `WriteObject` on the namespace/bucket. |
| `GET` | `/api/v1/refs/{namespace}/{bucket}/{key}/blobs/{id}` | Resolve the content ID and download bytes; requires `ReadObject` on the namespace/bucket. |

Use `application/octet-stream` for raw bytes and `application/x-ue-comp` for Unreal compressed buffers. For compressed uploads, the route ID identifies the uncompressed content; the content-ID store maps it to the stored compressed blob. Downloads return the stored media type, so clients should accept both formats and decode compressed buffers. If an upload response supplies an upload URI, complete the object-store upload before finalizing the ref.

### Raw Blob API

| Method | Path | Description |
|---|---|---|
| `GET` | `/api/v1/blobs/{namespace}/{id}` | Download a blob by its content hash |
| `PUT` | `/api/v1/blobs/{namespace}/{id}` | Upload a blob using a client-supplied id |
| `POST` | `/api/v1/blobs/{namespace}` | Upload a blob; the server computes the id from the content and returns it |
| `HEAD` | `/api/v1/blobs/{namespace}/{id}` | Check whether a blob exists |
| `DELETE` | `/api/v1/blobs/{namespace}/{id}` | Delete a blob |

Blobs are content-addressed — the `{id}` is the IoHash of the blob contents (an Unreal Engine identifier comprising the first 20 bytes of a BLAKE3 hash). Uploading the same content twice is a no-op. `/api/v1/s` is a shorter alias for `/api/v1/blobs`.

> **Note:** The standalone `/api/v1/compressed-blobs`, `/api/v1/objects`, and `/api/v1/content-id` controllers are legacy and have been superseded by the per-use-case blob sub-resources under `/api/v1/refs` (DDC) and `/api/v2/builds` ([builds](builds.md)). New clients should use those routes.

## Namespace and Bucket Conventions

For DDC data, the recommended namespace suffix is `.ddc` (e.g. `my-studio.ddc`). See [Namespaces, Buckets, and Keys](namespaces.md) for the full naming convention.

Within the DDC namespace, buckets represent the **type of derived data**. The Unreal Engine DDC client handles bucket selection automatically based on the asset type being processed. Common buckets include:

- `shaders`
- `staticmesh`
- `animation`
- `texture`

## Unreal Engine Integration

How to configure Unreal Engine to use UnrealCloudDDC as a DDC backend is covered in the Unreal Engine documentation: [How to Set Up a Cloud-Type Derived Data Cache](https://dev.epicgames.com/documentation/unreal-engine/how-to-set-up-a-cloud-type-derived-data-cache-for-unreal-engine?lang=en-US).

### Testing a Local Cook

After starting a [local instance](deployment.md#docker-compose-deployment), a project already configured to use Cloud DDC can point its cook at that instance with `-UE-CloudDataCacheHost=http://localhost`. This assumes the project's Cloud DDC configuration uses `UE-CloudDataCacheHost` as its command-line host override; use the override and endpoint configured for your project. The flag alone does not add a Cloud DDC backend to an unconfigured project.

Check the cook log for a healthy HTTP DDC connection to the local endpoint, for example:

```text
DerivedDataCache http://localhost: HTTP DDC: Healthy
```

## Replication

Because DDC data can always be rebuilt locally if missing, **speculative replication is strongly recommended** for DDC namespaces. Speculative replication ensures data is proactively copied to all regions, so it is already present when a remote user requests it — avoiding both the rebuild cost and the latency of fetching from a distant region.

**Do not enable on-demand replication for any namespace serving DDC data.** The added latency on cache reads is not worth the remote fetch. Keep `OnDemandReplication: false` and use speculative replication with `Version: Blobs` to copy data before it is requested; missing DDC data can be rebuilt by clients.

```yaml
Replication:
  Enabled: true
  Replicators:
    - ReplicatorName: us-east-to-eu-west-ddc
      Version: Blobs
      NamespaceToReplicate: my-studio.ddc
      ConnectionString: "https://us-east-internal-endpoint"
```

See [Replication](replication.md) for full configuration details.

## Retention

Scylla-backed DDC namespaces should use `LastAccess` garbage collection. For direct DataStore, follow its [segment-retention guide](datastore.md#retention-refresh-and-rebuilds). Data that has not been accessed in two weeks is unlikely to be needed again — machines requiring it will rebuild it locally.

```yaml
Namespaces:
  Policies:
    my-studio.ddc:
      OnDemandReplication: false
      StoragePool: "my-studio"
      GcMethod: LastAccess
      IsPublicNamespace: true

GC:
  LastAccessCutoff: "14.00:00:00"   # 14 days — global setting, applies to all LastAccess namespaces
```

A longer retention period may be worth considering for large teams where build times are significant and the cost of cache misses is high.

See [Garbage Collection](garbage-collection.md) for details on GC configuration.


## Selecting DataStore through the DDC API

Send `X-Jupiter-Force-DataStore: true` to select DataStore for supported Galileo ref, content-ID and blob-index reads and writes. These operations skip Galileo's Scylla access, comparison and repair, regardless of its `WriteOnly` setting. `MemoryCachedReferencesStore` and `MemoryCachedContentIdStore` forward these requests without reading, filling or modifying their caches.

This header is best effort. Unsupported operations keep their normal behavior, and absent, false or malformed values do not select DataStore. Remote DataStore requests forward the same header; there is no support probe or required response acknowledgement. Existing authorization and error handling apply.

Other behavior remains ordinary: blob and block-payload caches, resolver memoization, metadata refresh, last-access tracking, replication logs, payload fallback and on-demand replication are unaffected. This selects a metadata backend; it does not guarantee that the entire request avoids Scylla or all caches. Writes persist and may affect payloads shared with normal requests.

```bash
curl --fail-with-body \
  -H "Authorization: Bearer $TOKEN" \
  -H 'X-Jupiter-Force-DataStore: true' \
  -H 'Accept: application/x-ue-cb' \
  "$REGIONAL_ORIGIN/api/v1/refs/$NS/$BUCKET/$KEY"
```

Set the header on each request that should select DataStore, including follow-up requests and retries.
