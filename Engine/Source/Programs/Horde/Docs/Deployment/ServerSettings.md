[Horde](../../README.md) > [Deployment](../Deployment.md) > [Server](Server.md) > Server.json

# Server.json

All Horde-specific settings are stored in a root object called `Horde`. Other .NET functionality may be configured using properties in the root of this file.

Name | Description
---- | -----------
`runModes` | [RunMode](#runmode-enum)`[]`<br>Modes that the server should run in. Runmodes can be used in a multi-server deployment to limit the operations that a particular instance will try to perform.
`dataDir` | `string`<br>Override the data directory used by Horde. Defaults to C:\ProgramData\HordeServer on Windows, {AppDir}/Data on other platforms.
`installed` | `boolean`<br>Whether the server is running in 'installed' mode. In this mode, on Windows, the default data directory will use the common application data folder (C:\ProgramData\Epic\Horde), and configuration data will be read from here and the registry. This setting is overridden to false for local builds from appsettings.Local.json.
`httpPort` | `integer`<br>Main port for serving HTTP.
`httpsPort` | `integer`<br>Port for serving HTTP with TLS enabled. Disabled by default.
`http2Port` | `integer`<br>Dedicated port for serving only HTTP/2.
`mongoConnectionString` | `string`<br>Connection string for the Mongo database
`databaseConnectionString` | `string`<br>MongoDB connection string
`mongoDatabaseName` | `string`<br>MongoDB database name
`databaseName` | `string`<br>
`mongoPublicCertificate` | `string`<br>Optional certificate to trust in order to access the database (eg. AWS public cert for TLS)
`databasePublicCert` | `string`<br>
`mongoReadOnlyMode` | `boolean`<br>Access the database in read-only mode (avoids creating indices or updating content) Useful for debugging a local instance of HordeServer against a production database.
`databaseReadOnlyMode` | `boolean`<br>
`mongoMigrationsEnabled` | `boolean`<br>Whether database schema migrations are enabled
`mongoMigrationsAutoUpgrade` | `boolean`<br>Whether database schema should automatically be applied Only recommended for dev or test environments
`shutdownMemoryThreshold` | `integer`<br>Shutdown the current server process if memory usage reaches this threshold (specified in MB)<br>Usually set to 80-90% of available memory to avoid CLR heap using all of it. If a memory leak was to occur, it's usually better to restart the process rather than to let the GC work harder and harder trying to recoup memory.<br>Should only be used when multiple server processes are running behind a load balancer and one can be safely restarted automatically by the underlying process handler (Docker, Kubernetes, AWS ECS, Supervisor etc). The shutdown behaves similar to receiving a SIGTERM and will wait for outstanding requests to finish.
`serverPrivateCert` | `string`<br>Optional PFX certificate to use for encrypting agent SSL traffic. This can be a self-signed certificate, as long as it's trusted by agents.
`authMethod` | [AuthMethod](#authmethod-enum)<br>Type of authentication (e.g anonymous, OIDC, built-in Horde accounts) If "Horde" auth mode is used, be sure to configure "ServerUrl" as well.
`oidcProfileName` | `string`<br>Optional profile name to report through the /api/v1/server/auth endpoint. Allows sharing auth tokens between providers configured through the same profile name in OidcToken.exe config files.
`oidcAuthority` | `string`<br>OpenID Connect (OIDC) authority URL (required when OIDC is enabled)
`oidcAudience` | `string`<br>Audience for validating externally issued tokens (required when OIDC is enabled)
`oidcClientId` | `string`<br>Client ID for the OIDC authority (required when OIDC is enabled)
`oidcClientSecret` | `string`<br>Client secret for authenticating with the OIDC provider. Note: If you need authentication support in Unreal Build Tool or Unreal Game Sync, configure your OIDC client as a public client (using PKCE flow without a client secret) instead of a confidential client. These tools utilize the EpicGames.OIDC library which only supports public clients with authorization code flow + PKCE.
`oidcSigninRedirect` | `string`<br>Optional redirect url provided to OIDC login
`oidcLocalRedirectUrls` | `string[]`<br>Optional redirect url provided to OIDC login for external tools (typically to a local server) Default value is the local web server started during signin by EpicGames.OIDC library
`oidcDebugMode` | `boolean`<br>Debug mode for OIDC which logs reasons for why JWT tokens fail to authenticate Also turns off HTTPS requirement for OIDC metadata fetching. NOT FOR PRODUCTION USE!
`oidcRequestedScopes` | `string[]`<br>OpenID Connect scopes to request when signing in
`oidcClaimNameMapping` | `string[]`<br>List of fields in /userinfo endpoint to try map to the standard name claim (see System.Security.Claims.ClaimTypes.Name)
`oidcClaimEmailMapping` | `string[]`<br>List of fields in /userinfo endpoint to try map to the standard email claim (see System.Security.Claims.ClaimTypes.Email)
`oidcClaimHordeUserMapping` | `string[]`<br>List of fields in /userinfo endpoint to try map to the Horde user claim (see HordeClaimTypes.User)
`oidcClaimHordePerforceUserMapping` | `string[]`<br>List of fields in /userinfo endpoint to try map to the Horde Perforce user claim (see HordeClaimTypes.PerforceUser)
`oidcApiRequestedScopes` | `string[]`<br>API scopes to request when acquiring OIDC access tokens
`oidcAddDefaultScopesAndMappings` | `boolean`<br>Add common scopes and mappings to above OIDC config fields Provided as a workaround since .NET config will only *merge* array entries when combining multiple config sources. Due to this unwanted behavior, having hard-coded defaults makes such fields unchangeable. See https://github.com/dotnet/runtime/issues/36569
`serverUrl` | `string`<br>Base URL this Horde server is accessible from For example https://horde.mystudio.com. If not set, a default is used based on current hostname. It's important this URL matches where users and agents access the server as it's used for signing auth tokens etc. Must be configured manually when running behind a reverse proxy or load balancer
`jwtIssuer` | `string`<br>Name of the issuer in bearer tokens from the server
`jwtExpiryTimeHours` | `integer`<br>Length of time before JWT tokens expire, in hours
`extendedJwtExpiryTimeHours` | `integer`<br>Length of time before extended JWT tokens expire, in hours, defaults to 1 week
`adminClaimType` | `string`<br>The claim type for administrators
`adminClaimValue` | `string`<br>Value of the claim type for administrators
`corsEnabled` | `boolean`<br>Whether to enable Cors, generally for development purposes
`corsOrigin` | `string`<br>Allowed Cors origin
`enableDebugEndpoints` | `boolean`<br>Whether to enable debug/administrative REST API endpoints
`enableNewAgentsByDefault` | `boolean`<br>Whether to automatically enable new agents by default. If false, new agents must manually be enabled before they can take on work.
`schedulePollingInterval` | `string`<br>Interval between rebuilding the schedule queue with a DB query.
`noResourceBackOffTime` | `string`<br>Interval between polling for new jobs
`initiateJobBackOffTime` | `string`<br>Interval between attempting to assign agents to take on jobs
`unknownErrorBackOffTime` | `string`<br>Interval between scheduling jobs when an unknown error occurs
`redisConnectionString` | `string`<br>Config for connecting to Redis server(s). Setting it to null will disable Redis use and connection See format at https://stackexchange.github.io/StackExchange.Redis/Configuration.html
`redisConnectionConfig` | `string`<br>
`redisReadOnlyMode` | `boolean`<br>Whether to disable writes to Redis.
`logServiceWriteCacheType` | `string`<br>Overridden settings for storage backends. Useful for running against a production server with custom backends.
`logJsonToStdOut` | `boolean`<br>Whether to log json to stdout
`logSessionRequests` | `boolean`<br>Whether to log requests to the UpdateSession and QueryServerState RPC endpoints
`scheduleTimeZone` | `string`<br>Timezone for evaluating schedules
`dashboardUrl` | `string`<br>The URl to use for generating links back to the dashboard.
`helpEmailAddress` | `string`<br>Help email address that users can contact with issues
`helpSlackChannel` | `string`<br>Help slack channel that users can use for issues
`globalThreadPoolMinSize` | `integer`<br>Set the minimum size of the global thread pool This value has been found in need of tweaking to avoid timeouts with the Redis client during bursts of traffic. Default is 16 for .NET Core CLR. The correct value is dependent on the traffic the Horde Server is receiving. For Epic's internal deployment, this is set to 40.
`configPath` | `string`<br>Path to the root config file. Relative to the server.json file by default.
`forceConfigUpdateOnStartup` | `boolean`<br>Forces configuration data to be read and updated as part of appplication startup, rather than on a schedule. Useful when running locally.
`openBrowser` | `boolean`<br>Whether to open a browser on startup
`featureFlags` | [FeatureFlagSettings](#featureflagsettings)<br>Experimental features to enable on the server.
`openTelemetry` | [OpenTelemetrySettings](#opentelemetrysettings)<br>Options for OpenTelemetry
`plugins` | [ServerPluginsConfig](#serverpluginsconfig)<br>Configuration for plugins

## RunMode (Enum)

Name | Description
---- | -----------
`None` | 
`Server` | 
`Worker` | 

## AuthMethod (Enum)

Authentication method used for logging users in

Name | Description
---- | -----------
`Anonymous` | No authentication enabled. *Only* for demo and testing purposes.
`Okta` | OpenID Connect authentication, tailored for Okta
`OpenIdConnect` | Generic OpenID Connect authentication, recommended for most
`Horde` | Authenticate using username and password credentials stored in Horde OpenID Connect (OIDC) is first and foremost recommended. But if you have a small installation (less than ~10 users) or lacking an OIDC provider, this is an option.

## FeatureFlagSettings

Feature flags to aid rollout of new features.
Once a feature is running in its intended state and is stable, the flag should be removed. A name and date of when the flag was created is noted next to it to help encourage this behavior. Try having them be just a flag, a boolean.


## OpenTelemetrySettings

OpenTelemetry configuration for collection and sending of traces and metrics.

Name | Description
---- | -----------
`enabled` | `boolean`<br>Whether OpenTelemetry exporting is enabled
`serviceName` | `string`<br>Service name
`serviceNamespace` | `string`<br>Service namespace
`serviceVersion` | `string`<br>Service version
`enableDatadogCompatibility` | `boolean`<br>Whether to enrich and format telemetry to fit presentation in Datadog
`attributes` | `string` `->` `string`<br>Extra attributes to set
`enableConsoleExporter` | `boolean`<br>Whether to enable the console exporter (for debugging purposes)
`protocolExporters` | `string` `->` [OpenTelemetryProtocolExporterSettings](#opentelemetryprotocolexportersettings)<br>Protocol exporters (key is a unique and arbitrary name)

## OpenTelemetryProtocolExporterSettings

Configuration for an OpenTelemetry exporter

Name | Description
---- | -----------
`endpoint` | `string`<br>Endpoint URL. Usually differs depending on protocol used.
`protocol` | `string`<br>Protocol for the exporter ('grpc' or 'httpprotobuf')

## ServerPluginsConfig

Name | Description
---- | -----------
`build` | [BuildServerConfig](#buildserverconfig)<br>Configuration for the build plugin
`analytics` | [AnalyticsServerConfig](#analyticsserverconfig)<br>Configuration for the analytics plugin
`compute` | [ComputeServerConfig](#computeserverconfig)<br>Configuration for the compute plugin
`exampleplugin` | [ExamplePluginServerConfig](#examplepluginserverconfig)<br>Configuration for the exampleplugin plugin
`storage` | [StorageServerConfig](#storageserverconfig)<br>Configuration for the storage plugin
`symbols` | [PluginServerConfig](#pluginserverconfig)<br>Configuration for the symbols plugin
`experimental` | [ExperimentalServerConfig](#experimentalserverconfig)<br>Configuration for the experimental plugin
`secrets` | [SecretsServerConfig](#secretsserverconfig)<br>Configuration for the secrets plugin
`tools` | [ToolsServerConfig](#toolsserverconfig)<br>Configuration for the tools plugin

## BuildServerConfig

Name | Description
---- | -----------
`perforce` | [PerforceConnectionSettings](#perforceconnectionsettings)`[]`<br>
`useLocalPerforceEnv` | `boolean`<br>
`perforceConnectionPoolSize` | `integer`<br>
`enableConformTasks` | `boolean`<br>
`p4SwarmUrl` | `string`<br>
`robomergeUrl` | `string`<br>
`commitsViewerUrl` | `string`<br>
`jiraUsername` | `string`<br>
`jiraApiToken` | `string`<br>
`jiraUrl` | `string`<br>
`sharedDeviceCheckoutDays` | `integer`<br>
`deviceProblemCooldownMinutes` | `integer`<br>
`deviceReportChannel` | `string`<br>
`disableSchedules` | `boolean`<br>
`slackToken` | `string`<br>
`slackSocketToken` | `string`<br>
`slackAdminToken` | `string`<br>
`slackUsers` | `string`<br>
`slackErrorPrefix` | `string`<br>
`slackWarningPrefix` | `string`<br>
`configNotificationChannel` | `string`<br>
`updateStreamsNotificationChannel` | `string`<br>
`jobNotificationChannel` | `string`<br>
`agentNotificationChannel` | `string`<br>
`testDataRetainMonths` | `integer`<br>
`testHealthHistoryEvaluationDays` | `integer`<br>
`testHealthReportRemindDays` | `integer`<br>
`blockCacheDir` | `string`<br>
`blockCacheSize` | `string`<br>
`blockCacheSizeBytes` | `integer`<br>
`commits` | [CommitSettings](#commitsettings)<br>
`enabled` | `boolean`<br>

## PerforceConnectionSettings

Name | Description
---- | -----------
`id` | `string`<br>
`serverAndPort` | `string`<br>
`credentials` | [PerforceCredentials](#perforcecredentials)<br>

## PerforceCredentials

Name | Description
---- | -----------
`userName` | `string`<br>
`password` | `string`<br>
`ticket` | `string`<br>

## CommitSettings

Name | Description
---- | -----------
`replicateMetadata` | `boolean`<br>
`replicateContent` | `boolean`<br>
`bundle` | [BundleOptions](#bundleoptions)<br>
`chunking` | [ChunkingOptions](#chunkingoptions)<br>

## BundleOptions

Options for configuring a bundle serializer

Name | Description
---- | -----------
`maxVersion` | [BundleVersion](#bundleversion-enum)<br>Maximum version number of bundles to write
`maxBlobSize` | `integer`<br>Maximum payload size fo a blob
`compressionFormat` | [BundleCompressionFormat](#bundlecompressionformat-enum)<br>Compression format to use
`minCompressionPacketSize` | `integer`<br>Minimum size of a block to be compressed
`maxWriteQueueLength` | `integer`<br>Maximum amount of data to store in memory. This includes any background writes as well as bundles being built.

## BundleVersion (Enum)

Bundle version number

Name | Description
---- | -----------
`Initial` | Initial version number
`ExportAliases` | Added the BundleExport.Alias property
`RemoveAliases` | Back out change to include aliases. Will likely do this through an API rather than baked into the data.
`InPlace` | Use data structures which support in-place reading and writing.
`ImportHashes` | Add import hashes to imported nodes
`LatestV1` | Last version using the V1 pipeline
`PacketSequence` | Structure bundles as a sequence of self-contained packets (uses V2 code)
`Latest` | The current version number
`LatestV2` | Last version using the V2 pipeline
`LatestPlusOne` | Last item in the enum. Used for

## BundleCompressionFormat (Enum)

Indicates the compression format in the bundle

Name | Description
---- | -----------
`None` | Packets are uncompressed
`LZ4` | LZ4 compression
`Gzip` | Gzip compression
`Oodle` | Oodle compression (Selkie)
`Brotli` | Brotli compression
`Zstd` | ZStandard compression

## ChunkingOptions

Options for creating file nodes

Name | Description
---- | -----------
`leafOptions` | [LeafChunkedDataNodeOptions](#leafchunkeddatanodeoptions)<br>Options for creating leaf nodes
`interiorOptions` | [InteriorChunkedDataNodeOptions](#interiorchunkeddatanodeoptions)<br>Options for creating interior nodes

## LeafChunkedDataNodeOptions

Options for creating a specific type of file nodes

Name | Description
---- | -----------
`minSize` | `integer`<br>Minimum chunk size
`maxSize` | `integer`<br>Maximum chunk size. Chunks will be split on this boundary if another match is not found.
`targetSize` | `integer`<br>Target chunk size for content-slicing
`windowSize` | `integer`<br>Window size to use when scanning for split points
`threshold` | `integer`<br>Accessor for the BuzHash chunking threshold

## InteriorChunkedDataNodeOptions

Options for creating interior nodes

Name | Description
---- | -----------
`minChildCount` | `integer`<br>Minimum number of children in each node
`targetChildCount` | `integer`<br>Target number of children in each node
`maxChildCount` | `integer`<br>Maximum number of children in each node
`sliceThreshold` | `integer`<br>Threshold hash value for splitting interior nodes

## AnalyticsServerConfig

Name | Description
---- | -----------
`sinks` | [TelemetrySinkConfig](#telemetrysinkconfig)<br>
`enabled` | `boolean`<br>

## TelemetrySinkConfig

Name | Description
---- | -----------
`epic` | [EpicTelemetryConfig](#epictelemetryconfig)<br>
`mongo` | [MongoTelemetryConfig](#mongotelemetryconfig)<br>

## EpicTelemetryConfig

Name | Description
---- | -----------
`url` | `string`<br>
`appId` | `string`<br>
`enabled` | `boolean`<br>

## MongoTelemetryConfig

Name | Description
---- | -----------
`retainDays` | `number`<br>
`enabled` | `boolean`<br>

## ComputeServerConfig

Name | Description
---- | -----------
`enableUpgradeTasks` | `boolean`<br>
`withAws` | `boolean`<br>
`awsRegions` | `string[]`<br>
`awsAutoScalingQueueUrls` | `string[]`<br>
`fleetManagerV2` | [FleetManagerType](#fleetmanagertype-enum)<br>
`fleetManagerV2Config` | `object`<br>
`autoEnrollAgents` | `boolean`<br>
`defaultAgentPoolSizeStrategy` | [PoolSizeStrategy](#poolsizestrategy-enum)<br>
`agentPoolScaleOutCooldownSeconds` | `integer`<br>
`agentPoolScaleInCooldownSeconds` | `integer`<br>
`sessionConflictEnabled` | `boolean`<br>
`sessionConflictThreshold` | `integer`<br>
`sessionConflictWindowSeconds` | `integer`<br>
`computeTunnelPort` | `integer`<br>
`computeTunnelAddress` | `string`<br>
`enabled` | `boolean`<br>

## FleetManagerType (Enum)

Name | Description
---- | -----------
`Default` | 
`NoOp` | 
`Aws` | 
`AwsReuse` | 
`AwsRecycle` | 
`AwsAsg` | 

## PoolSizeStrategy (Enum)

Name | Description
---- | -----------
`LeaseUtilization` | 
`JobQueue` | 
`NoOp` | 
`ComputeQueueAwsMetric` | 
`LeaseUtilizationAwsMetric` | 

## ExamplePluginServerConfig

Name | Description
---- | -----------
`enabled` | `boolean`<br>

## StorageServerConfig

Name | Description
---- | -----------
`bundleCacheDir` | `string`<br>
`bundleCacheSize` | `string`<br>
`bundleCacheSizeBytes` | `integer`<br>
`backends` | [BackendConfig](#backendconfig)`[]`<br>
`enabled` | `boolean`<br>

## BackendConfig

Name | Description
---- | -----------
`id` | `string`<br>
`base` | `string`<br>
`secondary` | `string`<br>
`type` | [StorageBackendType](#storagebackendtype-enum)<br>
`baseDir` | `string`<br>
`awsBucketName` | `string`<br>
`awsBucketPath` | `string`<br>
`awsCredentials` | [AwsCredentialsType](#awscredentialstype-enum)<br>
`awsRole` | `string`<br>
`awsProfile` | `string`<br>
`awsRegion` | `string`<br>
`azureConnectionString` | `string`<br>
`azureContainerName` | `string`<br>
`relayServer` | `string`<br>
`relayToken` | `string`<br>
`gcsBucketName` | `string`<br>
`gcsBucketPath` | `string`<br>

## StorageBackendType (Enum)

Name | Description
---- | -----------
`FileSystem` | 
`Aws` | 
`Azure` | 
`Gcs` | 
`Memory` | 

## AwsCredentialsType (Enum)

Name | Description
---- | -----------
`Default` | 
`Profile` | 
`AssumeRole` | 
`AssumeRoleWebIdentity` | 

## PluginServerConfig

Name | Description
---- | -----------
`enabled` | `boolean`<br>

## ExperimentalServerConfig

Name | Description
---- | -----------
`enabled` | `boolean`<br>

## SecretsServerConfig

Name | Description
---- | -----------
`withAws` | `boolean`<br>
`enabled` | `boolean`<br>

## ToolsServerConfig

Name | Description
---- | -----------
`bundledTools` | [BundledToolConfig](#bundledtoolconfig)`[]`<br>
`enabled` | `boolean`<br>

## BundledToolConfig

Name | Description
---- | -----------
`version` | `string`<br>
`refName` | `string`<br>
`dataDir` | `string`<br>
`id` | `string`<br>
`name` | `string`<br>
`description` | `string`<br>
`category` | `string`<br>
`group` | `string`<br>
`platforms` | `string[]`<br>
`public` | `boolean`<br>
`showInUgs` | `boolean`<br>
`showInDashboard` | `boolean`<br>
`showInToolbox` | `boolean`<br>
`metadata` | `string` `->` `string`<br>
`namespaceId` | `string`<br>
`acl` | [AclConfig](#aclconfig)<br>

## AclConfig

Name | Description
---- | -----------
`entries` | [AclEntryConfig](#aclentryconfig)`[]`<br>
`profiles` | [AclProfileConfig](#aclprofileconfig)`[]`<br>
`inherit` | `boolean`<br>
`exceptions` | `string[]`<br>

## AclEntryConfig

Name | Description
---- | -----------
`claim` | [AclClaimConfig](#aclclaimconfig)<br>
`actions` | `string[]`<br>
`profiles` | `string[]`<br>

## AclClaimConfig

Name | Description
---- | -----------
`type` | `string`<br>
`value` | `string`<br>

## AclProfileConfig

Name | Description
---- | -----------
`id` | `string`<br>
`actions` | `string[]`<br>
`excludeActions` | `string[]`<br>
`extends` | `string[]`<br>
