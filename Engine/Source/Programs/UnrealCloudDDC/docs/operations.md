# Operations

## Health Checks

UnrealCloudDDC exposes standard health check endpoints:

| Endpoint | Purpose |
|---|---|
| `GET /health/live` | Liveness probe — static endpoint that returns 200 whenever the process is running. This is what the default Kubernetes liveness probe targets. |
| `GET /health/ready` | Readiness probe — static endpoint that returns 200 whenever the process is running. This is what the default Kubernetes readiness probe targets. |
| `GET /api/v1/status` | Service version, capabilities, and build information (requires authentication) |
| `GET /api/v1/status/peers` | Information about peer regions, including measured latency (requires authentication) |
| `GET /api/v1/status/servers` | IP-based endpoint discovery — returns the cache and server endpoints to use based on the caller's IP (requires authentication) |

The `/health/live` and `/health/ready` endpoints are intentionally static: they report only that the process is up, which is what the Helm chart wires the default liveness and readiness probes to. They do not inspect the state of individual background services.

The `/api/v1/status` endpoints are served by the status controller, which is protected by authorization — all three require an authenticated request.

> **Note:** When the experimental DataStore backend is enabled, none of these endpoints answer during startup: the DataStore reconciles its state against the object store *before* the web host binds its http ports, so probes fail with a connection refused rather than with an HTTP error and the pod cannot become Ready until startup finishes. `startupProbe.periodSeconds` × `startupProbe.failureThreshold` is how long that is tolerated; exceeding it kills the container, which restarts and reconciles again, so an undersized budget crash-loops rather than eventually recovering. Size that budget from the reconcile duration you actually see, using the always-on log lines `Starting data store reconcile with object store` and `Finished data store reconcile with object store in {ElapsedMs} ms`, or the `datastore.startup.reconcile.duration` metric. Namespaces that set `SpeculativelyHydrateOnStartup` (see [Namespaces](namespaces.md)) make the window considerably longer.

For administrative and operational HTTP endpoints (for example, triggering maintenance actions), see the [Internal API](internal-api.md) reference.

## Metrics and Observability

UnrealCloudDDC is instrumented with **OpenTelemetry** and exports metrics and traces over OTLP. OpenTelemetry is configured via standard environment variables:

```bash
OTEL_SERVICE_NAME=unreal-cloud-ddc
OTEL_EXPORTER_OTLP_ENDPOINT=http://otel-collector:4317
```

With `OpenTelemetry.Enabled: true` (the default), the OTLP exporter is registered for both traces and metrics, so pointing `OTEL_EXPORTER_OTLP_ENDPOINT` at your collector is sufficient to start receiving telemetry.

> **Note:** `OTEL_SERVICE_NAME` only tags outbound HTTP-client spans (they are named `<value>-http-client`). The OpenTelemetry resource itself uses a fixed service name (`UnrealCloudDDC`) and service namespace (`Jupiter`); these are not affected by `OTEL_SERVICE_NAME`.

Structured logs are emitted via **Serilog** in JSON format, suitable for ingestion by any log aggregation system.

When the `DD_AGENT_HOST` environment variable is set, the service additionally enriches each log event with `dd.trace_id` and `dd.span_id` properties (derived from the current OpenTelemetry trace and span IDs). This lets Datadog correlate logs with traces. If `DD_AGENT_HOST` is unset, no Datadog-specific properties are added.

Log verbosity can be controlled per component:

```yaml
Serilog:
  MinimumLevel:
    Default: Information
    Override:
      Microsoft: Warning
      System: Warning
```

## Leader Election

Leader-gated tasks, including orphan/ref cleanup, consistency checks, and replication, run on the elected instance. The deprecated snapshot service is also leader-gated, but should remain disabled. Filesystem cache eviction runs per process when enabled. DataStore flushes, segment collection, hydration, and rebuilds also run per process; see [DataStore operations](datastore.md).

### Kubernetes Leader Election

When running in Kubernetes without a dedicated worker pod, leader election uses a Kubernetes ConfigMap lock. Only the pod holding the lease runs background tasks.

```yaml
UnrealCloudDDC:
  LeaderElectionImplementation: Kubernetes

Kubernetes:
  Namespace: my-namespace          # Kubernetes namespace where the ConfigMap lock is created
  ConfigMapName: jupiter-leader-configmap
  PodName: my-pod-name             # typically injected via the Kubernetes downward API
```

The pod's service account requires permission to create, get, and update ConfigMap objects in the configured namespace.

### Static Leader Election

Static mode treats the instance as always being the leader. This is appropriate for any deployment where only one instance runs background tasks at a time.

**The recommended production setup is a dedicated worker pod with static leader election.** In this topology, a single pod handles leader-gated maintenance while the API pods continue serving requests and running their own local-cache and DataStore work. Because the worker pod is the sole instance performing leader-gated work, there is no need for distributed leader election — static mode is correct by construction.

```yaml
UnrealCloudDDC:
  LeaderElectionImplementation: Static
```

### Disabled

In `Disabled` mode, **no instance is ever the leader**. Leader-gated background tasks — garbage collection, ref cleanup, replication, and consistency checks — therefore **never run** on that instance.

Use `Disabled` on API pods when a dedicated worker handles leader-gated tasks, or for short-lived evaluations that do not need them. Ensure some instance is the active leader when the deployment relies on replication or cleanup.

```yaml
UnrealCloudDDC:
  LeaderElectionImplementation: Disabled
```

## Nginx Integration

### Purpose

UnrealCloudDDC supports an optional **Nginx sidecar** that improves performance when serving large blobs from the local filesystem cache. When a blob is stored on the local filesystem, UnrealCloudDDC can respond with an `X-Accel-Redirect` header instead of reading and streaming the file itself. Nginx intercepts this header and serves the file directly using zero-copy file transfer, bypassing the service process entirely for the data path.

This reduces CPU usage significantly for large file downloads and is especially beneficial when serving build artifacts.

### Enabling the Redirect

The `X-Accel-Redirect` behaviour is controlled application-side by the `Nginx` configuration section:

```yaml
Nginx:
  UseNginxRedirect: true                          # default: false
  NginxRootPath: /nginx-blobs                      # default: /nginx-blobs
  RequiredNginxHeader: X-Jupiter-XAccel-Supported  # default: X-Jupiter-XAccel-Supported
```

- `UseNginxRedirect` — must be `true` for the service to ever emit an `X-Accel-Redirect`. Defaults to `false`, so the optimisation is off unless explicitly enabled.
- `NginxRootPath` — the internal Nginx location prefix prepended to the blob's local path in the `X-Accel-Redirect` header. It must match the `location` block configured in Nginx (default `/nginx-blobs`).
- `RequiredNginxHeader` — the request header that must be present for a redirect to be issued. Nginx sets this header on requests it proxies, so only requests that actually came through Nginx are redirected; direct requests are served normally. Defaults to `X-Jupiter-XAccel-Supported`.

A redirect is only emitted when all of the following hold: `UseNginxRedirect` is `true`, the blob is available on the local filesystem, the request carries the `RequiredNginxHeader`, and the file exists on disk. Otherwise the service streams the blob itself.

### When to Use It

The Nginx sidecar is most valuable when:
- The filesystem storage backend is in use as a cache layer
- Build artifacts (large files) are being served frequently
- CPU is a bottleneck on the service pods

For pure DDC workloads with small blobs, the benefit is smaller.

### Kubernetes Configuration

The Helm chart includes an option to deploy Nginx as a sidecar container on each pod:

```yaml
nginx:
  enabled: true   # default: false
```

When `nginx.enabled` is `true`, the chart generates an Nginx configuration whose blob-serving `location` (`/nginx-blobs`) aliases `<mountPath>/Blobs`, where `<mountPath>` is `persistence.mountPath` (default `/data`). With the defaults, Nginx serves redirected blobs from `/data/Blobs`. The chart also injects the `X-Jupiter-XAccel-Supported` header on proxied requests, matching the application's default `RequiredNginxHeader`.

There is no separate `nginx.internalCachePath` value — the served path is derived from `persistence.mountPath`. Because both the UnrealCloudDDC container and the Nginx sidecar use that same volume, Nginx can read the files the service redirects to without any additional configuration.

### Docker Compose Configuration

A Nginx service is included in the provided Docker Compose files. In that context it primarily acts as a load balancer across multiple UnrealCloudDDC instances for local testing. The `X-Accel-Redirect` optimisation can also be enabled in Docker Compose by mounting the cache volume into the Nginx container and configuring the appropriate location block.

## Scaling

UnrealCloudDDC is stateless with respect to request handling — any instance can serve any request. Scale horizontally by increasing the replica count. Instances share metadata and payload stores. DataStore additionally uses regional Redis logs/events and maintains per-process in-memory tables, so scaling changes memory requirements and startup load.

```yaml
# Helm values
replicaCount: 5
```

### Resource Recommendations

- **CPU**: Primarily I/O bound. CPU usage is low unless Nginx `X-Accel-Redirect` is not used for large file serving.
- **Memory**: Increase if the payload buffering service spills to disk frequently (visible in logs).
- **Disk**: Local NVMe SSD for the filesystem cache. Size the cache to hold a working set for your team — a few hundred GB is a typical starting point.

## Peer Discovery

**The same-region Peer storage backend is experimental and should not be used.** The discovery settings below are a reference for existing configurations. Cross-region blob replication uses `Cluster.Peers` instead; see [Replication](replication.md). Keep cross-region on-demand replication disabled for DDC namespaces.

### Kubernetes Service Discovery

Kubernetes peer discovery reuses the `Kubernetes` config section (shared with leader election). Pods are discovered via the label selector configured in `PeerPodLabelSelector` (default: `app.kubernetes.io/name=unreal-cloud-ddc`).

```yaml
UnrealCloudDDC:
  ServiceDiscoveryImplementation: Kubernetes

Kubernetes:
  Namespace: my-namespace
  PeerPodLabelSelector: "app.kubernetes.io/name=unreal-cloud-ddc"
```

### Static Discovery

For non-Kubernetes environments:

```yaml
UnrealCloudDDC:
  ServiceDiscoveryImplementation: Static

ServiceDiscovery:
  Peers:
    - "http://instance-1:8080"
    - "http://instance-2:8080"
```

## Region Recovery

The operating model relies on persistent object storage and surviving regions, without a separate backup requirement. Persistent storage preserves retained bytes; it does not recreate deleted objects or metadata that was never copied. Refs snapshot generation is deprecated, has known issues, and should not be used for recovery.

For a lost API pod or payload-cache disk, reconnect to the same metadata and object stores and allow the local cache to warm. DataStore has additional pending-write and local-segment requirements; follow its [recovery guide](datastore.md#recovery-from-persistent-object-storage-and-other-regions).

To add or replace a region:

1. Set its site identity, regional bucket mappings, peer catalog, credentials, and namespace policies consistently on API and worker instances.
2. Join/recover Scylla metadata through its multi-datacenter replication procedure. Verify the shared keyspace replication strategy and the destination's local transaction-log keyspace; changing Jupiter's creation settings alone does not alter existing keyspaces.
3. Reconnect surviving object storage and use `Version: Blobs` for payload replication. Plan around the seven-day log-retention and startup/reset window described in [Replication](replication.md#history-window-and-recovery). Required older payloads need surviving copies or a separate verified transfer. Refs snapshot generation is deprecated and should not be used.
4. For DataStore, recover retained Ref/Cid segments as well as payloads. Its segments do not contain Scylla build/block metadata.
5. Verify representative ref `HEAD`/reads, compressed content-ID resolution, and retained build/symbol downloads through the destination before declaring it recovered. Check replication progress and missing-content logs before enabling destructive maintenance.

DDC misses can be regenerated. Builds and symbols expected to remain retrievable must retain both their metadata and their payloads in persistent storage or a surviving region. A successful local upload or finalization does not imply that another region already has the bytes; choose recovery expectations from measured replication progress.

## Diagnosing Common Problems

| Symptom | Checks |
|---|---|
| `401` | Token expiry, issuer/audience, selected authentication scheme, and outbound credential renewal. |
| `403` | Matching namespace storage policy, port visibility, token claims, and the specific action/scope required by the route. Check part names versus part IDs for build routes. |
| Ref upload succeeds but reads fail | Inspect `needs`, upload missing attachments, and finalize. A stored but unfinalized ref is not a usable cache entry. |
| Ref metadata exists but content is missing | Check content-ID mappings, regional blob presence, replication progress, and `Cluster.Peers`; static readiness does not test these dependencies. |
| Payload cache fills | Confirm `GC.RunFilesystemCleanup` on that pod, provisioned disk size, eviction watermarks, and write/read errors. |
| DataStore restart loop or memory growth | Inspect startup reconciliation time, hydration concurrency, resident partitions, refresh backlog, and rebuild metrics; see [DataStore](datastore.md#observability-and-routine-operation). |

## Upgrading

UnrealCloudDDC follows standard rolling upgrade practices. Roll pods individually with enough serving capacity and probe time for cold startup. For DataStore, allow refresh draining and final segment flushes before termination. Ensure the new version's schema migrations (if any) are noted in the changelog before upgrading a production deployment.

Configuration files may reload, but implementation selectors, registrations of hosted services, and settings captured at construction require a restart. Treat backend, topology, and DataStore representation changes as planned restarts; do not assume a changed YAML file reconfigures an existing store.

## See Also

- [Configuration](configuration.md) — full reference and tuning guidance for the settings shown here.
- [Internal API](internal-api.md) — administrative and operational HTTP endpoints.
- [Garbage Collection](garbage-collection.md) — the leader-gated GC tasks that depend on leader election.
