# Symbols

## Overview

The Symbols API (`/api/v1/symbols`) is a symbol server for debug symbols such as Windows PDB files. It stores symbols keyed by module name and identifier so that debuggers can fetch the matching symbol file for a given binary — for example when investigating a crash dump or attaching a live debugger to a build running in another region.

Symbols are addressed by the module name (e.g. `Foo.pdb`) plus the PDB identifier (the PDB GUID and age). Storing symbols in UnrealCloudDDC lets you serve them to developers across regions from the same content-addressed store used for [DDC](ddc.md) and [builds](builds.md).

The shipped client is **UnrealSymbolProxy**, a standalone tool that runs a local HTTP server implementing SymSrv APIs for debugger integration. Client setup, authentication integration, and debugger configuration are outside the scope of this Jupiter service guide.

## Intended Use Cases

- Serving debug symbols for crash investigation, so a stack trace from any build can be symbolicated.
- Providing symbols for live debugging of builds running in another region without copying PDBs around manually.
- Centralising symbols for shipped and internal builds under a single retention policy.

## Concepts

### Module

A symbol file is identified by its **module name** — the file name of the symbol file, such as `Foo.pdb`. The module name is used as the bucket for the symbol within its namespace, so access control and addressing are scoped per module.

### Identifier

The **identifier** is the PDB identifier and age — the GUID embedded in the PDB combined with its age value. Together with the module name this uniquely identifies a specific build of a module, matching how a debugger requests symbols. On upload, UnrealCloudDDC extracts the identifier and age either from the submitted Compact Binary object (`pdbIdentifier` and `pdbAge` fields) or, for a raw PDB upload, by parsing the PDB file directly.

### Blobs

The symbol file content is stored as one or more content-addressed blobs (compressed buffers), the same blob storage used by the rest of UnrealCloudDDC. A symbol entry is a small object that references the blob(s) making up the file. Blobs are addressed by their content id.

## API Reference

All routes are prefixed with `/api/v1/symbols` and require authentication. `{ns}` is the namespace and `{moduleName}` is the symbol file name (e.g. `Foo.pdb`), which is used as the bucket.

| Method | Path | Description | Required action |
|---|---|---|---|
| `GET` | `/api/v1/symbols/{ns}/{moduleName}/{identifier}/{fileName}` | Fetch a symbol file for a module by its PDB identifier and age | `ReadObject` |
| `PUT` | `/api/v1/symbols/{ns}/{moduleName}` | Upload symbols for a module | `WriteObject` |
| `GET` | `/api/v1/symbols/{ns}/{moduleName}/blobs/{id}` | Download a symbol blob by its content id | `ReadObject` |
| `PUT` | `/api/v1/symbols/{ns}/{moduleName}/blobs/{id}` | Upload a symbol blob | `WriteObject` |

### Fetch a symbol file

```
GET /api/v1/symbols/{ns}/{moduleName}/{identifier}/{fileName}
```

Returns the symbol file. `{fileName}` selects the specific file to fetch for the module. The response can be returned either as a Compact Binary object (`application/x-ue-cb`) or, when requested as `application/octet-stream`, as the reconstructed raw file assembled from its chunk blobs. Returns 404 if the symbol is not found.

### Authenticated HTTP Example

For a raw PDB upload, Jupiter formats the GUID as 32 uppercase hexadecimal characters without separators, then appends the integer age in decimal. A Compact Binary upload uses the supplied `pdbIdentifier` string and appends `pdbAge`. Preserve the module/file names and identifier spelling when constructing the lookup URL.

With `JUPITER_URL` set to the HTTPS endpoint and `JUPITER_TOKEN` set to a token with `ReadObject` on the symbols namespace/module:

```bash
curl --fail \
  -H "Authorization: Bearer $JUPITER_TOKEN" \
  -H 'Accept: application/octet-stream' \
  "$JUPITER_URL/api/v1/symbols/my-studio.symbols/Foo.pdb/0123456789ABCDEF0123456789ABCDEF1/Foo.pdb" \
  -o Foo.pdb
```

Replace the example GUID/age with the PDB's actual identifier. The `Accept` header is required to select the reconstructed file; the default response is a Compact Binary descriptor. The Jupiter Symbols API base path is `/api/v1/symbols/{namespace}`. This example exercises the service API directly; debugger integration uses UnrealSymbolProxy as described above.

### Upload symbols for a module

```
PUT /api/v1/symbols/{ns}/{moduleName}
```

Uploads symbols for `{moduleName}`. The request body may be either:

- A Compact Binary object (`application/x-ue-cb`) containing the symbol metadata, including `pdbIdentifier` and `pdbAge`.
- A raw symbol file as `application/octet-stream`. For `.pdb` files the PDB identifier (GUID) and age are parsed directly from the file, the content is stored as a blob, and a Compact Binary descriptor is generated automatically.

The response is a list of any referenced hashes that are still missing from the store and must be uploaded as blobs before the symbol is complete. Uploading symbols that already exist returns HTTP 409 Conflict.

### Download a symbol blob

```
GET /api/v1/symbols/{ns}/{moduleName}/blobs/{id}
```

Downloads an individual symbol blob by its content id `{id}`. Returned as a compressed buffer (`application/x-ue-comp`, Oodle-compressed) or `application/octet-stream`. Returns 404 if the blob or content id is not found.

### Upload a symbol blob

```
PUT /api/v1/symbols/{ns}/{moduleName}/blobs/{id}
```

Uploads a symbol blob. The body must be either a compressed buffer (`application/x-ue-comp`) or `application/octet-stream`. Use this to supply any blobs reported as missing by the symbol upload above.

## Namespace Convention

Following the general [namespace naming conventions](namespaces.md), symbols should be stored in a dedicated namespace with the `.symbols` suffix (e.g. `my-studio.symbols`).

Within that namespace the bucket is the module name (the symbol file name), so all builds of a given module are grouped together. Namespace-level `ReadObject` and `WriteObject` permissions govern who can download and upload symbols.

## Garbage Collection

Symbols namespaces should use `TTL` garbage collection — symbols have a natural lifecycle tied to the builds they belong to, and a fixed TTL keeps storage bounded even when old symbols are never explicitly deleted.

```yaml
Namespaces:
  Policies:
    my-studio.symbols:
      StoragePool: "my-studio"
      GcMethod: TTL
      DefaultTTL: "14.00:00:00"    # 14 days
      IsPublicNamespace: true
```

See [Garbage Collection](garbage-collection.md) for details on choosing a GC method.

## Audit Logging

The Symbols API can emit an audit log entry for each symbol fetch and upload, recording the HTTP method, namespace, module name, identifier, file name, client IP, user, and user agent. Audit logging is off by default and is enabled with the `EnableAuditLog` setting under the `Symbols` settings section:

```yaml
Symbols:
  EnableAuditLog: true
```

Audit entries are written through the standard logging pipeline tagged with `LogType` = `Audit`.
