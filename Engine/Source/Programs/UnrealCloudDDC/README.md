# UnrealCloudDDC

UnrealCloudDDC (Jupiter) is a distributed storage service for Unreal Engine's Derived Data Cache, build artifacts, and debug symbols. It stores content-addressed data and replicates it across regions so distributed teams can read from a nearby service. For teams sharing a fast local network, Zen Shared DDC may be a better fit.

## Choosing a Version

For most teams, use the [published container images](https://github.com/orgs/EpicGames/packages/container/package/unreal-cloud-ddc). They are built from UE-Main and receive ongoing maintenance, including dependency updates and security fixes.

If building from source, use the latest UE-Main version. Engine release branches do not receive the same ongoing maintenance and may retain dependency issues already fixed on Main.

UnrealCloudDDC is deployed independently of Unreal Engine, so its version does not need to match your project's engine release. See the [deployment guide](docs/deployment.md#choosing-a-version) for further guidance, including maintaining custom images.

## Getting Started

The [documentation index](docs/README.md) covers the architecture, supported workloads, and full operator guides. Start with:

- [Deployment](docs/deployment.md) — prerequisites, Helm installation, local Docker Compose, and verifying a first write/read.
- [Authentication](docs/authentication.md) and [namespace policies](docs/namespaces.md) — identities, permissions, and data isolation.
- [Unreal Engine integration](docs/ddc.md#unreal-engine-integration) — configuring the DDC client and testing a local cook.
- [Operations](docs/operations.md) — health checks, monitoring, scaling, upgrades, and recovery.

## Developing from Source

Use a Main Unreal Engine source checkout and the .NET 10 SDK. Run these commands from this directory:

```bash
dotnet build Jupiter/Jupiter.csproj
dotnet test Jupiter/Tests/UnitTests/Jupiter.Tests.Unit.csproj
```

Functional tests also require Docker and Docker Compose. Start their dependency services and wait for them to be ready before running the tests:

```bash
docker compose -f Composes/docker-compose-tests.yml -p jupiter-test up -d
dotnet test Jupiter/Tests/Functional/Jupiter.Tests.Functional.csproj
```

For running the service locally, follow the [Docker Compose guide](docs/deployment.md#docker-compose-deployment) or [standalone executable guide](docs/deployment.md#standalone-executable).

## Source Layout

| Directory | Contents |
|---|---|
| `Jupiter/` | Service implementation and unit/functional tests |
| `Jupiter.Common/` | Legacy shared library |
| `Helm/` | Kubernetes deployment charts |
| `Composes/` | Local deployment and test dependency configurations |
| `Benchmarks/` | HTTP benchmark templates and tooling |

## License

The source is covered by the Unreal Engine source license. Published UnrealCloudDDC container images are provided under the MIT license.
