# Authentication and Authorization

## Overview

UnrealCloudDDC authenticates requests using JWT bearer tokens issued by an external identity provider (IdP), and authorizes them by mapping the token's claims to a set of permitted actions. Authentication is configured under the top-level `Auth` section; authorization is expressed as a list of policies under `Auth.Policies`.

Authentication can be turned off entirely by setting `Auth.Enabled: false` (the default is `true`). When auth is disabled — as it is in the local/dev sample shipped with the chart — the namespace policy resolver injects a wildcard `*` namespace policy whose ACL grants every action to every caller, so all requests succeed without a token. This is intended only for local evaluation and must never be used for a real deployment.

Even with auth disabled, you can force ACL evaluation by setting `Auth.RequireAcls: true`. This is primarily a testing aid: the authorization handlers still run and your policies/ACLs are evaluated as if auth were enabled, but no token is actually validated.

```yaml
Auth:
  Enabled: true       # default; set to false only for local evaluation
  RequireAcls: false  # default; set to true to evaluate ACLs even when Enabled is false
```

## Authentication Providers

Schemes are defined as a map under `Auth.Schemes`. Each scheme has an `Implementation` selecting how tokens are validated. The valid implementations are `JWTBearer`, `Okta`, and `ServiceAccount`. `Auth.DefaultScheme` (default `Bearer`) names the scheme to use by default and must match one of the keys under `Auth.Schemes`.

### OIDC via JWTBearer (recommended)

Running your own OIDC-compatible identity provider is strongly recommended for production deployments. Any standards-compliant OIDC provider works (e.g. Keycloak, Auth0, Azure AD, Okta). OIDC supports the **client credentials** flow, which is suitable for machine-to-machine authentication such as CI/CD pipelines, build agents, and automated replication — no service accounts are required for these use cases.

A `JWTBearer` scheme requires `JwtAuthority` (the URL of your IdP / authorization server) and `JwtAudience` (the audience your IdP issues tokens for):

```yaml
Auth:
  Enabled: true
  DefaultScheme: Bearer
  Schemes:
    Bearer:
      Implementation: JWTBearer
      JwtAuthority: "https://your-oidc-provider"
      JwtAudience: "unreal-cloud-ddc"
```

### Multiple schemes

You can configure more than one scheme simultaneously, which is useful when different teams or systems use different identity providers. When more than one scheme is present, incoming bearer tokens are routed to a scheme by reading the token's issuer (`iss`) claim and matching it against each scheme's `JwtAuthority`. If no scheme's `JwtAuthority` matches the issuer, the token falls back to `Auth.DefaultScheme`.

A scheme can additionally be restricted to a set of namespaces via `AllowedNamespaces`. If `AllowedNamespaces` is set (non-empty), tokens routed to that scheme are only allowed to grant access to the listed namespaces; a request for any other namespace is rejected with `403 Forbidden`. If it is omitted or empty, the scheme may grant access to any namespace (subject to the authorization policies below).

```yaml
Auth:
  Schemes:
    Bearer:
      Implementation: JWTBearer
      JwtAuthority: "https://your-oidc-provider"
      JwtAudience: "unreal-cloud-ddc"
    PartnerIdp:
      Implementation: JWTBearer
      JwtAuthority: "https://partner-oidc-provider"
      JwtAudience: "unreal-cloud-ddc"
      AllowedNamespaces:
        - my-studio.ddc
```

### Okta

Okta is supported as a dedicated implementation. Instead of `JwtAuthority` alone, an Okta scheme is configured with `OktaDomain` (the URL of your Okta server, without the authorization server id) and `OktaAuthorizationServerId` (used when your Okta server hosts more than one authorization server — using a separate authorization server per major system reduces the blast radius of a security issue). `JwtAudience` and `JwtAuthority` are still required.

```yaml
Auth:
  Enabled: true
  DefaultScheme: Bearer
  Schemes:
    Bearer:
      Implementation: Okta
      OktaDomain: "https://your-okta-server.okta.com"
      OktaAuthorizationServerId: "abc123"
      JwtAudience: "api://unreal"
      JwtAuthority: "https://your-okta-server.okta.com/oauth2/abc123"
```

### Service Accounts

UnrealCloudDDC has a built-in service account mechanism for cases where running an OIDC provider is not yet practical. A service-account token is an **opaque, pre-shared string** — there is no signing key and no real identity. The server simply compares the presented token against a configured list by string equality, and if it matches, attaches the configured claims to the request. Because these are long-lived shared secrets, **service accounts should only be used for initial evaluation or development**, not for production.

Service accounts are configured under their own top-level `ServiceAccounts` section, and a scheme with `Implementation: ServiceAccount` is added so the handler is wired up:

```yaml
ServiceAccounts:
  Accounts:
    - Token: "a-long-random-secret-string"
      Claims:
        - "groups:developers"
        - "role:ci-agent"

Auth:
  Enabled: true
  DefaultScheme: ServiceAccountScheme
  Schemes:
    ServiceAccountScheme:
      Implementation: ServiceAccount
```

Notes:
- Each entry under `Accounts` has a `Token` and an optional list of `Claims`.
- Claims use a **colon separator** (`name:value`); the part before the first `:` is the claim name and the remainder is the value. These claims are what the authorization policies below match against.
- Clients present the token using the `Authorization` header with the **`ServiceAccount`** prefix (not `Bearer`):

  ```bash
  curl -H "Authorization: ServiceAccount a-long-random-secret-string" \
    https://your-host/api/v1/refs/my-studio.ddc/...
  ```

> `ServiceAccounts` (inbound, opaque shared tokens) is unrelated to the `ServiceCredentials` section, which configures the **outbound** credentials this instance uses when calling another instance. See [Cross-Region Authentication](#cross-region-authentication).

## Authorization

Authorization is evaluated per request against an access scope (a namespace, optionally a bucket, optionally a named resource). For each action the request needs, the handler collects every action granted by the matching policies and succeeds only if all required actions are granted.

### Policies (the current model)

The modern access-control model is a flat list of policies under `Auth.Policies`. Each policy is an `AclPolicy` with the following fields:

| Field | Description |
|---|---|
| `Name` | A debug name used when logging why a policy did or did not apply. |
| `Claims` | The claims that must be present on the token for this policy to apply. |
| `Actions` | The actions granted when the claims and scope match. |
| `Scope` | Where the policy applies: an object with `Namespaces`, `Buckets`, and `Resources`. |

`Scope.Namespaces`, `Scope.Buckets`, and `Scope.Resources` are each a list of entries, where each entry has:

| Field | Description |
|---|---|
| `Values` | List of accepted values. The special value `"*"` matches anything. |
| `Match` | Optional regular expression. If set, it is run against the scope value and must contain exactly one capture group; the captured text is then compared against `Values`. |
| `Not` | Optional boolean. When `true`, the entry is inverted — it matches everything that is *not* in `Values`. |

Matching rules:
- Within a single policy, **all** listed `Claims` must be present (claims are ANDed).
- Across policies, actions are combined. Every required action must appear in that combined set; different policies can supply different actions. Policies grant access additively and cannot deny a grant made elsewhere.
- A policy with no `Scope` is invalid and grants nothing.

Claims may be written in three forms:
- `name=value` — matches a claim of that type with that exact value.
- a bare claim name (e.g. `groups`) — matches if the token has any claim of that type, regardless of value.
- `*` — matches any token (a wildcard).

```yaml
Auth:
  Policies:
    - Name: storage-admin
      Claims:
        - "groups=ddc-storage-admin"
      Actions:
        - ReadObject
        - WriteObject
        - DeleteObject
        - DeleteBucket
        - DeleteNamespace
        - AdminAction
      Scope:
        Namespaces:
          - Values: ["*"]
        Buckets:
          - Values: ["*"]
    - Name: ddc-users
      Claims:
        - "groups=ddc-storage-user"
      Actions:
        - ReadObject
        - WriteObject
      Scope:
        Namespaces:
          - Values:
              - my-studio.ddc
        Buckets:
          - Values: ["*"]
```

### Resource Scopes

`Scope.Resources` entries also require `ResourceType`. For build parts, use `parts`:

```yaml
Auth:
  Policies:
    - Name: executable-part-readers
      Claims: ["groups=build-users"]
      Actions: [ReadBuildPart]
      Scope:
        Namespaces:
          - Values: [my-game.builds.main.win64]
        Resources:
          - ResourceType: parts
            Values: [executable]
```

Provide `ReadObject` in a separate namespace/bucket policy for the build and its content. Part checks use a part name or ID depending on the route; see [Builds](builds.md#access-control). The current resource-check path matches namespace and resource without requiring a matching `Buckets` entry. Do not rely on a bucket restriction within a resource policy to narrow that grant.

An absent `Scope` grants nothing, and an empty `Namespaces` list matches no namespace. Bucket operations need a matching `Buckets` entry; resource operations need a matching resource type and value. Namespace-only operations return the policy's actions after matching the namespace, without applying its bucket/resource restrictions. Thus raw namespace-level blob APIs have different scope behavior from bucket and part routes.

Build-part permissions intentionally control metadata visibility. With bucket-level `ReadObject`, a caller who already knows a content hash can download the underlying blob/block regardless of the hidden part. The model relies on hashes being unguessable; part ACLs do not promise confidentiality of those bytes.

### Actions

The set of actions is the `JupiterAclAction` enum:

| Action | Description |
|---|---|
| `ReadObject` | General read access to refs / blobs |
| `WriteObject` | General write access to upload refs / blobs |
| `DeleteObject` | Delete individual blobs / refs |
| `DeleteBucket` | Delete a particular bucket |
| `DeleteNamespace` | Delete a whole namespace |
| `ReadTransactionLog` | Read the transaction (replication) log |
| `WriteTransactionLog` | Write the transaction (replication) log |
| `ReadBuildPart` | Read build parts |
| `WriteBuildPart` | Write/finalize build parts |
| `UpdateBuildTtl` | Change the TTL of a build and its parts |
| `AdminAction` | Perform administrative tasks |
| `EnumerateBucket` | Enumerate all objects in a bucket |
| `ReadDataStore` | Read native DataStore records |
| `WriteDataStore` | Write, delete, refresh and merge native DataStore records |

### Legacy per-namespace ACLs

Before `Auth.Policies` existed, access was granted through ACL entries attached to each namespace's policy object (and through root-level `Auth.Acls`). These ACL entries have only `Claims` and `Actions` — there is no scope object, since the scope is implied by the namespace the ACL is attached to.

```yaml
Namespaces:
  Policies:
    my-studio.ddc:
      OnDemandReplication: false
      Acls:
        - Claims:
            - "groups=developers"
          Actions:
            - ReadObject
            - WriteObject
```

This legacy form is **superseded by `Auth.Policies`**. For endpoints that support the policy model, the legacy ACLs (both the per-namespace `Acls` and the root `Auth.Acls`) are only consulted when `Auth.UseLegacyConfiguration` is `true` (default `false`). The claim syntax in legacy ACLs is the same as in policies (`name=value`, a bare claim name, or `*`); claims within an entry are ANDed and entries are ORed.

> The rest of the namespace **policy** object — `StoragePool`, `GcMethod`, `IsPublicNamespace`, `OnDemandReplication`, `DefaultTTL`, and so on — is current and fully supported. Only the `Acls` field within that object is legacy. See [Namespaces](namespaces.md) for the namespace policy reference.

### Global DataStore Replication Grants

The DataStore segment endpoints use the global authorization handler, which reads `Auth.Acls` directly even when `Auth.UseLegacyConfiguration` is false. A matching `Auth.Policies` entry alone does not grant access to these endpoints. Configure the dedicated replication identity with global `ReadTransactionLog`; see the [example and scope](datastore.md#cross-region-replication).

Native table endpoints under `/api/v2/datastore/{table}` also use global `Auth.Acls` grants: GET requires `ReadDataStore`; PUT, DELETE, refresh and merge require `WriteDataStore`. These grants apply across keyspaces. General object permissions do not grant native table access.

## Port Access Model

UnrealCloudDDC can listen on three groups of ports, configured via `PublicApiPorts`, `CorpApiPorts`, and `InternalApiPorts` under the `Jupiter` settings section (defaults: public `80`, corp `8008`, internal `8080`). Authentication and authorization are enforced identically on all of them; the difference is which namespaces and which endpoints they serve.

Namespace gating is **binary**, based on each namespace's `IsPublicNamespace` policy flag:

| Port | Namespaces served |
|---|---|
| **Public** (`PublicApiPorts`) | Only public namespaces (`IsPublicNamespace: true`). A request for a private namespace on a public port is rejected with `403 Forbidden`. |
| **Corp** (`CorpApiPorts`) | Public and private namespaces. |
| **Internal** (`InternalApiPorts`) | Public and private namespaces. |

In other words, corp and internal behave the same with respect to namespace visibility — both serve private namespaces. The internal port is special only because a set of endpoints (notably replication and transaction-log endpoints) are tagged with an internal-port filter: requests for those endpoints that do not arrive on an `InternalApiPorts` port get a `404 Not Found`.

For most deployments:
- The **public port** is exposed via a load balancer or ingress to the internet.
- The **corp port** is accessible only from within the corporate VPN or private network.
- The **internal port** is accessible only within the cluster network (or equivalent) and must not be exposed to the internet.

This deployment also requires a globally unique site identity, `Jupiter.CurrentSite`, which names this instance for replication and other cross-instance bookkeeping. See [Configuration](configuration.md) for details.

## Cross-Region Authentication

When this instance replicates data from another instance, it acts as a client and must authenticate to the source. Those outbound credentials come from the global `ServiceCredentials` section — they are **not** configured per replicator (a `ReplicatorSettings` entry has no auth token field; it only specifies what and where to replicate).

`ServiceCredentials` supports two modes:
- **OAuth client credentials** — set `OAuthLoginUrl`, `OAuthClientId`, `OAuthClientSecret`, and optionally `OAuthScope` (default `cache_access`). The instance fetches a token using the client-credentials grant and renews it automatically.
- **Static access token** — leave `OAuthLoginUrl` unset and provide `AccessToken` directly.

The credential's `SchemeName` (default `Bearer`) controls the `Authorization` header scheme used on the outbound request. The identity behind the credential must be granted `ReadTransactionLog` and `ReadObject` on the namespaces being replicated (typically via an `Auth.Policies` entry on the source instance).

```yaml
Replication:
  Enabled: true
  Replicators:
    - ReplicatorName: region-b-to-region-a
      Version: Blobs
      NamespaceToReplicate: my-studio.ddc
      ConnectionString: "https://region-b-internal-endpoint"

ServiceCredentials:
  OAuthLoginUrl: "https://your-oidc-provider/oauth2/token"
  OAuthClientId: "my-client-id"
  OAuthClientSecret: "my-client-secret"
  OAuthScope: "cache_access"
  # Alternatively, instead of the OAuth* fields:
  # AccessToken: "a-static-token"
```

See [Replication](replication.md) for full replication configuration and [Configuration](configuration.md) for the `ServiceCredentials` and `Jupiter.CurrentSite` reference.
