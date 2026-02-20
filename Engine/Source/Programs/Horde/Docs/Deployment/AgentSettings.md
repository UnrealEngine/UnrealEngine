[Horde](../../README.md) > [Deployment](../Deployment.md) > [Agent](Agent.md) > Agent.json (Agent)

# Agent.json (Agent)

All Horde-specific settings are stored in a root object called `Horde`. Other .NET functionality may be configured using properties in the root of this file.

Name | Description
---- | -----------
`serverProfiles` | `string` `->` [ServerProfile](#serverprofile)<br>
`server` | `string`<br>
`name` | `string`<br>
`mode` | [AgentMode](#agentmode-enum)<br>
`installed` | `boolean`<br>
`ephemeral` | `boolean`<br>
`workingDir` | [DirectoryReference](#directoryreference)<br>
`logsDir` | [DirectoryReference](#directoryreference)<br>
`shareMountingEnabled` | `boolean`<br>
`shares` | [MountNetworkShare](#mountnetworkshare)`[]`<br>
`wineExecutablePath` | `string`<br>
`containerEngineExecutablePath` | `string`<br>
`writeStepOutputToLogger` | `boolean`<br>
`enableAwsEc2Support` | `boolean`<br>
`useLocalStorageClient` | `boolean`<br>
`computeIp` | `string`<br>
`computePort` | `integer`<br>
`openTelemetry` | [OpenTelemetrySettings](#opentelemetrysettings)<br>
`enableTelemetry` | `boolean`<br>
`telemetryReportInterval` | `integer`<br>
`bundleCacheSize` | `integer`<br>
`cpuCount` | `integer`<br>
`cpuMultiplier` | `number`<br>
`ramGb` | `integer`<br>
`properties` | `string` `->` `string`<br>
`adminEndpoints` | `string[]`<br>
`healthCheckEndpoints` | `string[]`<br>
`tempStorageMaxBatchSize` | `integer`<br>

## ServerProfile

Name | Description
---- | -----------
`name` | `string`<br>
`environment` | `string`<br>
`url` | `string`<br>
`token` | `string`<br>
`useInteractiveAuth` | `boolean`<br>
`thumbprint` | `string`<br>
`thumbprints` | `string[]`<br>

## AgentMode (Enum)

Name | Description
---- | -----------
`Dedicated` | 
`Workstation` | 

## DirectoryReference

Name | Description
---- | -----------
`parentDirectory` | [DirectoryReference](#directoryreference)<br>
`fullName` | `string`<br>

## MountNetworkShare

Name | Description
---- | -----------
`mountPoint` | `string`<br>
`remotePath` | `string`<br>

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
