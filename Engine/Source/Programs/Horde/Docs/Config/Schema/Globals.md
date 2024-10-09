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
`acl` | [AclConfig](#aclconfig)<br>Access control list

## ConfigInclude

Directive to merge config data from another source

Name | Description
---- | -----------
`path` | `string`<br>Path to the config data to be included. May be relative to the including file's location.

## ConfigMacro

Declares a config macro

Name | Description
---- | -----------
`name` | `string`<br>Name of the macro property
`value` | `string`<br>Value for the macro property

## ScheduledDowntime

Settings for the maintenance window

Name | Description
---- | -----------
`startTime` | `string`<br>Start time
`finishTime` | `string`<br>Finish time
`frequency` | [ScheduledDowntimeFrequency](#scheduleddowntimefrequency-enum)<br>Frequency that the window repeats

## ScheduledDowntimeFrequency (Enum)

How frequently the maintence window repeats

Name | Description
---- | -----------
`Once` | Once
`Daily` | Every day
`Weekly` | Every week

## GlobalPluginsConfig

Name | Description
---- | -----------
`analytics` | [AnalyticsConfig](#analyticsconfig)<br>Configuration for the analytics plugin
`ddc` | [EmptyPluginConfig](#emptypluginconfig)<br>Configuration for the ddc plugin
`secrets` | [SecretsConfig](#secretsconfig)<br>Configuration for the secrets plugin
`storage` | [StorageConfig](#storageconfig)<br>Configuration for the storage plugin
`symbols` | [SymbolsConfig](#symbolsconfig)<br>Configuration for the symbols plugin
`tools` | [ToolsConfig](#toolsconfig)<br>Configuration for the tools plugin

## AnalyticsConfig

Config settings for analytics

Name | Description
---- | -----------
`stores` | [TelemetryStoreConfig](Telemetry.md)`[]`<br>Metrics to aggregate on the Horde server

## EmptyPluginConfig

Empty implementation of


## SecretsConfig

Configuration for the secrets system

Name | Description
---- | -----------
`secrets` | [SecretConfig](#secretconfig)`[]`<br>List of secrets

## SecretConfig

Configuration for a secret value

Name | Description
---- | -----------
`id` | `string`<br>Identifier for this secret
`data` | `string` `->` `string`<br>Key/value pairs associated with this secret
`sources` | [ExternalSecretConfig](#externalsecretconfig)`[]`<br>Providers to source key/value pairs from
`acl` | [AclConfig](#aclconfig)<br>Defines access to this particular secret

## ExternalSecretConfig

Configuration for an external secret provider

Name | Description
---- | -----------
`provider` | `string`<br>Name of the provider to use
`format` | [ExternalSecretFormat](#externalsecretformat-enum)<br>Format of the secret
`key` | `string`<br>Optional key indicating the parameter to set in the resulting data array. Required if if  is .
`path` | `string`<br>Optional value indicating what to fetch from the provider

## ExternalSecretFormat (Enum)

Format describing how to parse external secret values

Name | Description
---- | -----------
`Text` | Secret is a plain text value which will be stored using the external secret key
`Json` | Secret is a JSON formatted string containing key/value pairs

## AclConfig

Parameters to update an ACL

Name | Description
---- | -----------
`entries` | [AclEntryConfig](#aclentryconfig)`[]`<br>Entries to replace the existing ACL
`profiles` | [AclProfileConfig](#aclprofileconfig)`[]`<br>Defines profiles which allow grouping sets of actions into named collections
`inherit` | `boolean`<br>Whether to inherit permissions from the parent ACL
`exceptions` | `string[]`<br>List of exceptions to the inherited setting

## AclEntryConfig

Individual entry in an ACL

Name | Description
---- | -----------
`claim` | [AclClaimConfig](#aclclaimconfig)<br>Name of the user or group
`actions` | `string[]`<br>Array of actions to allow
`profiles` | `string[]`<br>List of profiles to grant

## AclClaimConfig

New claim to create

Name | Description
---- | -----------
`type` | `string`<br>The claim type
`value` | `string`<br>The claim value

## AclProfileConfig

Configuration for an ACL profile. This defines a preset group of actions which can be given to a user via an ACL entry.

Name | Description
---- | -----------
`id` | `string`<br>Identifier for this profile
`actions` | `string[]`<br>Actions to include
`excludeActions` | `string[]`<br>Actions to exclude from the inherited actions
`extends` | `string[]`<br>Other profiles to extend from

## StorageConfig

Configuration for storage

Name | Description
---- | -----------
`enableGc` | `boolean`<br>Whether to enable garbage collection
`enableGcVerification` | `boolean`<br>Whether to enable garbage collection in verification mode (nothing deleted, just logging on access to deleted blobs)
`backends` | [BackendConfig](#backendconfig)`[]`<br>List of storage backends
`namespaces` | [NamespaceConfig](#namespaceconfig)`[]`<br>List of namespaces for storage

## BackendConfig

Common settings object for different providers

Name | Description
---- | -----------
`id` | `string`<br>The storage backend ID
`base` | `string`<br>Base backend to copy default settings from
`secondary` | `string`<br>Specifies another backend to read from if an object is not found in this one. Can be used when migrating data from one backend to another.
`type` | [StorageBackendType](#storagebackendtype-enum)<br>
`baseDir` | `string`<br>
`awsBucketName` | `string`<br>Name of the bucket to use
`awsBucketPath` | `string`<br>Base path within the bucket
`awsCredentials` | [AwsCredentialsType](#awscredentialstype-enum)<br>Type of credentials to use
`awsRole` | `string`<br>ARN of a role to assume
`awsProfile` | `string`<br>The AWS profile to read credentials form
`awsRegion` | `string`<br>Region to connect to
`azureConnectionString` | `string`<br>Connection string for Azure
`azureContainerName` | `string`<br>Name of the container
`relayServer` | `string`<br>
`relayToken` | `string`<br>

## StorageBackendType (Enum)

Types of storage backend to use

Name | Description
---- | -----------
`FileSystem` | Local filesystem
`Aws` | AWS S3
`Azure` | Azure blob store
`Memory` | In-memory only (for testing)

## AwsCredentialsType (Enum)

Credentials to use for AWS

Name | Description
---- | -----------
`Default` | Use default credentials from the AWS SDK
`Profile` | Read credentials from the  profile in the AWS config file
`AssumeRole` | Assume a particular role. Should specify ARN in
`AssumeRoleWebIdentity` | Assume a particular role using the current environment variables.

## NamespaceConfig

Configuration of a particular namespace

Name | Description
---- | -----------
`id` | `string`<br>Identifier for this namespace
`backend` | `string`<br>Backend to use for this namespace
`prefix` | `string`<br>Prefix for items within this namespace
`gcFrequencyHrs` | `number`<br>How frequently to run garbage collection, in hours.
`gcDelayHrs` | `number`<br>How long to keep newly uploaded orphanned objects before allowing them to be deleted, in hours.
`enableAliases` | `boolean`<br>Support querying exports by their aliases
`acl` | [AclConfig](#aclconfig)<br>Access list for this namespace

## SymbolsConfig

Configuration for the tools system

Name | Description
---- | -----------
`stores` | [SymbolStoreConfig](#symbolstoreconfig)`[]`<br>List of symbol stores

## SymbolStoreConfig

Configuration for a symbol store

Name | Description
---- | -----------
`id` | `string`<br>Identifier for this store
`namespaceId` | `string`<br>Configuration for the symbol store backend
`public` | `boolean`<br>Whether to make this store available without auth
`acl` | [AclConfig](#aclconfig)<br>Access to the symbol store

## ToolsConfig

Configuration for the tools system

Name | Description
---- | -----------
`tools` | [ToolConfig](#toolconfig)`[]`<br>Tool configurations

## ToolConfig

Options for configuring a tool

Name | Description
---- | -----------
`id` | `string`<br>Unique identifier for the tool
`name` | `string`<br>Name of the tool
`description` | `string`<br>Description for the tool
`category` | `string`<br>Category for the tool. Will cause the tool to be shown in a different tab in the dashboard.
`group` | `string`<br>Grouping key for different variations of the same tool. The dashboard will show these together.
`platforms` | `string[]`<br>Platforms for this tool. Takes the form of a NET RID (https://learn.microsoft.com/en-us/dotnet/core/rid-catalog).
`public` | `boolean`<br>Whether this tool should be exposed for download on a public endpoint without authentication
`showInUgs` | `boolean`<br>Whether to show this tool for download in the UGS tools menu
`showInDashboard` | `boolean`<br>Whether to show this tool for download in the dashboard
`showInToolbox` | `boolean`<br>Whether to show this tool for download in Unreal Toolbox
`metadata` | `string` `->` `string`<br>Metadata for this tool
`namespaceId` | `string`<br>Default namespace for new deployments of this tool
`acl` | [AclConfig](#aclconfig)<br>Permissions for the tool
