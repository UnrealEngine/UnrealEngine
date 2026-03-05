[Horde](../../../README.md) > [Configuration](../../Config.md) > Globals.json

# Globals.json

Global configuration

Name | Description
---- | -----------
`version` | `integer`<br>Version number for the server. Values are indicated by the .
`include` | [ConfigInclude](#configinclude)`[]`<br>Other paths to include
`macros` | [ConfigMacro](#configmacro)`[]`<br>Macros within the global scope
`dashboard` | [DashboardConfig](Dashboard.md)<br>Settings for the dashboard
`downtime` | [ScheduledDowntime](#scheduleddowntime)`[]`<br>List of scheduled downtime
`plugins` | [GlobalPluginsConfig](#globalpluginsconfig)<br>Plugin config objects
`parameters` | `object`<br>General parameters for other tools. Can be queried through the api/v1/parameters endpoint.
`resolveSecrets` | `boolean`<br>Whether to enable resolving secrets in config properties
`acl` | [AclConfig](#aclconfig)<br>Access control list

## ConfigInclude

Name | Description
---- | -----------
`path` | `string`<br>

## ConfigMacro

Name | Description
---- | -----------
`name` | `string`<br>
`value` | `string`<br>

## ScheduledDowntime

Settings for the maintenance window

Name | Description
---- | -----------
`startTime` | `string`<br>Start time
`finishTime` | `string`<br>Finish time
`duration` | `string`<br>Duration of the maintenance window. An alternative to FinishTime.
`timeZone` | `string`<br>The name of time zone to set the Coordinated Universal Time (UTC) offset for StartTime and FinishTime.
`frequency` | [ScheduledDowntimeFrequency](#scheduleddowntimefrequency-enum)<br>Frequency that the window repeats

## ScheduledDowntimeFrequency (Enum)

How frequently the maintenance window repeats

Name | Description
---- | -----------
`Once` | Once
`Daily` | Every day
`Weekly` | Every week

## GlobalPluginsConfig

Name | Description
---- | -----------
`build` | [BuildConfig](#buildconfig)<br>Configuration for the build plugin
`analytics` | [AnalyticsConfig](#analyticsconfig)<br>Configuration for the analytics plugin
`compute` | [ComputeConfig](#computeconfig)<br>Configuration for the compute plugin
`exampleplugin` | [ExamplePluginConfig](#examplepluginconfig)<br>Configuration for the exampleplugin plugin
`storage` | [StorageConfig](#storageconfig)<br>Configuration for the storage plugin
`symbols` | [SymbolsConfig](#symbolsconfig)<br>Configuration for the symbols plugin
`experimental` | [ExperimentalConfig](#experimentalconfig)<br>Configuration for the experimental plugin
`secrets` | [SecretsConfig](#secretsconfig)<br>Configuration for the secrets plugin
`tools` | [ToolsConfig](#toolsconfig)<br>Configuration for the tools plugin

## BuildConfig

Name | Description
---- | -----------
`perforceClusters` | [PerforceCluster](#perforcecluster)`[]`<br>
`devices` | [DeviceConfig](#deviceconfig)<br>
`maxConformCount` | `integer`<br>
`agentShutdownIfDisabledGracePeriod` | `string`<br>
`artifactTypes` | [ArtifactTypeConfig](#artifacttypeconfig)`[]`<br>
`projects` | [ProjectConfig](Projects.md)`[]`<br>
`enableConformTasks` | `boolean`<br>
`enableJobTaskConformCheck` | `boolean`<br>
`issueFixedTag` | `string`<br>
`issues` | [IssueConfig](Issues.md)<br>
`enableIssueRootCauseAnalysisNotifications` | `boolean`<br>
`autoRcaUseMultiStage` | `boolean`<br>
`maxConcurrentRcaRequests` | `integer`<br>
`issueFindSuspectsMaxSuccessDays` | `integer`<br>
`issueFindSuspectsMaxScoringSeconds` | `integer`<br>
`issueFindSuspectsMaxChanges` | `integer`<br>
`issueFindSuspectsEnableParallelScoring` | `boolean`<br>
`issueFindSuspectsMaxParallelism` | `integer`<br>
`issueFindSuspectsEnableEarlyExit` | `boolean`<br>
`issueFindSuspectsEnableBidirectionalQuery` | `boolean`<br>
`issueFindSuspectsEnableFingerprintFallback` | `boolean`<br>
`issueFingerprintFallbackMinScore` | `integer`<br>
`issueFingerprintFallbackMaxAgeDays` | `integer`<br>
`issueFingerprintFallbackExcludedTypes` | `string[]`<br>
`enableExpandedIgnorePatterns` | `boolean`<br>
`lowContextFingerprintTypes` | `string[]`<br>

## PerforceCluster

Name | Description
---- | -----------
`name` | `string`<br>
`serviceAccount` | `string`<br>
`canImpersonate` | `boolean`<br>
`supportsPartitionedWorkspaces` | `boolean`<br>
`servers` | [PerforceServer](#perforceserver)`[]`<br>
`credentials` | [PerforceCredentials](#perforcecredentials)`[]`<br>
`autoSdk` | [AutoSdkWorkspace](#autosdkworkspace)`[]`<br>

## PerforceServer

Name | Description
---- | -----------
`serverAndPort` | `string`<br>
`healthCheck` | `boolean`<br>
`resolveDns` | `boolean`<br>
`maxConformCount` | `integer`<br>
`condition` | `string`<br>
`properties` | `string[]`<br>

## PerforceCredentials

Name | Description
---- | -----------
`userName` | `string`<br>
`password` | `string`<br>
`ticket` | `string`<br>

## AutoSdkWorkspace

Name | Description
---- | -----------
`name` | `string`<br>
`properties` | `string[]`<br>
`userName` | `string`<br>
`stream` | `string`<br>

## DeviceConfig

Name | Description
---- | -----------
`platforms` | [DevicePlatformConfig](#deviceplatformconfig)`[]`<br>
`pools` | [DevicePoolConfig](#devicepoolconfig)`[]`<br>

## DevicePlatformConfig

Name | Description
---- | -----------
`id` | `string`<br>
`name` | `string`<br>
`models` | `string[]`<br>
`legacyNames` | `string[]`<br>
`legacyPerfSpecHighModel` | `string`<br>

## DevicePoolConfig

Name | Description
---- | -----------
`id` | `string`<br>
`name` | `string`<br>
`poolType` | [DevicePoolType](#devicepooltype-enum)<br>
`projectIds` | `string[]`<br>

## DevicePoolType (Enum)

The type of device pool

Name | Description
---- | -----------
`Automation` | Available to CIS jobs
`Shared` | Shared by users with remote checking and checkouts

## ArtifactTypeConfig

Name | Description
---- | -----------
`name` | `string`<br>
`type` | `string`<br>
`acl` | [AclConfig](#aclconfig)<br>
`keepCount` | `integer`<br>
`keepDays` | `integer`<br>
`namespaceId` | `string`<br>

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

## AnalyticsConfig

Name | Description
---- | -----------
`stores` | [TelemetryStoreConfig](Telemetry.md)`[]`<br>

## ComputeConfig

Name | Description
---- | -----------
`include` | [ConfigInclude](#configinclude)`[]`<br>
`macros` | [ConfigMacro](#configmacro)`[]`<br>
`acl` | [AclConfig](#aclconfig)<br>
`versionEnum` | [ConfigVersion](#configversion-enum)<br>
`telemetryStoreId` | `string`<br>
`rates` | [AgentRateConfig](#agentrateconfig)`[]`<br>
`clusters` | [ComputeClusterConfig](#computeclusterconfig)`[]`<br>
`pools` | [PoolConfig](#poolconfig)`[]`<br>
`software` | [AgentSoftwareConfig](#agentsoftwareconfig)`[]`<br>
`networks` | [NetworkConfig](#networkconfig)`[]`<br>

## ConfigVersion (Enum)

Name | Description
---- | -----------
`None` | 
`Initial` | 
`PoolsInConfigFiles` | 
`IncrementalPoolMigration` | 
`Latest` | 
`LatestPlusOne` | 

## AgentRateConfig

Name | Description
---- | -----------
`condition` | `string`<br>
`rate` | `number`<br>

## ComputeClusterConfig

Name | Description
---- | -----------
`id` | `string`<br>
`namespaceId` | `string`<br>
`requestBucketId` | `string`<br>
`responseBucketId` | `string`<br>
`condition` | `string`<br>
`acl` | [AclConfig](#aclconfig)<br>
`uba` | [UbaComputeClusterConfig](#ubacomputeclusterconfig)<br>

## UbaComputeClusterConfig

Name | Description
---- | -----------
`cacheEndpoint` | `string`<br>
`cacheHttpEndpoint` | `string`<br>
`cacheHttpCrypto` | `string`<br>

## PoolConfig

Name | Description
---- | -----------
`id` | `string`<br>
`base` | `string`<br>
`name` | `string`<br>
`condition` | `string`<br>
`properties` | `string` `->` `string`<br>
`color` | [PoolColor](#poolcolor-enum)<br>
`enableAutoscaling` | `boolean`<br>
`minAgents` | `integer`<br>
`numReserveAgents` | `integer`<br>
`conformInterval` | `string`<br>
`scaleOutCooldown` | `string`<br>
`scaleInCooldown` | `string`<br>
`shutdownIfDisabledGracePeriod` | `string`<br>
`sizeStrategy` | [PoolSizeStrategy](#poolsizestrategy-enum)<br>
`sizeStrategies` | [PoolSizeStrategyInfo](#poolsizestrategyinfo)`[]`<br>
`fleetManagers` | [FleetManagerInfo](#fleetmanagerinfo)`[]`<br>
`leaseUtilizationSettings` | [LeaseUtilizationSettings](#leaseutilizationsettings)<br>
`jobQueueSettings` | [JobQueueSettings](#jobqueuesettings)<br>
`computeQueueAwsMetricSettings` | [ComputeQueueAwsMetricSettings](#computequeueawsmetricsettings)<br>

## PoolColor (Enum)

Name | Description
---- | -----------
`Default` | 
`Blue` | 
`Orange` | 
`Green` | 
`Gray` | 

## PoolSizeStrategy (Enum)

Name | Description
---- | -----------
`LeaseUtilization` | 
`JobQueue` | 
`NoOp` | 
`ComputeQueueAwsMetric` | 
`LeaseUtilizationAwsMetric` | 

## PoolSizeStrategyInfo

Name | Description
---- | -----------
`type` | [PoolSizeStrategy](#poolsizestrategy-enum)<br>
`condition` | `string`<br>
`config` | `object`<br>
`extraAgentCount` | `integer`<br>

## FleetManagerInfo

Name | Description
---- | -----------
`type` | [FleetManagerType](#fleetmanagertype-enum)<br>
`condition` | `string`<br>
`config` | `object`<br>

## FleetManagerType (Enum)

Name | Description
---- | -----------
`Default` | 
`NoOp` | 
`Aws` | 
`AwsReuse` | 
`AwsRecycle` | 
`AwsAsg` | 

## LeaseUtilizationSettings

Name | Description
---- | -----------
`sampleTimeSec` | `integer`<br>
`numSamples` | `integer`<br>
`numSamplesForResult` | `integer`<br>
`minAgents` | `integer`<br>
`numReserveAgents` | `integer`<br>

## JobQueueSettings

Name | Description
---- | -----------
`scaleOutFactor` | `number`<br>
`scaleInFactor` | `number`<br>
`samplePeriodMin` | `integer`<br>
`readyTimeThresholdSec` | `integer`<br>

## ComputeQueueAwsMetricSettings

Name | Description
---- | -----------
`computeClusterId` | `string`<br>
`namespace` | `string`<br>

## AgentSoftwareConfig

Name | Description
---- | -----------
`toolId` | `string`<br>
`condition` | `string`<br>

## NetworkConfig

Name | Description
---- | -----------
`id` | `string`<br>
`cidrBlock` | `string`<br>
`description` | `string`<br>
`computeId` | `string`<br>

## ExamplePluginConfig

Name | Description
---- | -----------
`greetingMessage` | `string`<br>

## StorageConfig

Name | Description
---- | -----------
`enableGc` | `boolean`<br>
`enableGcVerification` | `boolean`<br>
`gcWorkerCount` | `integer`<br>
`gcQueueLimit` | `integer`<br>
`enableReliableGcEnqueue` | `boolean`<br>
`enablePerNamespaceQueueIsolation` | `boolean`<br>
`gcBlobIngestionBatchSize` | `integer`<br>
`gcBatchSize` | `integer`<br>
`backends` | [BackendConfig](#backendconfig)`[]`<br>
`namespaces` | [NamespaceConfig](#namespaceconfig)`[]`<br>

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

## NamespaceConfig

Name | Description
---- | -----------
`id` | `string`<br>
`backend` | `string`<br>
`prefix` | `string`<br>
`gcFrequencyHrs` | `number`<br>
`gcDelayHrs` | `number`<br>
`enableAliases` | `boolean`<br>
`acl` | [AclConfig](#aclconfig)<br>

## SymbolsConfig

Name | Description
---- | -----------
`stores` | [SymbolStoreConfig](#symbolstoreconfig)`[]`<br>

## SymbolStoreConfig

Name | Description
---- | -----------
`id` | `string`<br>
`namespaceId` | `string`<br>
`public` | `boolean`<br>
`acl` | [AclConfig](#aclconfig)<br>

## ExperimentalConfig

Name | Description
---- | -----------
`notifications` | [NotificationConfig](Notification.md)`[]`<br>

## SecretsConfig

Name | Description
---- | -----------
`secrets` | [SecretConfig](#secretconfig)`[]`<br>
`providerConfigs` | [SecretProviderConfig](#secretproviderconfig)`[]`<br>

## SecretConfig

Name | Description
---- | -----------
`id` | `string`<br>
`data` | `string` `->` `string`<br>
`sources` | [ExternalSecretConfig](#externalsecretconfig)`[]`<br>
`acl` | [AclConfig](#aclconfig)<br>

## ExternalSecretConfig

Name | Description
---- | -----------
`providerConfig` | `string`<br>
`provider` | `string`<br>
`format` | [ExternalSecretFormat](#externalsecretformat-enum)<br>
`key` | `string`<br>
`path` | `string`<br>

## ExternalSecretFormat (Enum)

Name | Description
---- | -----------
`Text` | 
`Json` | 

## SecretProviderConfig

Name | Description
---- | -----------
`name` | `string`<br>
`provider` | `string`<br>
`hcpVault` | [HcpVaultConfig](#hcpvaultconfig)<br>
`azureKeyVault` | [AzureKeyVaultConfig](#azurekeyvaultconfig)<br>

## HcpVaultConfig

Name | Description
---- | -----------
`preSharedKey` | `string`<br>
`endPoint` | `string`<br>
`awsArnRole` | `string`<br>
`awsIamServerId` | `string`<br>
`role` | `string`<br>
`credentials` | [HcpVaultCredentialsType](#hcpvaultcredentialstype-enum)<br>

## HcpVaultCredentialsType (Enum)

Name | Description
---- | -----------
`PreSharedKey` | 
`AwsAuth` | 

## AzureKeyVaultConfig

Name | Description
---- | -----------
`vaultUri` | `string`<br>

## ToolsConfig

Name | Description
---- | -----------
`tools` | [ToolConfig](#toolconfig)`[]`<br>

## ToolConfig

Name | Description
---- | -----------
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
