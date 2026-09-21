# UnrealCloudDDC Documentation

UnrealCloudDDC is a distributed, content-addressed storage service for Unreal Engine's Derived Data Cache (DDC) and build artifact storage. It is designed for teams that access shared data over the internet — primarily remote and work-from-home scenarios where accessing a local network DDC server such as Zen Shared DDC is not practical. It also serves as a symbol server for debug symbols (PDBs) and can run a separate worker role that handles background tasks such as garbage collection and replication.

## When to Use UnrealCloudDDC

UnrealCloudDDC is most valuable when:

- Developers access shared data over the internet rather than a local area network
- A studio has multiple geographic locations that benefit from data being available locally in each region
- Large build artifacts or game binaries need to be distributed globally

UnrealCloudDDC supports running in a single region but its primary benefit comes from **multi-region deployment**, which keeps data geographically close to users. If all users are on a fast local network, Zen Shared DDC is likely a better fit — it runs within the local network and stores all DDC data on a single machine without requiring cloud infrastructure.

## Documentation Index

| Document | Description |
|---|---|
| [Architecture](architecture.md) | How UnrealCloudDDC works — components, storage model, and data flow |
| [Namespaces, Buckets, and Keys](namespaces.md) | The data hierarchy and how to structure your deployment |
| [Deployment](deployment.md) | How to deploy UnrealCloudDDC — Kubernetes, Docker Compose, or standalone |
| [Configuration](configuration.md) | Operator configuration reference — key sections and compiled defaults |
| [DataStore Deployment and Operations](datastore.md) | Galileo migration, startup hydration, background read refresh, retention, replication, and region recovery |
| [Storage Backends](storage-backends.md) | Database and blob storage options and recommendations |
| [Authentication](authentication.md) | OIDC setup, service accounts, and port access model |
| [Replication](replication.md) | Multi-region replication configuration |
| [Garbage Collection](garbage-collection.md) | Managing storage growth with TTL and last-access policies |
| [Derived Data Cache](ddc.md) | Storing and retrieving DDC data |
| [Builds](builds.md) | Storing and distributing full game builds |
| [Symbols](symbols.md) | Storing and serving debug symbols (PDBs) |
| [Operations](operations.md) | Health checks, metrics, Nginx integration, and leader election |
| [Internal API](internal-api.md) | Admin and service-internal endpoints (internal port only) |
