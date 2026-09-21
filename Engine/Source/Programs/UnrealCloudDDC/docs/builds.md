# Builds

## Overview

The Builds API (`/api/v2/builds`) provides storage and distribution of complete game builds — executables, game data, symbols, and other binary artifacts. Unlike DDC data, build artifacts cannot be reconstructed locally, so the Builds API has different replication and retention characteristics.

Note that Zen Shared DDC can act as a local network cache for build blobs, reducing internet bandwidth when multiple users on the same network download the same build. However, Zen does not support storing complete builds — UnrealCloudDDC remains the authoritative store for build artifacts.

## Intended Use Cases

- Distributing game builds to QA testers and developers across multiple regions
- Storing release candidates for archival or rollback
- Providing fast regional access to large binaries without requiring a separate CDN

## Concepts

### Build ID

A globally unique identifier (`CbObjectId`) for a build.

### Build Parts

A build is composed of one or more named **parts**. Parts can be uploaded independently and in parallel — they are all exposed together when the build is fetched. Each part has a unique part ID (`CbObjectId`) and a descriptive name. Common part names include `executables`, `symbols`, or similar logical subsets of the full build.

Parts control visibility: users or groups can be granted access to the metadata and file lists for specific parts, such as executables or debug symbols. Part permissions intentionally do not protect the underlying file contents. A caller with bucket-level `ReadObject` who already knows a content hash can download those bytes. This model relies on content hashes being unguessable; see [Access Control](#access-control).

### Blocks

A **block** is a single blob that contains multiple small files packed together. UnrealCloudDDC does not parse block contents except for an attached metadata object, which describes the layout and content of the block. Blocks allow efficient storage and retrieval of many small files without per-file overhead in the object store.

### Block Context

A **block context** defines the scope within which blocks are tracked and indexed — typically a combination of branch, platform, and project name. Blocks from previous builds sharing the same context can be reused in new builds, enabling deduplication across builds.

### Block Metadata

A Compact Binary object that describes the contents of a block. The only field the server validates is `rawHashes`:

- `rawHashes` — IoHashes of the uncompressed content of each chunk in the block, used for content-addressed deduplication. The upload is rejected with `400 Bad Request` ("Missing 'rawHashes' field in metadata") if this field is absent.

```
CbObject
  CbArray "rawHashes"   → IoHash[]
```

The server does not parse or interpret any other fields. Clients are free to include additional layout information (for example per-chunk lengths or offsets) in the same object — those fields are stored and returned verbatim but are a client-side convention, not validated or required by the service.

Uploading this metadata is what makes a block discoverable via the block listing endpoints.

### Block Index

A per-context index that tracks which blocks have been used in recent builds, sorted by most recently referenced. Clients can query this to find existing blocks suitable for reuse in new builds.

### Appendix Files

Small files attached to a build, typically written over the lifetime of the build rather than during its initial upload. A typical use case is a QA status file or test result summary that is written after the build has been tested. An appendix file can be uploaded as soon as the build exists, but it can only be read once the build is finalized. Appendix files are immutable once written — to change one you must delete it and re-upload (see [Upload Appendix File](#upload-appendix-file)). Appendix files are not individually access-controlled — they are protected by the same bucket-level access as the build itself. Their TTL is automatically set to match the build's TTL.

## Namespace and Bucket Conventions

Build namespaces typically identify **project, type, branch, and platform**, following `<project>.<type>.<branch>.<platform>`. For example:

```
my-game.builds.main.win64
my-game.builds.main.ps5
my-game.builds.release.win64
```

Each namespace contains client-selected buckets and build IDs. Branch and platform belong in the namespace name, so they do not need to be encoded only in the bucket. Bucket names should be stable and finite; do not generate them from timestamps or commit hashes. See [namespace naming conventions](namespaces.md#namespace-naming-convention).

## Search API

Builds can be searched using a MongoDB-style query syntax. Queries run against the Compact Binary metadata submitted when the build was created. A small set of build-metadata fields are always required at create time — `name`, `branch`, `baselineBranch`, `platform`, and `project` — because they form the build's [block context](#block-context) (`{project}.{branch}.{platform}`); a create request missing any of them is rejected with `400 Bad Request`. All other metadata fields are optional, but a field must be present in a build's metadata to be searchable against it.

### Basic Query

```json
{
  "query": {
    "platform": { "$eq": "ps5" },
    "changelist": { "$gt": 1337 }
  }
}
```

String comparisons are case-insensitive. String and numeric formats can be compared interchangeably (`"4" == 4`).

### Supported Operators

| Operator | Description |
|---|---|
| `$eq` | Equal to |
| `$neq` | Not equal to |
| `$in` | Value is in the supplied array |
| `$nin` | Value is not in the supplied array |
| `$gt` | Greater than (numeric or date values) |
| `$gte` | Greater than or equal (numeric or date values) |
| `$lt` | Less than (numeric or date values) |
| `$lte` | Less than or equal (numeric or date values) |
| `$and` | AND multiple conditions |
| `$or` | OR multiple conditions |

`$and` and `$or` wrap an object of conditions following MongoDB conventions:

```json
{
  "query": {
    "$or": {
      "changelist": { "$gt": 1337 },
      "platform": { "$eq": "ps5" }
    }
  }
}
```

### Options

An `options` object can be included alongside `query`:

| Option | Default | Description |
|---|---|---|
| `limit` | 500 | Maximum number of builds to return |
| `skip` | 0 | Number of builds to skip (for simple pagination) |
| `max` | 40000 | Maximum number of builds to consider |
| `maxTimeMS` | 120000 | Maximum processing time in milliseconds. Returns HTTP 408 with partial results on timeout. Set to `0` to disable the time limit. |
| `includeTTL` | false | Include each build's remaining TTL in the results |
| `includePartial` | false | Include builds that have not been finalized (only partially uploaded) |

By default, builds that have not been finalized are skipped and never appear in search results. Set `includePartial` to `true` to include partially uploaded builds as well.

### Cross-Bucket Search

The cross-bucket endpoint accepts a `bucketRegex` field to filter which buckets are included:

```json
{
  "bucketRegex": ".*\\.win64",
  "query": { "changelist": { "$gt": 1337 } },
  "options": { "limit": 500 }
}
```

Note that search runs in memory after database queries. Scoping to a specific bucket is more efficient than cross-bucket search for large datasets.

## Build Lifecycle

The typical workflow for uploading a build:

1. **Create the build** — register the build ID, block context, and searchable metadata.
2. **Upload blobs** — upload blob content for each part.
3. **Upload parts** — upload each named part, which returns a list of blob hashes still missing.
4. **Upload missing blobs** — upload any blobs reported as missing by the part upload.
5. **Finalize parts** — confirm each part is complete by finalizing it with the IoHash of its Compact Binary object.
6. **Finalize the build** — make the build visible in search results once all parts are complete.

If an upload fails part way through, restart it by repeating step 1 with the same build ID. This clears the parts recorded by the failed attempt; a part left behind from it would never be finalized and would block step 6 forever. Once step 6 has succeeded the build is read only and the ID can no longer be reused — a new upload needs a new build ID.

## API Reference

### Build Endpoints

#### Create Build
```
PUT /api/v2/builds/{namespace}/{bucket}/{buildId}
```
Registers a build. Establishes the block context and the metadata fields that will be indexed for search. Must be called before any parts are uploaded.

A finalized build is read only: creating a build with an id that has already been finalized returns `409 Conflict` and leaves the existing build untouched. Using the id of a build that exists but has *not* been finalized is instead treated as a retry of a failed upload — the metadata is replaced and every build part recorded by the previous attempt is dropped, so all parts must be uploaded again. Blobs that made it to the store on the previous attempt are kept, so the retry only re-uploads what is actually missing.

#### Finalize Build
```
POST /api/v2/builds/{namespace}/{bucket}/{buildId}/finalize
```
Marks the build as complete and makes it visible in search results. Must be called after all parts have been finalized. This is distinct from the part finalize endpoint.

#### Get Build
```
GET /api/v2/builds/{namespace}/{bucket}/{buildId}
```
Returns the build metadata and the list of all part IDs in the build. To get the files within a specific part, use the part endpoints below.

#### Delete Build
```
DELETE /api/v2/builds/{namespace}/{bucket}/{buildId}
```
Deletes a build and its parts. Can be used to manage build lifetime outside of the automatic TTL-based garbage collection.

#### Get Build TTL
```
GET /api/v2/builds/{namespace}/{bucket}/{buildId}/ttl
```
Returns the current remaining TTL of the build, in seconds, as a `ttl` field in a Compact Binary object. Returns `404 Not Found` if the build does not exist. Requires `ReadObject`.

#### Extend Build TTL
```
POST /api/v2/builds/{namespace}/{bucket}/{buildId}/updateTTL
```
Sets the TTL of the build and all its parts to the specified value. The request body is a Compact Binary object with a single `ttl` field giving the new lifetime in seconds. The value must be between 120 seconds (the minimum) and 31536000 seconds (one year, the maximum); values outside this range are rejected with `400 Bad Request`.

Unlike normal build writes (which require `WriteObject`/`WriteBuildPart`), this endpoint requires the higher-privilege `UpdateBuildTtl` permission. See [Garbage Collection](#garbage-collection) for details.

#### Upload Build Part Stats
```
PUT /api/v2/builds/{namespace}/{bucket}/{buildId}/parts/{partId}/stats
```
Records telemetry metrics for a build **part**. Intended for per-part metrics such as deduplication rate and upload duration. The values are emitted as service metrics once when the endpoint is called (and then dropped until it is called again); they are not stored on the build. Values are provided as a Compact Binary object containing a `floatStats` map of named double-precision floats. Requires `WriteObject`.

```
CbObject
  CbObject "floatStats"
    Double <statName>
```

#### Search Builds (within a bucket)
```
POST /api/v2/builds/{namespace}/{bucket}/search
```
Search for builds within a bucket. See [Search API](#search-api) for query syntax.

#### Search Builds (across buckets)
```
POST /api/v2/builds/{namespace}/search
```
Search for builds across all buckets in a namespace. Supports a `bucketRegex` field to limit which buckets are searched. See [Search API](#search-api) for details.

#### Copy Build
```
POST /api/v2/builds/{namespace}/{bucket}/{buildId}/copyBuild
```
Copies an existing build (its parts, blobs, blocks, and appendix files) into a new build, optionally in a different namespace and/or bucket. The copy is created with a freshly generated build ID and is automatically finalized. Requires `ReadObject` on the source build and `WriteObject` on the destination namespace/bucket.

The request body is a Compact Binary object:

| Field | Description |
|---|---|
| `newNamespace` | Destination namespace. Defaults to the source namespace. |
| `newBucket` | Destination bucket. Defaults to the source bucket. |
| `newBranch` | Overrides the `branch` metadata field on the copy. |
| `newProject` | Overrides the `project` metadata field on the copy. |
| `newPlatform` | Overrides the `platform` metadata field on the copy. |
| `newType` | Overrides the `type` metadata field on the copy. |
| `partsToCopy` | Array of part names to copy. Omit the field, or include `*`, to copy all parts. |

At least one of `newNamespace` or `newBucket` must be supplied and must differ from the source; otherwise the request is rejected with `400 Bad Request`. The response contains the new `buildId`.

---

### Build Part Endpoints

#### Upload Part
```
PUT /api/v2/builds/{namespace}/{bucket}/{buildId}/parts/{partId}/{partName}
```
Uploads a build part. `{partName}` is a descriptive label for the content (e.g. `executables`, `symbols`). Returns a list of blob hashes that are still missing and must be uploaded before the part can be finalized.

#### Finalize Part
```
POST /api/v2/builds/{namespace}/{bucket}/{buildId}/parts/{partId}/finalize/{hash}
```
Confirms a part is complete. `{hash}` is the IoHash of the part's Compact Binary object. Equivalent in concept to the DDC finalize operation.

#### Get Part
```
GET /api/v2/builds/{namespace}/{bucket}/{buildId}/parts/{partId}
```
Fetches the full build part.

#### Get Part File List
```
GET /api/v2/builds/{namespace}/{bucket}/{buildId}/parts/{partId}/fileList
```
Returns a filtered view of the part containing only file listing information: file names, sizes, filesystem metadata, and IoHashes of the raw (uncompressed) files.

---

### Blob Endpoints

#### Upload Blob
```
PUT /api/v2/builds/{namespace}/{bucket}/{buildId}/parts/{partId}/blobs/{hash}
```
Uploads a blob (an individual file or compressed buffer). Equivalent to blob upload in the DDC API.

#### Download Blob
```
GET /api/v2/builds/{namespace}/{bucket}/{buildId}/parts/{partId}/blobs/{hash}
```
Downloads a blob by its IoHash. Equivalent to blob download in the DDC API.

#### Multipart Blob Upload

Large blobs can be uploaded in parallel chunks using a three-step multipart flow. This is only available when the namespace's storage backend supports multipart uploads (for example S3-compatible object storage); otherwise the start request returns `400 Bad Request`. The chunk size to target is the `chunkSize` returned by [Create Build](#create-build) (default 32 MB).

All three routes also exist without the `/parts/{partId}` segment (`.../{buildId}/blobs/{hash}/...`). All require `WriteObject`.

1. **Start** — begin the upload and obtain an upload ID and per-chunk byte ranges:
   ```
   POST /api/v2/builds/{namespace}/{bucket}/{buildId}/parts/{partId}/blobs/{hash}/startMultipartUpload
   ```
   The request body is a Compact Binary object with a `blobLength` field giving the total blob size in bytes. The response contains an `uploadId`, a `blobName`, and a `parts` array; each entry describes a chunk with its `firstByte`, `lastByte`, `partId`, and a ready-to-use `queryString`.

2. **Upload each chunk** — send each chunk's bytes as `application/octet-stream`:
   ```
   PUT /api/v2/builds/{namespace}/{bucket}/{buildId}/parts/{partId}/blobs/{hash}/uploadMultipart?blobName={blobName}&uploadId={uploadId}&partId={partId}
   ```
   The `blobName`, `uploadId`, and `partId` query parameters come from the start response (the `queryString` field provides them pre-formatted). Pass `supportsRedirect=true` to allow the server to redirect the chunk upload straight to the storage backend when possible.

3. **Complete** — assemble the chunks into the final blob:
   ```
   POST /api/v2/builds/{namespace}/{bucket}/{buildId}/parts/{partId}/blobs/{hash}/completeMultipart
   ```
   The request body is a Compact Binary object with `blobName`, `uploadId`, the `partIds` array (in order), and an `isCompressed` flag. If any chunks are missing the response lists them in `missingParts` with a `400 Bad Request`; otherwise the assembled blob's hash is verified against `{hash}`.

---

### Block Endpoints

#### Upload Block
```
PUT /api/v2/builds/{namespace}/{bucket}/{buildId}/parts/{partId}/blocks/{hash}
```
Uploads a block (a packed blob containing multiple files). Without associated metadata, a block behaves as a plain blob. Metadata must be uploaded separately for the block to be discoverable via listing.

#### Upload Block Metadata
```
PUT /api/v2/builds/{namespace}/{bucket}/{buildId}/parts/{partId}/blocks/{hash}/metadata
```
Attaches metadata to a block. Once metadata is uploaded, the block appears in block listings and participates in the block index for deduplication. See [Block Metadata](#block-metadata) above for the required Compact Binary format.

#### Download Block
```
GET /api/v2/builds/{namespace}/{bucket}/{buildId}/parts/{partId}/blocks/{hash}
```
Downloads a block by its IoHash.

#### List Blocks
```
GET /api/v2/builds/{namespace}/{bucket}/{buildId}/parts/{partId}/blocks/listBlocks
```
Lists the metadata of all blocks within the [block context](#block-context) derived from the build's metadata (`{project}.{branch}.{platform}`). Used to find existing blocks that can be reused in new builds. Requires `EnumerateBucket`.

If no blocks are found in that context, the service automatically falls back to the context derived from the build's `baselineBranch` (`{project}.{baselineBranch}.{platform}`), so a new branch can still reuse blocks from the branch it was forked from.

Query parameters:

| Parameter | Default | Description |
|---|---|---|
| `count` | 5000 | Maximum number of blocks to return |
| `skip` | 0 | Number of blocks to skip (for pagination) |
| `maxConsidered` | 25000 | Maximum number of blocks to read from the index before applying `skip`/`count` |
| `sort` | true | Sort blocks by most recently referenced first. Set to `false` to skip sorting (cheaper for large contexts). |

#### Get Block Metadata
```
POST /api/v2/builds/{namespace}/{bucket}/{buildId}/parts/{partId}/blocks/getBlockMetadata
```
Fetches metadata for a set of blocks. The request body is a Compact Binary object with a `blocks` field containing the IoHashes to look up. The response contains a `blocks` field with the corresponding metadata. Response order is not guaranteed to match request order.

---

### Appendix File Endpoints

An appendix file can be uploaded as soon as the build exists, but it can only be *read* once the build is finalized — the finalized requirement is enforced on the read path, not the write path.

#### Upload Appendix File
```
PUT /api/v2/builds/{namespace}/{bucket}/{buildId}/appendix/{filename}
```
Uploads an appendix file. Requires `WriteObject`. Returns `400 Bad Request` only if the build does not exist. Appendix files are not overwritable: re-uploading a file that already exists returns `409 Conflict`. To replace an appendix file, delete it first. The file's TTL matches the build's TTL automatically.

#### Get Appendix File
```
GET /api/v2/builds/{namespace}/{bucket}/{buildId}/appendix/{filename}
```
Returns the content of the appendix file. Returns `404 Not Found` if the file is not present, and `400 Bad Request` if the build has not been finalized.

#### Delete Appendix File
```
DELETE /api/v2/builds/{namespace}/{bucket}/{buildId}/appendix/{filename}
```
Removes an appendix file.

#### List Appendix Files
```
GET /api/v2/builds/{namespace}/{bucket}/{buildId}/appendix
```
Returns the names of all appendix files for the build. Note that a separate request is required to read the content of each file; prefer requesting files by known name directly where possible.

---

## Access Control

Build parts support per-part access control, allowing different users to access different subsets of a build:

| Action | Description |
|---|---|
| `ReadBuildPart` | Read a build part |
| `WriteBuildPart` | Upload a build part |

Part-level visibility is configured under `Auth.Policies` using resources with `ResourceType: parts`; see the [resource-scope example](authentication.md#resource-scopes). Blob and block downloads check bucket-level `ReadObject`, without a part-membership check. Knowing a content hash therefore permits downloading its bytes with that permission, even when the corresponding part is hidden. This is intentional.

The enforcement granularity differs by operation, so configure your policies accordingly:

- **`ReadBuildPart` is enforced per part.** When listing a build's parts (`GET .../{buildId}`) or fetching a part's file list (`GET .../parts/{partId}/fileList`), the resource name checked is the **part name**. Build listings include only authorised parts; a file-list request for a denied part is rejected. (On `GET .../{buildId}`, a caller with access to no parts at all receives `403 Forbidden`.) On a direct part download (`GET .../parts/{partId}`), the resource name checked is the **`partId`** from the route.
- **`WriteBuildPart` on part upload is *not* per part.** Uploading a part (`PUT .../parts/{partId}/{partName}`) checks `WriteBuildPart` only at the namespace/bucket level — the part name is not used as the resource — so any caller allowed to write parts in the bucket may upload any named part.
- **Finalizing an individual part** (`POST .../parts/{partId}/finalize/{hash}`) authorises with `WriteObject`, not `WriteBuildPart`.

Finalizing a build requires `WriteObject` and `WriteBuildPart` for every part, checked by part name. If any part is denied, finalization returns `403` rather than finalizing a permitted subset.

Namespace/bucket-level `ReadObject` and `WriteObject` permissions apply to builds as a whole. Other build operations map to standard actions: deleting a build requires `DeleteObject`, searching requires `EnumerateBucket`, and extending a build's TTL requires `UpdateBuildTtl`.

See [Authentication](authentication.md) for general policy configuration.

## Garbage Collection

Blobs are kept alive by their build part. The build and all its parts share the same TTL and expire together.

TTL is configured per namespace:

```yaml
Namespaces:
  Policies:
    my-game.builds.main.win64:
      GcMethod: TTL
      DefaultTTL: "14.00:00:00"    # 14 days
```

The TTL of a specific build can be reset at any time via the [`updateTTL` endpoint](#extend-build-ttl), which applies the new value to the build and all of its parts. The TTL must be between 120 seconds and one year, and the operation requires the `UpdateBuildTtl` permission.

See [Garbage Collection](garbage-collection.md) for details.

## Replication

Build artifacts cannot be reconstructed locally if missing:

- **Speculative replication using `Version: Blobs`** copies build blobs proactively to all configured regions and is the primary replication mechanism.
- **On-demand replication** fetches a blob from a remote region if speculative replication has not yet caught up. This is recommended as a fallback for builds.

See [Replication](replication.md) for configuration details.

## Nginx Integration for Large Builds

For deployments that serve large builds, enabling the Nginx sidecar with `X-Accel-Redirect` provides a significant performance improvement. When enabled, UnrealCloudDDC instructs Nginx to serve blob data directly from the local filesystem cache without passing through the service process, reducing CPU usage substantially.

See [Operations](operations.md) for Nginx configuration details.
