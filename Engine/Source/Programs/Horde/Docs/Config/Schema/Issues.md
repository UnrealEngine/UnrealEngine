[Horde](../../../README.md) > [Configuration](../../Config.md) > *.issues.json

# *.issues.json

Stores configuration for build health issues

Name | Description
---- | -----------
`channelGroups` | [IssueChannelGroupConfig](#issuechannelgroupconfig)`[]`<br>Issue grouping channels

## IssueChannelGroupConfig

Configuration for grouping to apply based on logging channels

Name | Description
---- | -----------
`channels` | `string[]`<br>A list of channel logging boundaries to group issues on
