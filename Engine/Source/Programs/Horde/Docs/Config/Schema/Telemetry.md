[Horde](../../../README.md) > [Configuration](../../Config.md) > *.telemetry.json

# *.telemetry.json

Name | Description
---- | -----------
`id` | `string`<br>
`acl` | [AclConfig](#aclconfig)<br>
`metrics` | [MetricConfig](#metricconfig)`[]`<br>
`views` | [TelemetryViewConfig](#telemetryviewconfig)`[]`<br>
`include` | [ConfigInclude](#configinclude)`[]`<br>
`macros` | [ConfigMacro](#configmacro)`[]`<br>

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

## MetricConfig

Name | Description
---- | -----------
`id` | `string`<br>
`filter` | `string`<br>
`property` | `string`<br>
`groupBy` | `string`<br>
`function` | [AggregationFunction](#aggregationfunction-enum)<br>
`percentile` | `integer`<br>
`topN` | `integer`<br>
`bottomN` | `integer`<br>
`interval` | `string`<br>

## AggregationFunction (Enum)

Name | Description
---- | -----------
`Count` | 
`Min` | 
`Max` | 
`Sum` | 
`Average` | 
`Percentile` | 

## TelemetryViewConfig

A telemetry view of related metrics, divided into categofies

Name | Description
---- | -----------
`id` | `string`<br>Identifier for the view
`name` | `string`<br>The name of the view
`telemetryStoreId` | `string`<br>The telemetry store this view uses
`variables` | [TelemetryVariableConfig](#telemetryvariableconfig)`[]`<br>The variables used to filter the view data
`categories` | [TelemetryCategoryConfig](#telemetrycategoryconfig)`[]`<br>The categories contained within the view

## TelemetryVariableConfig

A telemetry view variable used for filtering the charting data

Name | Description
---- | -----------
`name` | `string`<br>The name of the variable for display purposes
`group` | `string`<br>The associated data group attached to the variable
`defaults` | `string[]`<br>The default values to select

## TelemetryCategoryConfig

A chart categody, will be displayed on the dashbord under an associated pivot

Name | Description
---- | -----------
`name` | `string`<br>The name of the category
`charts` | [TelemetryChartConfig](#telemetrychartconfig)`[]`<br>The charts contained within the category

## TelemetryChartConfig

Telemetry chart configuraton

Name | Description
---- | -----------
`name` | `string`<br>The name of the chart, will be displayed on the dashboard
`display` | [TelemetryMetricUnitType](#telemetrymetricunittype-enum)<br>The unit to display
`graph` | [TelemetryMetricGraphType](#telemetrymetricgraphtype-enum)<br>The graph type
`metrics` | [TelemetryChartMetricConfig](#telemetrychartmetricconfig)`[]`<br>List of configured metrics
`min` | `integer`<br>The min unit value for clamping chart
`max` | `integer`<br>The max unit value for clamping chart

## TelemetryMetricUnitType (Enum)

The units used to present the telemetry

Name | Description
---- | -----------
`Time` | Time duration
`Ratio` | Ratio 0-100%
`Value` | Artbitrary numeric value

## TelemetryMetricGraphType (Enum)

The type of

Name | Description
---- | -----------
`Line` | A line graph
`Indicator` | Key performance indicator (KPI) chart with thrasholds

## TelemetryChartMetricConfig

Metric attached to a telemetry chart

Name | Description
---- | -----------
`id` | `string`<br>Associated metric id
`threshold` | `integer`<br>The threshold for KPI values
`alias` | `string`<br>The metric alias for display purposes

## ConfigInclude

Name | Description
---- | -----------
`path` | `string`<br>

## ConfigMacro

Name | Description
---- | -----------
`name` | `string`<br>
`value` | `string`<br>
