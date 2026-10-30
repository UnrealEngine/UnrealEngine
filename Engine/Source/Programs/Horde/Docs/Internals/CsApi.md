[Horde](../../README.md) > [Internals](../Internals.md) > C# API

# C# API

Horde is implemented in C#, so the C# API is able to share a lot
of implementation boilerplate with the server. That makes it an ideal
choice for scripting, and makes the integration with other Unreal
Engine tools such as AutomationTool, UnrealBuildTool,
UnrealGameSync and Unreal Toolbox more convenient.

## Overview

There are two primary mechanisms for interacting with the server;
through the [HTTP REST API](RestApi.md) (`HordeHttpClient`), which
provides typed request and response classes, or via the native
C# API (`IHordeClient`). The `IHordeClient` interface is the main
entry point, but provides a method for getting a HTTP client if necessary (`IHordeClient.CreateHttpClient`).

While the HTTP API is more complete, we intend to move all functionality
into the native C# API over time. Doing so allows client tooling to write
idiomatic C# code without having to worry about marshalling and transport,
and allows clients to write code against the same public APIs
exposed by plugins on the server.

This approach gives more flexibility for prototyping code outside
the server then moving it into the server as it makes sense, and
gives flexibility if we need to split the server monolith into
microservices in the future. Where possible, use functionality exposed
through `IHordeClient` directly rather than using `HordeHttpClient`.

## Configuring Horde

There is a per-user setting for the preferred Horde server.

On Windows, this is stored in the registry under the following keys:

  ```
  HKEY_CURRENT_USER\SOFTWARE\Epic Games\Horde\Url (preferred)
  HKEY_LOCAL_MACHINE\SOFTWARE\Epic Games\Horde\Url
  ```

On MacOS and Linux, this is stored in the following JSON file:

  ```
  ~/.horde.json
  ```

The `HordeOptions.GetDefaultServerUrl()` method will retrieve the user's
preferred server for the current platform.

## Connecting to Horde

Horde is typically configured using .NET's standard dependency injection
library.

AutomationTool creates a service provider including Horde by default,
allowing you to get a Horde client interface as follows:

  ```cs
  IHordeClient hordeClient = CommandUtils.ServiceProvider.GetRequiredService<IHordeClient>();
  ```

From other C# tools, it may be necessary to construct the required
service container manually.

  ```cs
  ServiceCollection serviceCollection = new ServiceCollection();
  serviceCollection.AddHorde();

  await using ServiceProvider serviceProvider = serviceCollection.BuildServiceProvider();
  IHordeClient hordeClient = 
     serviceProvider.GetRequiredService<IHordeClient>();
  ```

The server URL can be overridden for a particular tool using the
standard [.NET options pattern](https://learn.microsoft.com/en-us/aspnet/core/fundamentals/configuration/options?view=aspnetcore-8.0):

  ```cs
  serviceCollection.Configure<HordeOptions>(options => 
  {
    options.ServerUrl = new Uri("http://my-horde-server.com");
  });
  ```

Or through a delegate passed to the `AddHorde()` method:

  ```cs
  serviceCollection.AddHorde(options => 
  {
    options.ServerUrl = new Uri("http://my-horde-server.com");
  });
  ```

## Authenticating without a browser

By default the client logs the user in through the browser. A service or script that holds a long-lived credential, such as a
service account key, can instead exchange it for access tokens at an OAuth 2.0 token endpoint
([RFC 8693](https://www.rfc-editor.org/rfc/rfc8693)). The client requests the first token when it is needed, and requests a new one
shortly before the current one reaches its limit, so a long-running process keeps working.

Set these environment variables, or the matching properties of `HordeOptions.TokenExchange` (`Endpoint`, `SubjectToken`,
`SubjectTokenFile`, `SubjectTokenType`, `ClientId`, `ClientAuthentication` as an enum, and `MaxTokenAge` and `RenewMargin` as
`TimeSpan`s). A property wins over its environment variable.

| Variable | Meaning |
|---|---|
| `UE_HORDE_TOKEN_EXCHANGE_URL` | The token endpoint. Must use HTTPS, or HTTP for a loopback address. |
| `UE_HORDE_TOKEN_EXCHANGE_SUBJECT_TOKEN_TYPE` | The kind of credential, for example `urn:example:params:token-type:api-key`. |
| `UE_HORDE_TOKEN_EXCHANGE_SUBJECT_TOKEN_FILE` | Path of a file holding the credential. Read again for every exchange, so rotating the file is enough. |
| `UE_HORDE_TOKEN_EXCHANGE_SUBJECT_TOKEN` | The credential itself. Prefer the file: environment variables are visible to the whole process tree. Used in preference to the file when both are set. |
| `UE_HORDE_TOKEN_EXCHANGE_CLIENT_ID` | The `client_id` to send. Many issuers require one: a public client name, or, with `secret-post`, the identity that owns the credential. |
| `UE_HORDE_TOKEN_EXCHANGE_CLIENT_AUTH` | `none` (the default), or `secret-post` to also send the credential as the client secret. Issuers that identify the client by the credential refuse `none` unless the `client_id` is a registered public client. |
| `UE_HORDE_TOKEN_EXCHANGE_MAX_TOKEN_AGE_SECONDS` | Longest time to use a token, counted from when it was requested. Set it to the `MaxTokenAge` of the Horde server's external issuer. Without it the client trusts the token's own `expires_in`, which may be longer, and relies on the retry after an HTTP 401 to replace a token the server has stopped accepting. A gRPC channel has no such retry. |
| `UE_HORDE_TOKEN_EXCHANGE_RENEW_MARGIN_SECONDS` | How long before its limit a token is renewed. Defaults to 300, and is capped at half of the token's lifetime. Must be positive, like the maximum token age. |

For example, for the account `acme.reporter` in the [permissions example](../Config/Permissions.md#example-a-read-only-reporting-bot),
with a server whose `MaxTokenAge` is eight hours:

```sh
export UE_HORDE_URL=https://horde.example.com/
export UE_HORDE_TOKEN_EXCHANGE_URL=https://auth.example.com/oauth2/token
export UE_HORDE_TOKEN_EXCHANGE_SUBJECT_TOKEN_TYPE=urn:example:params:token-type:api-key
export UE_HORDE_TOKEN_EXCHANGE_SUBJECT_TOKEN_FILE=/etc/reporter/api-key
export UE_HORDE_TOKEN_EXCHANGE_CLIENT_ID=acme.reporter
export UE_HORDE_TOKEN_EXCHANGE_CLIENT_AUTH=secret-post
export UE_HORDE_TOKEN_EXCHANGE_MAX_TOKEN_AGE_SECONDS=28800
```

```powershell
$env:UE_HORDE_URL = 'https://horde.example.com/'
$env:UE_HORDE_TOKEN_EXCHANGE_URL = 'https://auth.example.com/oauth2/token'
$env:UE_HORDE_TOKEN_EXCHANGE_SUBJECT_TOKEN_TYPE = 'urn:example:params:token-type:api-key'
$env:UE_HORDE_TOKEN_EXCHANGE_SUBJECT_TOKEN_FILE = 'C:\reporter\api-key.txt'
$env:UE_HORDE_TOKEN_EXCHANGE_CLIENT_ID = 'acme.reporter'
$env:UE_HORDE_TOKEN_EXCHANGE_CLIENT_AUTH = 'secret-post'
$env:UE_HORDE_TOKEN_EXCHANGE_MAX_TOKEN_AGE_SECONDS = '28800'
```

With those set, the client needs no other configuration:

```csharp
using EpicGames.Horde;
using EpicGames.Horde.Server;
using Microsoft.Extensions.DependencyInjection;

ServiceCollection services = new();
services.AddHorde(options => options.ServerUrl = new Uri("https://horde.example.com/"));

await using ServiceProvider serviceProvider = services.BuildServiceProvider();
await using HordeClient client = serviceProvider.GetRequiredService<HordeClientFactory>().Create();

// The first call exchanges the credential. Later calls reuse the token, and the first call after seven hours and fifty-five minutes
// (the eight hour age limit, less the default five minute margin) exchanges it again
GetServerInfoResponse info = await client.CreateHttpClient().GetServerInfoAsync();
```

The exchange is used only when the URL, the credential and its type are all set, and no explicit access token is when the
client is created (`HordeOptions.AccessToken`, or `UE_HORDE_TOKEN` for the server named by `UE_HORDE_URL`). Setting one later has
no effect on a client that is already using the exchange. If `UE_HORDE_URL` names a different server
than the one the client is connecting to, the exchange is not used, so the exchanged token is never sent to another server. The scheme, host and port all have to match. The credential itself goes only to the token endpoint, and the request never follows a redirect.

Some points to know:

* Renewal happens in the request that finds the token near its limit, shared between concurrent requests. There is no background
  thread, so short-lived tools exit normally. If a renewal fails, the previous token is used until its limit.
* The credential and the tokens are never logged. Errors report only the HTTP status and the standard OAuth error code, never text from the response.
* A gRPC channel reads its token once, when the channel is created, and a client keeps its channel. For a long-running process,
  create a new `HordeClient` to pick up a renewed token. HTTP requests always use the current token.
