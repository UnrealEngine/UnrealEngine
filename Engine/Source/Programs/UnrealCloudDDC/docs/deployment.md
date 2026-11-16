# Deployment

## Deployment Options

UnrealCloudDDC can be deployed in several ways depending on your infrastructure:

| Option | Recommended for |
|---|---|
| **Kubernetes with Helm** | Production deployments |
| **Docker Compose** | Local development and evaluation |
| **Standalone executable** | Custom environments or bare-metal |

Kubernetes is not required. However, the provided Helm charts make production deployment significantly easier and are the most tested path. Docker Compose files are provided for getting started quickly.

## Cloud Provider Support

UnrealCloudDDC supports the following cloud providers for blob storage:

- **Amazon Web Services** (S3)
- **Microsoft Azure** (Azure Blob Storage)
- **Google Cloud Platform** (GCS via S3-compatible interface)

Pull requests for additional provider support are welcome.

## Recommended Production Stack

For a production deployment, the recommended combination is:

| Component | Recommendation |
|---|---|
| Metadata database | **ScyllaDB** |
| Blob storage | **Amazon S3** or **Azure Blob Storage** |
| Local cache | **Filesystem** on a local NVMe disk per node |

ScyllaDB is the recommended metadata backend. MongoDB has known performance issues that are not being actively addressed. For blob storage, either S3 or Azure Blob Storage works equally well — choose based on your existing cloud infrastructure.

For Galileo migration and DataStore operation, use the [DataStore guide](datastore.md). It includes configuration for both the API and worker roles and the current feature limits.

## Multi-Region Deployment

A multi-region cluster means running independent UnrealCloudDDC deployments in two or more geographic regions, with regional object storage and Scylla datacenters sharing the replicated metadata keyspace. Scylla replicates metadata; Jupiter replicators copy blobs.

Multi-region deployment is the primary reason to use UnrealCloudDDC. Even for a studio with a single office, deploying a second region (e.g. a cloud region close to your office) allows remote workers to pull data from a nearby cloud endpoint rather than from an office network.

See [Replication](replication.md) for how to connect regions together.

## Single-Region Deployment

Single-region deployment is supported and can be useful for teams where all users connect from a single geographic area but cannot use Zen Shared DDC (e.g. fully remote teams in a single time zone with no shared local network).

In this case, replication between regions is not needed and can be disabled.

## Official Releases

Container images and Helm charts for official releases are published to the GitHub Container Registry:

```
ghcr.io/epicgames/unreal-cloud-ddc
```

Container images are tagged with the release version (e.g. `1.4.0`).

The Helm chart is published as a separate OCI artifact and carries its own independent chart version (see `version:` in `Helm/UnrealCloudDDC/Chart.yaml`, e.g. `0.4.0`), not the container image version. The published chart appends a `+helm` build-metadata suffix to that chart version (e.g. `0.4.0+helm`). The chart version moves independently of the image tag, so pin the two separately: the chart `--version` selects the chart, and `image.tag` in your values file selects the container image the chart deploys.

### Choosing a Version

For most teams, use the [published container images](https://github.com/orgs/EpicGames/packages/container/package/unreal-cloud-ddc). They are built from Main and receive ongoing maintenance, including third-party dependency updates and security fixes.

If building from source, use the latest Main version. UnrealCloudDDC is maintained as a continuously developed service; engine release branches do not receive the same ongoing maintenance and can retain dependency versions whose issues have already been fixed on Main. The service is deployed independently of Unreal Engine, so its version does not need to match the engine release used by your projects.

If maintaining a custom image, regularly update its source and dependencies and rebuild it. Monitor advisories for the images and dependencies you deploy.

## Kubernetes Deployment

### Prerequisites

- A running Kubernetes cluster
- Helm 3.x
- A ScyllaDB cluster accessible from the Kubernetes nodes
- An S3 or Azure Blob Storage bucket
- An OIDC-compatible identity provider

### Installing with Helm

Pull the Helm chart for the release you want to deploy:

```bash
helm pull oci://ghcr.io/epicgames/unreal-cloud-ddc --version 0.4.0+helm --untar
```

The `--version` here is the chart version (with its `+helm` build-metadata suffix), which is independent of the container image release tag. Substitute the chart version you want to deploy.

The chart ships example values files. We recommend keeping a base values file for settings shared across all regions, plus one per-region file for anything unique to a single region (connection strings, datacenter names, keyspace suffixes). Copy the base example to start:

```bash
cp unreal-cloud-ddc/example-values-base.yaml my-values.yaml
```

For each region, create a per-region file modelled on `unreal-cloud-ddc/example-values-ABC.yaml`. (There is no `example-values.yaml`; the examples are `example-values-base.yaml` and a per-region `example-values-ABC.yaml`.)

Key values to configure:

```yaml
# Container image
image:
  repository: ghcr.io/epicgames/unreal-cloud-ddc
  tag: "1.4.0"

# Number of replicas per region
replicaCount: 3

# Cloud provider (drives which blob storage backend is used)
global:
  siteName: my-studio-us-east-1
  cloudProvider: "AWS"   # or "Azure"
  awsRegion: "us-east-1"
  awsRole: AssumeRoleWebIdentity   # use IAM roles for service accounts

  # Authentication
  auth:
    enabled: true
    defaultScheme: Bearer            # must match a key under schemes
    schemes:
      Bearer:
        implementation: JWTBearer    # SchemeImplementations: JWTBearer, Okta, ServiceAccount
        jwtAuthority: "https://your-oidc-provider"
        jwtAudience: "unreal-cloud-ddc"
    policies:
      - Name: ddc-users
        Claims: ["groups=ddc-users"]
        Actions: [ReadObject, WriteObject]
        Scope:
          Namespaces:
            - Values: [my-studio.ddc]
          Buckets:
            - Values: ["*"]
  namespaces:
    Policies:
      my-studio.ddc:
        OnDemandReplication: false
        StoragePool: my-studio
        GcMethod: LastAccess
        IsPublicNamespace: true

# Per-deployment config (Scylla, S3/Azure, GC, etc.)
config:
  Scylla:
    ReplicationLogTimeToLive: "7.00:00:00"
    ConnectionString: "Contact Points=scylla-host;Default Keyspace=jupiter"
    LocalDatacenterName: datacenter1
    LocalKeyspaceSuffix: dc1

  S3:
    BucketName: my-ddc-bucket
    # ConnectionString defaults to "AWS" when using IAM roles
```

> **`Jupiter.CurrentSite` is required for every deployment** and must be globally unique across all of your sites. It identifies this region/site for replication. Set **`global.siteName`** in Helm values. Setting only `config.Jupiter.CurrentSite` does not satisfy the template's required site check.

Install the chart:

```bash
helm install unreal-cloud-ddc ./unreal-cloud-ddc -f my-values.yaml
```

### Verify a First Write and Read

After provisioning the bucket for the namespace's storage pool, obtain a token whose claims match the configured policy. The example below uses `curl` and the BLAKE3 `b3sum` utility; set `JUPITER_URL` to your HTTPS service URL and `JUPITER_TOKEN` to that token. Use a disposable namespace/bucket or a unique key for repeated checks.

```bash
printf 'Jupiter deployment check' > payload.bin
payload_hash=$(b3sum payload.bin | cut -c1-40)
ref_url="$JUPITER_URL/api/v1/refs/my-studio.ddc/deployment-check/$payload_hash"

curl --fail-with-body -X PUT "$ref_url" \
  -H "Authorization: Bearer $JUPITER_TOKEN" \
  -H 'Content-Type: application/octet-stream' \
  -H 'Accept: application/json' \
  -H "X-Jupiter-IoHash: $payload_hash" \
  --data-binary @payload.bin

curl --fail --head "$ref_url" \
  -H "Authorization: Bearer $JUPITER_TOKEN"
curl --fail "$ref_url" \
  -H "Authorization: Bearer $JUPITER_TOKEN" \
  -H 'Accept: application/octet-stream' -o downloaded.bin
cmp payload.bin downloaded.bin
```

The write should return an empty `needs` list, `HEAD` should return 200, and the downloaded bytes should match. Repeat the read through another API pod. Use a valid token without a matching DDC grant to confirm that the same request returns 403; omitting authentication should return 401 when auth is enabled. This checks both backend access and policy enforcement. For the Compact Binary dependency protocol used by DDC clients, see [DDC](ddc.md#upload-and-finalization-protocol).

### Application Settings vs. Helm Values

| Application setting | Helm value |
|---|---|
| `Jupiter.CurrentSite` | `global.siteName` |
| `UnrealCloudDDC.<selector>` | `config.<selector>` and `worker.config.<selector>` |
| `Namespaces.Policies` | `global.namespaces.Policies` |
| `Auth.Policies` | `global.auth.policies` |
| `Cluster.Peers` | `global.cluster.Peers` |
| `ServiceCredentials` | `global.ServiceCredentials` |
| `Replication.Replicators[].NamespaceToReplicate` | `config.Replication.Replicators[].Namespace` (or under `worker.config`) |
| `Filesystem.RootDir` | Derived from `persistence.mountPath` plus `/Blobs` |

The snippets above extend the chart's base values. Add a matching namespace storage policy under `global.namespaces.Policies` and an authorization policy under `global.auth.policies`; a successful login alone does not grant DDC access. Render with `helm template` and inspect both role ConfigMaps before installing. Set `Version: Blobs` on every payload replicator: the application and chart still default to legacy Refs. Keep deprecated snapshot generation disabled. The seven-day blob replication history and recovery limits are described in [Replication](replication.md#history-window-and-recovery).

### Local Filesystem Cache

Each Kubernetes node should have a local NVMe disk mounted for the filesystem cache. Shared volumes (e.g. NFS, EFS) are not suitable — they do not provide the I/O performance required for the cache layer.

Configure the cache in your values file:

```yaml
config:
  Filesystem:
    MaxSizeBytes: 536870912000   # 500 GB
  GC:
    RunFilesystemCleanup: true
persistence:
  enabled: false
  mountPath: /data
  volume:
    hostPath:
      path: /mnt/nvme/jupiter
      type: DirectoryOrCreate
```

This example assumes `/mnt/nvme` is the provisioned local disk on every eligible node. The chart derives the payload cache path as `persistence.mountPath + /Blobs`, here `/data/Blobs`; it ignores `config.Filesystem.RootDir`. Use separate per-pod directories when multiple pods share a node. Inspect `GC.RunFilesystemCleanup` in the rendered config for every role using that cache.

### Worker Deployment

The chart can deploy an optional, separate **worker** deployment that runs background tasks (garbage collection, replication, consistency checks) off the API serving path. Running the worker is **recommended for production**, as it keeps the API pods responsive by moving scheduled work onto dedicated pods.

Enable it in your values file:

```yaml
worker:
  enabled: true   # default is false
```

The worker runs background services that rely on leader election. The worker uses **static** leader election (one designated worker does the scheduled work at a time), while the API pods run with leader election effectively off so they never pick up background tasks. See [Operations](operations.md) for how leader election and the background services behave.

Any configuration override you set for the API deployment that also applies to background work must be **duplicated** under the worker's own config block, unless it lives under the shared `global:` section. Most commonly this means repeating connection-string config such as `Scylla` and `S3`:

```yaml
worker:
  enabled: true
  config:
    Scylla:
      ReplicationLogTimeToLive: "7.00:00:00"
      ConnectionString: "Contact Points=scylla-host;Default Keyspace=jupiter"
      LocalDatacenterName: datacenter1
      LocalKeyspaceSuffix: dc1
    S3:
      BucketName: my-ddc-bucket
```

For DataStore-enabled workers, the chart defaults Ref/Blob/Cid to remote execution through the
API's `<fullname>-internal` ClusterIP Service. Keep `worker.config.DataStore.RemoteTables: []` during
an API-first upgrade or to retain local execution. Galileo continues using Scylla for its existing
responsibilities. See [remote DataStore Helm configuration](datastore.md#helm-routing-and-worker-defaults)
for prerequisites, table subsets, a separate API installation and rollback.

### Secrets

Sensitive configuration fields should not be written in clear text into your values files or Kubernetes objects. The following fields support resolving their value from a cloud secret store:

- `Scylla.ConnectionString`
- `Azure.ConnectionString`
- `ServiceCredentials.OAuthClientId`
- `ServiceCredentials.OAuthClientSecret`

Instead of a literal value, provide a reference using one of the cloud-specific formats:

| Cloud | Format | Example |
|---|---|---|
| AWS Secrets Manager | `aws!<arn>\|<value>` | `aws!arn:aws:secretsmanager:us-east-1:123456789012:secret:ddc-scylla\|connection_string` |
| Azure Key Vault | `akv!<vault>\|<secret>` | `akv!ddc-storage-keyvault\|scylla-connection-string` |

A raw string is still accepted for evaluation, but is not recommended for production because it puts the secret in clear text in your values files, Kubernetes objects, and logs.

### Multi-Region Configuration

Each region runs its own service deployment and object storage. The shared Scylla metadata keyspace spans the participating datacenters, while transaction logs use local keyspaces. Two things in particular differ per region:

- **`Jupiter.CurrentSite`** must be set to a value that is unique across every region (see above).
- **ScyllaDB local-keyspace settings** must be configured per region — `LocalDatacenterName`, `LocalKeyspaceSuffix`, and the per-region `LocalKeyspaceReplicationStrategy`. The local keyspace holds data that is unique to a region and is not replicated across the cluster.

Keep shared settings in your base values file and put these per-region values in a separate region file (modelled on `example-values-ABC.yaml`). See [Storage Backends](storage-backends.md) and [Configuration](configuration.md) for the full Scylla local-keyspace configuration, and [Replication](replication.md) for connecting regions together.

When adding a region to an existing deployment, follow Scylla's [procedure for adding a datacenter](https://docs.scylladb.com/stable/operating-scylla/procedures/cluster-management/add-dc-to-existing-dc.html), including the required keyspace replication changes and repair. Keep the shared metadata keyspace replicated across participating datacenters and each regional transaction-log keyspace local to its own datacenter. Jupiter's replication-strategy settings apply only when creating keyspaces; changing them does not alter existing keyspaces. Update `Cluster.Peers` on all deployments and configure the required `Version: Blobs` replication relationships for the new region.

## Docker Compose Deployment

Docker Compose configurations are provided in the `Composes/` directory for local development and evaluation:

| File | Purpose |
|---|---|
| `docker-compose.yml` | Base configuration with ScyllaDB and filesystem storage |
| `docker-compose-aws.yml` | Override for S3 blob storage |
| `docker-compose-azure.yml` | Override for Azure Blob Storage |
| `docker-compose-tests.yml` | Test infrastructure prerequisites |

To start a local instance with S3:

```bash
docker-compose \
  -f Composes/docker-compose.yml \
  -f Composes/docker-compose-aws.yml \
  up
```

Replace the AWS override with `Composes/docker-compose-azure.yml` to evaluate Azure Blob Storage. The supplied local configuration disables authentication for evaluation; configure [authentication and authorization](authentication.md) before exposing a deployment to users.

## Standalone Executable

UnrealCloudDDC can be built and run as a standard .NET 10 application:

```bash
dotnet publish Jupiter/Jupiter.csproj -c Release -o ./out
./out/Jupiter
```

Configure actual HTTP bindings as well as their access tiers. For example, `ASPNETCORE_URLS="http://+:80;http://+:8008;http://+:8080"` binds the three default ports; the `Jupiter.*ApiPorts` lists classify incoming ports and do not create listeners. Set bindings and tier lists together, and use TLS termination at your ingress or configure Kestrel TLS for direct exposure.

Configuration is loaded from YAML files and environment variables. See [Storage Backends](storage-backends.md) and [Authentication](authentication.md) for the main configuration options.

## Configuration Files

UnrealCloudDDC loads configuration from the following sources, in order of priority (later overrides earlier):

1. `appsettings.json` — base defaults (**required**)
2. `appsettings.<env>.json` — selected by the `ASPNETCORE_ENVIRONMENT` environment variable (default `Production`, giving `appsettings.Production.json`); optional
3. `appsettings.<mode>.yaml` — selected by the `JUPITER_MODE` environment variable (default `DefaultMode`, giving `appsettings.DefaultMode.yaml`); optional
4. `<configRoot>/appsettings.Local.yaml` — a local override file; optional. `configRoot` is `/config` on Linux and `<current-directory>/config` on Windows
5. Environment variables

There is **no** `--Preset` command-line flag. Which YAML/JSON files are layered in is driven entirely by the `JUPITER_MODE` and `ASPNETCORE_ENVIRONMENT` environment variables described above. Environment variables also override individual keys directly — nested keys use a double underscore, e.g. `Jupiter__CurrentSite` or `Scylla__ConnectionString`.

### Modes vs. the Local override

It is easy to confuse two different files here:

| File | Selected by | Purpose |
|---|---|---|
| `appsettings.Cache.yaml` | `JUPITER_MODE=Cache` | A **mode** profile. Cache mode stores locally and relays reads/writes to an upstream UnrealCloudDDC instance. Setting `JUPITER_MODE=Cache` layers in `appsettings.Cache.yaml`. |
| `appsettings.Local.yaml` | always loaded from `<configRoot>` if present | A local **override** file, not a mode. The provided Docker Compose files mount a local `appsettings.Local.yaml` into the container at `/config/appsettings.Local.yaml`. It is layered on top of whatever mode is active. |

So `Cache` is a `JUPITER_MODE` profile (`appsettings.Cache.yaml`), whereas `Local` is the `/config/appsettings.Local.yaml` override mounted by Docker Compose — it is not a `JUPITER_MODE` value.

See [Storage Backends](storage-backends.md) and [Authentication](authentication.md) for the main configuration options.
