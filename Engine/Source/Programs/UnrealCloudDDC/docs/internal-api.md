# Internal API

> **Warning:** The endpoints on this page are service-internal and administrative. They are not part of the client-facing DDC or builds API and should not be called by normal clients.
>
> - The **replication** and **transaction-log** endpoints are bound to the **internal port** and must **never** be exposed to the internet. The transaction log allows broad enumeration of all content in a namespace, and requires transaction-log grants in addition to authentication.
> - The **admin** endpoints under `/api/v1/admin` require the `AdminAction` permission, and `GET /api/v1/admin/settings` returns the full live configuration, which may contain secrets.

## Admin API

The Admin API is served by the `AdminController` under the route prefix `/api/v1/admin`. These endpoints are administrative and are intended for operators and debugging, not for normal client traffic. Every admin endpoint requires a token that grants the `AdminAction` action on the global scope (the whole deployment, not a single namespace). A token without `AdminAction` receives a `403 Forbidden`.

| Method | Path | Permission | Description |
|---|---|---|---|
| `POST` | `/api/v1/admin/refCleanup` | `AdminAction` | Manually trigger a cleanup pass over refs (last-access / GC) |
| `GET` | `/api/v1/admin/settings` | `AdminAction` | Dump the full live effective configuration |

### POST /api/v1/admin/refCleanup

Manually triggers a cleanup of ref records based on last-access time. This is the same work that runs automatically as a background service (see [Garbage Collection](garbage-collection.md)), so the only reason to call it directly is debugging or to force an immediate pass.

The response reports how many records were removed:

```json
{
  "countOfRemovedRecords": 42
}
```

### GET /api/v1/admin/settings

Dumps every configuration section currently in use, with all keys resolved to their effective values. This is useful for confirming which settings actually took effect after the layered configuration sources have been merged (see [Configuration sources](#configuration-sources) below).

```json
{
  "settings": {
    "Jupiter": { "CurrentSite": "us-east", "InternalApiPorts": ["8080"] },
    "Namespaces": { "...": "..." }
  }
}
```

> **Warning:** This endpoint returns the configuration verbatim, including any secrets present in the configuration (for example `ServiceCredentials.OAuthClientSecret` or `ServiceAccounts` tokens). Treat its output as sensitive and restrict access to it accordingly.

### Per-ref replication introspection

The `ReferencesController` (route prefix `/api/v1/refs`) exposes an administrative endpoint for inspecting where a single ref's blobs are present across all known regions:

| Method | Path | Permission | Description |
|---|---|---|---|
| `GET` | `/api/v1/refs/{namespace}/{bucket}/{key}/replicationState` | `AdminAction` | Report which regions hold each blob referenced by this ref |

Unlike the `/api/v1/admin` endpoints, the permission here is checked against the namespace/bucket scope of the ref rather than the global scope, but it still requires `AdminAction`.

The response lists every blob referenced by the ref and, for each blob, whether it exists in each known region:

```json
{
  "ns": "my-studio.ddc",
  "bucket": "shaders",
  "key": "iamavalidkey",
  "blobsPerRegion": {
    "0123...": { "us-east": true, "eu-west": false }
  }
}
```

This is primarily a diagnostic tool for investigating why a ref is reported as present (or missing) in a particular region — for example, to confirm that replication has copied all of a ref's blobs to a destination region.

## Replication internal APIs

Two further internal APIs underpin cross-region replication. Both controllers are decorated with the internal-port filter, so requests to them on any other port return `404 Not Found` (see [The internal port](#the-internal-port) below). Their full documentation lives in [Replication](replication.md); they are only summarised here so they can be cross-referenced.

| Route prefix | Purpose | Documented in |
|---|---|---|
| `/api/v1/replication-log` | Blob-log enumeration for the recommended Blobs strategy; also exposes legacy Refs/snapshot routes | [Replication](replication.md) |
| `/api/v1/g` | Replicator-state control — lets a replicator read and reset its position in a source region's transaction log | [Replication](replication.md) |

These endpoints require `ReadTransactionLog` (and `WriteTransactionLog` for the operations that advance or reset state) on the replicated namespace. See [Authentication and Authorization](authentication.md) for how to grant those actions to a replication credential.

## DataStore Segment API

| Method | Path | Permission |
|---|---|---|
| `GET` | `/api/v1/replication-log/datastore/{type}/segments` | Global `ReadTransactionLog` |
| `GET` | `/api/v1/replication-log/datastore/{type}/{keyspace}/{prefix}/{segmentId}` | Global `ReadTransactionLog` |

These internal-only endpoints enumerate and download metadata segments across keyspaces. They use `Auth.Acls` through the global authorization handler, independently of `UseLegacyConfiguration`; namespace-scoped `Auth.Policies` grants do not substitute for that grant. See [DataStore replication](datastore.md#cross-region-replication) for configuration and transfer scope.

## Native DataStore Table API

`/api/v2/datastore/{table}` serves native Ref, Blob and Cid record operations on locally owned API
tables. It is restricted to the internal listener and global `Auth.Acls` grants. GET uses `ReadDataStore`;
PUT, DELETE, refresh and merge use `WriteDataStore`. Compact Binary is used by remote tables; JSON is
available for debugging. Ref DELETE writes a versioned tombstone; CID DELETE returns `400 unsupported_operation`
until CID tombstones are supported. Import receipts, table scans and bulk deletion are not remote table operations.

The Helm chart exposes the API's existing internal listener through an optional `<fullname>-internal`
ClusterIP Service (`internalService.enabled`, default `true`). It selects ready API pods and targets
`internal-http`; `internalService.port` defaults to 8080. The worker can use this generated endpoint or
an explicit base URL for another internal Service. See [remote table execution](datastore.md#remote-table-execution)
for configuration and [native grants](authentication.md#global-datastore-replication-grants) for access.

## The internal port

UnrealCloudDDC listens on three logical ports with different trust levels — public, corp, and internal. The internal port is for service-to-service communication and hosts the replication and transaction-log endpoints described above.

The set of ports treated as internal is configured under the `Jupiter` section:

```yaml
Jupiter:
  CurrentSite: "us-east"      # required; globally unique site identity
  InternalApiPorts: [8080]    # default
  CorpApiPorts: [8008]        # default
  PublicApiPorts: [80]        # default
```

Endpoints marked internal are only served when the request arrives on a port listed in `InternalApiPorts`. A request for an internal endpoint received on the corp or public port is rejected with `404 Not Found`, so the endpoint is effectively invisible from outside the cluster.

This is enforced at the port level and is independent of authentication: even a caller holding a valid token (and even `AdminAction`) cannot reach the replication or transaction-log endpoints unless the request lands on an internal port. Note that the `/api/v1/admin` endpoints are **not** restricted to the internal port — they are reachable on any port but are gated by the `AdminAction` permission instead.

For most deployments the internal port is reachable only within the cluster network (or equivalent), the corp port only from a trusted/VPN network, and the public port from the internet. See [Authentication and Authorization](authentication.md#port-access-model) for the full port access model and [Architecture](architecture.md#ports) for how the ports map onto a multi-region deployment.

## Configuration sources

The effective configuration dumped by `GET /api/v1/admin/settings` is the result of merging several configuration sources, applied in order (later sources override earlier ones):

1. `appsettings.json` (required)
2. `appsettings.<ASPNETCORE_ENVIRONMENT>.json` — environment defaults to `Production`
3. `appsettings.<JUPITER_MODE>.yaml` — mode defaults to `DefaultMode`
4. `<configRoot>/appsettings.Local.yaml` — `configRoot` is `/config` on Linux
5. Environment variables

There is no `--Preset` command-line flag; the YAML profile is selected by the `JUPITER_MODE` environment variable and the JSON environment profile by `ASPNETCORE_ENVIRONMENT`. See [Deployment](deployment.md) for details on choosing a mode and environment.
