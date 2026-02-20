[Horde](../../../README.md) > [Configuration](../../Config.md) > *.notification.json

# *.notification.json

Name | Description
---- | -----------
`id` | `string`<br>
`notificationStreams` | [NotificationStreamConfig](#notificationstreamconfig)`[]`<br>
`include` | [ConfigInclude](#configinclude)`[]`<br>

## NotificationStreamConfig

Name | Description
---- | -----------
`streams` | `string[]`<br>
`enabledStreamTags` | `string[]`<br>
`jobNotifications` | [JobNotificationConfig](#jobnotificationconfig)`[]`<br>

## JobNotificationConfig

Name | Description
---- | -----------
`enabled` | `boolean`<br>
`template` | `string`<br>
`namePattern` | `string`<br>
`notificationFormats` | [NotificationFormatConfig](#notificationformatconfig)`[]`<br>
`channels` | `string[]`<br>

## NotificationFormatConfig

Name | Description
---- | -----------
`group` | `string`<br>
`stepPattern` | `string`<br>
`alternativeNamePattern` | `string`<br>

## ConfigInclude

Name | Description
---- | -----------
`path` | `string`<br>
