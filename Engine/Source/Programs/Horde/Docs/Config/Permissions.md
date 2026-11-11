[Horde](../../README.md) > [Configuration](../Config.md) > Permissions

# Permissions

## Authentication

Horde offers three modes of authentication and authorization of users:

* Anonymous
* OpenID Connect
* Built-in user accounts

You can configure the mode via the `AuthMethod` setting.

### Anonymous

Horde ships with authorization disabled by default for demonstration purposes and to get started.

> **NOTE:** For production deployments, proper authentication should be
configured using either OpenID Connect or built-in user accounts.

### OpenID Connect

Horde can use an external OpenID Connect (OIDC) provider for authorization.
See the [server deployment](../Deployment/Server.md) documentation for
information about configuring an OIDC provider.
OIDC is recommended for studios where a central authentication provider is
already in use, such as Google Workspaces, Okta, or Azure AD/Entra ID.

After an OIDC provider is configured, a user's claims may be viewed by
navigating to `http://{{ server_url }}/account` page in a browser.

### Built-in User Accounts

If you are a smaller studio or don't see the need to use the OpenID
Connect method, Horde's built-in user accounts are an option.
These accounts are managed by Horde itself and stored in the local
database. With the server in anonymous mode, you can set up user accounts
via the web UI (Server dropdown in the top right).
Configure these with at least one administrator user and set `AuthMethod` to `Horde`.

### Service Accounts From an External Issuer

In addition to any of the modes above, Horde can accept bearer tokens from external OIDC issuers, so that service
accounts managed by another identity system can call the Horde API without a Horde-issued token. Each issuer is listed
in the `ExternalIssuers` server setting:

```json
"ExternalIssuers": [
    {
        "Name": "corp",
        "Issuer": "https://auth.example.com",
        "Audience": "horde",
        "SubjectPattern": "acme\\.[a-z0-9_-]+",
        "RequiredClaims": { "is_bot": "true", "token_use": "access" },
        "MaxTokenAge": "08:00:00"
    }
]
```

Set `ExternalIssuers` in the server settings file, or with environment variables such as `Horde__ExternalIssuers__0__Issuer`.
It is read when the server starts, so changing it needs a restart. The `externalRoles` section of `globals.json` reloads
like the rest of the config.

Horde only accepts RS256 tokens signed with a key from the issuer's discovery document, issued for the configured
`Audience`, and not issued in the future or longer ago than `MaxTokenAge`. `MaxTokenAge` is required: Horde never asks the
issuer whether a token has been revoked, so the age limit is how long a token stays usable after the issuer withdraws its
credential. Clock differences of up to a minute are tolerated. Each rejected token is logged as a warning, without the token.

A token whose issuer is not `Issuer` is ignored by this issuer's handler, which logs nothing for it. The server's other
authentication schemes still see it, and the caller usually gets a 401. This matters for an identity system that mints tokens
through more than one endpoint with different issuer values: only the endpoint that uses the configured `Issuer` works.

`MetadataAddress` sets the address of the discovery document when it is not `{Issuer}/.well-known/openid-configuration`. The
issuer and the discovery document must use HTTPS, unless the server runs in `OidcDebugMode`.

Two settings narrow which tokens are accepted:

* `RequiredClaims` lists claims a token must carry, with values that are compared without regard to case. If the issuer mints
  more than one type of token, pin the type here (the example requires `token_use` to be `access`), because a token intended
  for another service has the same subject and audience.
* `SubjectPattern` is a regular expression that must match the whole `sub` claim. It is checked before a Horde user is
  created for the subject. For an issuer that names accounts `org.name`, where a name has no dots,
  `acme\.[a-z0-9_-]+` accepts only accounts of the org `acme`, with a name of letters, digits, underscores and dashes. A check
  that only looks for the prefix `acme.` would also accept an org called `acme.ops`.

`Issuer` must equal the token's `iss` claim exactly, so it cannot end in `/`. Each issuer needs a unique subject prefix
(`SubjectPrefix`, or `Name` when that is not set), and the prefix cannot contain a `:`. An issuer cannot be this server, or
the issuer that users sign in with (`OidcAuthority`): tokens from those are handled separately.

A token with the subject `bot` authenticates as the Horde user `corp:bot`. No claim of the token is copied to the user's
claims. The user receives an `http://epicgames.com/ue/horde/external-subject` claim with the value `corp:bot`, plus the roles
listed for it in the `externalRoles` section of `globals.json`. The first of the token's `name` and `preferred_username` claims
(or of the claims listed in the issuer's `NameClaims`) is stored as the user's display name when the user is first created.

```json
"externalRoles": [
    {
        "id": "build-automation",
        "owner": "Build team",
        "members": [ "corp:bot" ]
    }
]
```

Each role grants an `http://epicgames.com/ue/horde/external-role` claim with the role's id, which ACL entries can match.
A role can also list additional `claims` to grant its members, for example the claims of a service account being
migrated. Of Horde's own claim types only `role`, `group`, `perforce-user` and `service-account` are allowed. Horde reads
the others (agent and session identity, leases, storage namespaces, the account id, the user that external issues are filed
as) directly, outside the ACL, so a role could otherwise act as an agent or an account. Claim types that Horde does not define
are allowed, but code can read some of them directly too, so confer only claims that ACL entries match. Roles cannot grant
the administrator claim.

Members are matched exactly, including case. A token whose subject differs only in case from the subject of an existing user
is rejected, because Horde finds users without regard to case. A member that does not start with the prefix of any configured
issuer is logged as a warning, since it can never match.

External principals can never be granted the actions that create a credential outliving the issuer's token, act as another
principal, steer which agents run work, change configuration, broadcast notices, write to storage, upload or delete software
and tools, read secrets, or use the administrator and debug actions: `IssueBearerToken`,
`IssueExtendedBearerToken`, `AdminRead`, `AdminWrite`, `CreateAccount`, `UpdateAccount`, `DeleteAccount`, `CreateSession`,
`CreateAgent`, `CreateWorkstationAgent`, `UpdateAgent`, `DeleteAgent`, `CreatePool`, `UpdatePool`, `DeletePool`,
`Impersonate`, `CreateProject`, `UpdateProject`, `DeleteProject`, `CreateStream`, `UpdateStream`, `DeleteStream`,
`UpdateReplicator`, `UploadTool`, `UploadSoftware`, `DeleteSoftware`, `CreateNotice`, `UpdateNotice`, `DeleteNotice`,
`WriteBlobs`, `WriteRefs`, `DeleteRefs`, `WriteAliases`, `DeleteAliases`, `ViewSecret` and `Debug`.

`CreateJobOnBehalfOf` is not one of them. It records a user as the starter of a job without giving the service account
any of that user's permissions. See [Starting a job on behalf of a user](#starting-a-job-on-behalf-of-a-user).

When external issuers or roles are configured, the config does not load if an ACL entry in any scope, or one of Horde's
built-in roles, grants one of them to an external role, to a claim a role confers, to the identity of a member, to any
external subject (even one that no role lists), or to every principal through the version claim. Horde ACLs have no deny
entries, so loading is where this is enforced. The built-in `default-read` profile includes `IssueBearerToken`, so an entry for
an external role cannot use it: list the actions instead.

#### Example: a read-only reporting bot

The issuer `https://auth.example.com` manages the service account `acme.reporter`. Its tokens carry
`"sub": "acme.reporter"`, `"is_bot": "true"` and `"token_use": "access"`. With the `ExternalIssuers` entry above (prefix
`corp`, pattern `acme\.[a-z0-9_-]+`), the bot is the Horde user `corp:acme.reporter`.

1. Grant it a role in `globals.json`, and let the role view jobs and their logs. An entry in the root ACL applies
   everywhere; put the entry in a stream's `acl` to limit it to that stream:

   ```json
   "externalRoles": [
       { "id": "reporting", "owner": "Build team", "members": [ "corp:acme.reporter" ] }
   ],
   "acl": {
       "entries": [
           {
               "claim": { "type": "http://epicgames.com/ue/horde/external-role", "value": "reporting" },
               "actions": [ "ViewJob", "ViewLog" ]
           }
       ]
   }
   ```

2. The bot exchanges its long-lived credential for a token at the issuer, then calls Horde with it:

   ```
   POST /oauth2/token HTTP/1.1
   Host: auth.example.com
   Content-Type: application/x-www-form-urlencoded
   User-Agent: reporting-bot/1.0

   grant_type=urn:ietf:params:oauth:grant-type:token-exchange&subject_token=<credential>&subject_token_type=urn:example:params:token-type:api-key&client_id=acme.reporter&client_secret=<credential>

   HTTP/1.1 200 OK
   {"access_token":"eyJ...","token_type":"Bearer","expires_in":604800}

   GET /api/v1/jobs/<job id> HTTP/1.1
   Host: horde.example.com
   Authorization: Bearer eyJ...
   ```

   Send a `User-Agent` header with the exchange. An issuer behind a load balancer may answer an HTML `403` to a request that
   has none, and some HTTP libraries send none by default. The exact fields of the exchange depend on the issuer. The C#
   client sends them for you, see [Authenticating without a browser](../Internals/CsApi.md#authenticating-without-a-browser).

   `expires_in` is the issuer's own lifetime for the token. Horde rejects the token once it is older than `MaxTokenAge`
   (eight hours here), so the bot should exchange again before then.

3. What Horde answers:

   | Request | Result |
   | ------- | ------ |
   | `GET /api/v1/jobs/<job id>` | `200`: the role grants `ViewJob`. |
   | `POST /api/v1/jobs`, starting a job | `403`: the bot is known, but `CreateJob` is not granted. |
   | `GET /api/v1/jobs/<job id>` with a token issued more than `MaxTokenAge` ago | `401`. Exchange the credential again for a new token. |
   | Any request with a token from an issuer that is not configured | Not handled by this issuer's handler, usually `401`. |

#### The owner of a service account

Each service account can be given an owner: the user who answers for it. List the account in the `externalAccounts`
section of `globals.json`, with the login of that user:

```json
"externalAccounts": [
    { "subject": "corp:bot", "owner": "jane.doe" }
]
```

A job that the account starts is then recorded as started by its owner, with the account recorded beside them. The
dashboard shows "by Jane Doe via corp:bot". Only the attribution changes:

* The account's own permissions decide what it may start, and the job runs with the account's claims. The owner's
  permissions are not consulted.
* The account can do everything it could do without an owner: submit automatically, and start other jobs and bisect
  tasks from its steps. Jobs that its steps start are attributed in the same way, to the owner that the account had
  when the job those steps belong to was started.
* The owner is not sent anything for these jobs, and their pinned jobs and saved template parameters are left alone.
  Notifications follow the account, as they do for an account with no owner. For a preflight, where only the starter
  of the job is notified, that is still the account: an owner who subscribes to the account's preflight is not sent
  its notifications.

The owner is a person. An entry with no subject, no owner, a subject that is listed twice, a subject or an owner that
starts or ends with a space, or an owner with the form of an external subject stops the config loading. An account whose
subject does not start with the prefix of a configured issuer, and an account that holds a role and has no owner, are
reported as warnings.

Whether a user has the owner's login is checked when a job is started. If none does, the job is recorded as started by
the account itself and a warning is logged. The same happens when the job was only allowed by a second credential on
the request: the owner answers for what the account itself may start.

The account's principal carries an `http://epicgames.com/ue/horde/external-owner` claim with the owner's login. An ACL
entry can match it. Like the other claims of an external principal, it cannot be used to grant one of the actions
listed above. For attributing a job, the claim counts only where Horde put it: on a principal that an external issuer
authenticated, and on the token that the steps of the account's jobs run with. The same claim from any other source
is ignored.

The `owner` of a role is separate. It names the team or person accountable for the role, as text, and is not used to
attribute jobs.

#### Starting a job on behalf of a user

A service account from an external issuer can name the user that a job is started for, instead of its owner, by
sending the `X-Horde-On-Behalf-Of` header with `POST /api/v1/jobs`. The job is recorded as started by that user, with the service
account recorded beside them. The dashboard shows "by Jane Doe via corp:bot", naming the service account by its login,
and the job response carries both `startedByUserInfo` and `startedViaUserInfo`.

The header changes who the job is attributed to. It does not change what the caller may do:

* The service account's own permissions decide whether the job can be started. It needs `CreateJob` for the stream and
  the template, and `CreateJobOnBehalfOf` for the template. No default profile or built-in role includes
  `CreateJobOnBehalfOf`: it has to be granted by name. The named user's permissions are not consulted, and the job runs
  with the service account's claims.
* The named user is subscribed to the job's notifications. The service account does not need `CreateSubscription` for
  that. Notifications that only go to the starter of a job, such as those for a preflight, reach the user.
* The user's settings are not changed: the job is not pinned for them, and their saved template parameters are not
  overwritten. Their preference to tag a preflighted changelist still applies to the job.
* The job is never submitted automatically. `autoSubmit` is refused when the job is started and afterwards.
* A job started this way cannot start other jobs or bisect tasks, and no job can name it as its parent. Jobs that the
  template chains after it are still started. They preflight the same change, so they are not submitted automatically
  either, and the same limits on starting jobs apply to them.

Horde does not check that the named user asked for the job. Grant `CreateJobOnBehalfOf` only to a service account that
is trusted to name the right user. To review what a service account has started for users, whether named in the
header or as its owner, list the jobs with `GET /api/v1/jobs?startedViaUserId=<id>`, where the id is the
`startedViaUserInfo.id` of any such job. The search returns the 100 most recent jobs unless `count` and `index` say
otherwise. The audit log of each of those jobs records both identities.

The value of the header is the login of an existing Horde user, or an email address that exactly one user has. A value
that is the login of one user and the email address of another is refused: name the user by a value that only they
have. An email address is matched against what Horde has recorded for each user, which can come from version control as
well as from sign-in, so a login is the dependable way to name someone. Naming someone does not create a user, and a
service account from an external issuer cannot be named.

`CreateJob` is checked for the stream and then for the template, so grant it on the stream or higher.
`CreateJobOnBehalfOf` is checked for the template: grant it on a template to let the role name users for that template
only, or on the stream to cover every template in it. This lets the `build-automation` role start jobs in one stream,
and name users for one of its templates:

```json
"streams": [
    {
        "id": "ue5-main",
        "acl": {
            "entries": [
                {
                    "claim": { "type": "http://epicgames.com/ue/horde/external-role", "value": "build-automation" },
                    "actions": [ "CreateJob" ]
                }
            ]
        },
        "templates": [
            {
                "id": "presubmit",
                "acl": {
                    "entries": [
                        {
                            "claim": { "type": "http://epicgames.com/ue/horde/external-role", "value": "build-automation" },
                            "actions": [ "CreateJobOnBehalfOf" ]
                        }
                    ]
                }
            }
        ]
    }
]
```

```
POST /api/v1/jobs HTTP/1.1
Host: horde.example.com
Authorization: Bearer eyJ...
X-Horde-On-Behalf-Of: jane.doe
Content-Type: application/json

{"streamId":"ue5-main","templateId":"presubmit"}
```

| Request | Result |
| ------- | ------ |
| The request above, from a service account with `CreateJob` and `CreateJobOnBehalfOf` | `200`. The job is started for the named user. |
| The same, without `CreateJobOnBehalfOf` | `403`, whether or not the named user exists. |
| The header names nobody, more than one user, or a service account | `400`. No job is started. |
| The request also sets `autoSubmit` | `400`. No job is started. |
| The header from any other caller, including a user and the token that a job's steps run with | `403`. |
| The header on another job endpoint that changes something, such as aborting a job | `400`. Those endpoints do not support the header, and would otherwise record the change against the service account. |
| The header on a request that only reads | Ignored, so a client can send it with every read. |

Endpoints outside `/api/v1/jobs` ignore the header.

## Access Control Lists

**Access control lists (ACLs)** control access to entities in Horde. Each item in the list grants the ability
to perform certain actions to any users with specific OIDC claims. Each claim is a key/value pair returned by
the OIDC provider or synthesized by Horde at login.
See [ACL Actions](../Config/Schema/AclActions.md) page for a complete list of actions available.

Many objects that users can query or manipulate have an attached ACL within a hierarchy of other
ACL-controlled objects. A stream is part of a project, for example. Users can be granted entitlements to view
that specific Perforce stream (via the ACL on that stream's configuration), for all streams within the project (via the ACL on
the project's configuration), or for all streams on the server (via the ACL on the global configuration).

### Administrators

Admin users are permitted to perform any operations regardless of any configured ACLs. Users are granted admin status
if they contain a particular claim configured in the server's [Server.json](../Deployment/ServerSettings.md) file
via the `AdminClaimType` and `AdminClaimValue` properties.

### Synthesized Claims

Horde adds several claims to the configured claims returned through the OIDC provider:

| Name | Description |
| ---- | ----------- |
| `http://epicgames.com/ue/horde/user` | Real name of the user. This is extracted from claims returned by the OIDC provider according to the `OidcClaimNameMapping` [server setting](../Deployment/Server.md). |
| `http://epicgames.com/ue/horde/user-id-v3` | Identifier for the user. This is a 24-character unique ID assigned by Horde. |
| `http://epicgames.com/ue/horde/agent` | Identifies a particular agent (with the value being the agent ID). |
| `http://epicgames.com/ue/horde/perforce-user` | Gives the Perforce username corresponding to the user | 

### Example

The following config fragment declares an ACL which:

* Grants the `ViewJob` and `CreateJob` entitlement to a user by the name of `Tim Sweeney`. 
* Grants the `ViewJob` entitlement to any users with the role claim of `app-horde-users`.

---

    "acl":
    {
        "entries": [
            {
                "claim": {
                    "type": "http://epicgames.com/ue/horde/user",
                    "value": "Tim Sweeney"
                },
                "actions": [
                    "ViewJob",
                    "CreateJob"
                ]
            },
            {
                "claim": {
                    "type": "http://schemas.microsoft.com/ws/2008/06/identity/claims/role",
                    "value": "app-horde-viewers"
                },
                "actions": [
                    "ViewJob"
                ]
            }
        ],
        "inherit": true
    }

---
