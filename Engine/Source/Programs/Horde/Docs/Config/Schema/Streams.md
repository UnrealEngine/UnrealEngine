[Horde](../../../README.md) > [Configuration](../../Config.md) > *.stream.json

# *.stream.json

Name | Description
---- | -----------
`id` | `string`<br>
`vCS` | `string`<br>
`repositoryName` | `string`<br>
`defaultBranchName` | `string`<br>
`path` | `string`<br>
`include` | [ConfigInclude](#configinclude)`[]`<br>
`macros` | [ConfigMacro](#configmacro)`[]`<br>
`name` | `string`<br>
`enginePath` | `string`<br>
`ignorePatternFiles` | `string[]`<br>
`clusterName` | `string`<br>
`order` | `integer`<br>
`initialAgentType` | `string`<br>
`notificationChannel` | `string`<br>
`notificationChannelFilter` | `string`<br>
`triageChannel` | `string`<br>
`jobOptions` | [JobOptions](#joboptions)<br>
`retentionOptions` | [RetentionOptions](#retentionoptions)<br>
`telemetryStoreId` | `string`<br>
`autoSdkView` | `string[]`<br>
`defaultPreflightTemplate` | `string`<br>
`defaultPreflight` | [DefaultPreflightConfig](#defaultpreflightconfig)<br>
`commitTags` | [CommitTagConfig](#committagconfig)`[]`<br>
`tabs` | [TabConfig](#tabconfig)`[]`<br>
`environment` | `string` `->` `string`<br>
`agentTypes` | `string` `->` [AgentConfig](#agentconfig)<br>
`workspaceTypes` | `string` `->` [WorkspaceConfig](#workspaceconfig)<br>
`templates` | [TemplateRefConfig](#templaterefconfig)`[]`<br>
`aliases` | [StreamAliasConfig](#streamaliasconfig)`[]`<br>
`acl` | [AclConfig](#aclconfig)<br>
`pausedUntil` | `string`<br>
`pauseComment` | `string`<br>
`replicators` | [ReplicatorConfig](#replicatorconfig)`[]`<br>
`workflows` | [WorkflowConfig](#workflowconfig)`[]`<br>
`tokens` | [TokenConfig](#tokenconfig)`[]`<br>
`artifactTypes` | [ArtifactTypeConfig](#artifacttypeconfig)`[]`<br>
`streamTags` | [StreamTag](#streamtag)`[]`<br>

## ConfigInclude

Name | Description
---- | -----------
`path` | `string`<br>

## ConfigMacro

Name | Description
---- | -----------
`name` | `string`<br>
`value` | `string`<br>

## JobOptions

Options for executing a job

Name | Description
---- | -----------
`executor` | `string`<br>Name of the executor to use
`useWine` | `boolean`<br>Whether to execute using Wine emulation on Linux
`runInSeparateProcess` | `boolean`<br>Executes the job lease in a separate process
`workspaceMaterializer` | `string`<br>What workspace materializer to use in WorkspaceExecutor. Will override any value from workspace config.
`container` | [JobContainerOptions](#jobcontaineroptions)<br>Options for executing a job inside a container
`expireAfterDays` | `integer`<br>Number of days after which to expire jobs
`driver` | `string`<br>Name of the driver to use

## JobContainerOptions

Options for executing a job inside a container

Name | Description
---- | -----------
`enabled` | `boolean`<br>Whether to execute job inside a container
`imageUrl` | `string`<br>Image URL to container, such as "quay.io/podman/hello"
`containerEngineExecutable` | `string`<br>Container engine executable (docker or with full path like /usr/bin/podman)
`extraArguments` | `string`<br>Additional arguments to pass to container engine

## RetentionOptions

Name | Description
---- | -----------
`enableJobExpiration` | `boolean`<br>
`enableArtifactExpiration` | `boolean`<br>
`maxJobDeletionsPerTick` | `integer`<br>

## DefaultPreflightConfig

Name | Description
---- | -----------
`templateId` | `string`<br>
`change` | [ChangeQueryConfig](#changequeryconfig)<br>

## ChangeQueryConfig

Name | Description
---- | -----------
`name` | `string`<br>
`condition` | `string`<br>
`templateId` | `string`<br>
`target` | `string`<br>
`outcomes` | [JobStepOutcome](#jobstepoutcome-enum)`[]`<br>
`commitTag` | `string`<br>

## JobStepOutcome (Enum)

Outcome for a jobstep

Name | Description
---- | -----------
`Unspecified` | Outcome is not known
`Failure` | Step failed
`Warnings` | Step completed with warnings
`Success` | Step succeeded

## CommitTagConfig

Name | Description
---- | -----------
`name` | `string`<br>
`base` | `string`<br>
`filter` | `string[]`<br>

## TabConfig

Name | Description
---- | -----------
`title` | `string`<br>
`type` | `string`<br>
`style` | [TabStyle](#tabstyle-enum)<br>
`showNames` | `boolean`<br>
`showPreflights` | `boolean`<br>
`jobNames` | `string[]`<br>
`templates` | `string[]`<br>
`columns` | [TabColumnConfig](#tabcolumnconfig)`[]`<br>

## TabStyle (Enum)

Style for rendering a tab

Name | Description
---- | -----------
`Normal` | Regular job list
`Compact` | Omit job names, show condensed view

## TabColumnConfig

Name | Description
---- | -----------
`type` | [TabColumnType](#tabcolumntype-enum)<br>
`heading` | `string`<br>
`category` | `string`<br>
`parameter` | `string`<br>
`relativeWidth` | `integer`<br>

## TabColumnType (Enum)

Type of a column in a jobs tab

Name | Description
---- | -----------
`Labels` | Contains labels
`Parameter` | Contains parameters

## AgentConfig

Name | Description
---- | -----------
`base` | `string`<br>
`pool` | `string`<br>
`workspace` | `string`<br>
`tempStorageDir` | `string`<br>
`environment` | `string` `->` `string`<br>
`tokens` | [TokenConfig](#tokenconfig)`[]`<br>

## TokenConfig

Name | Description
---- | -----------
`url` | `string`<br>
`clientId` | `string`<br>
`clientSecret` | `string`<br>
`envVar` | `string`<br>

## WorkspaceConfig

Name | Description
---- | -----------
`base` | `string`<br>
`cluster` | `string`<br>
`serverAndPort` | `string`<br>
`userName` | `string`<br>
`identifier` | `string`<br>
`stream` | `string`<br>
`view` | `string[]`<br>
`incremental` | `boolean`<br>
`useAutoSdk` | `boolean`<br>
`autoSdkView` | `string[]`<br>
`method` | `string`<br>
`minScratchSpace` | `integer`<br>
`conformDiskFreeSpace` | `integer`<br>

## TemplateRefConfig

Name | Description
---- | -----------
`id` | `string`<br>
`base` | `string`<br>
`showUgsBadges` | `boolean`<br>
`showUgsAlerts` | `boolean`<br>
`notificationChannel` | `string`<br>
`notificationChannelFilter` | `string`<br>
`triageChannel` | `string`<br>
`workflowId` | `string`<br>
`annotations` | `string` `->` `string`<br>
`schedule` | [ScheduleConfig](#scheduleconfig)<br>
`chainedJobs` | [ChainedJobTemplateConfig](#chainedjobtemplateconfig)`[]`<br>
`acl` | [AclConfig](#aclconfig)<br>
`name` | `string`<br>
`description` | `string`<br>
`priority` | [Priority](#priority-enum)<br>
`allowPreflights` | `boolean`<br>
`updateIssues` | `boolean`<br>
`promoteIssuesByDefault` | `boolean`<br>
`initialAgentType` | `string`<br>
`submitNewChange` | `string`<br>
`submitDescription` | `string`<br>
`defaultChange` | [ChangeQueryConfig](#changequeryconfig)`[]`<br>
`arguments` | `string[]`<br>
`parameters` | [TemplateTextParameterConfig](#templatetextparameterconfig)/[TemplateListParameterConfig](#templatelistparameterconfig)/[TemplateBoolParameterConfig](#templateboolparameterconfig)`[]`<br>
`jobOptions` | [JobOptions](#joboptions)<br>

## ScheduleConfig

Name | Description
---- | -----------
`enabled` | `boolean`<br>
`condition` | `string`<br>
`maxActive` | `integer`<br>
`maxChanges` | `integer`<br>
`requireSubmittedChange` | `boolean`<br>
`gate` | [ScheduleGateConfig](#schedulegateconfig)<br>
`commits` | `string[]`<br>
`claims` | [ScheduleClaimConfig](#scheduleclaimconfig)`[]`<br>
`filter` | [ChangeContentFlags](#changecontentflags-enum)`[]`<br>
`files` | `string[]`<br>
`templateParameters` | `string` `->` `string`<br>
`patterns` | [SchedulePatternConfig](#schedulepatternconfig)`[]`<br>

## ScheduleGateConfig

Name | Description
---- | -----------
`templateId` | `string`<br>
`target` | `string`<br>

## ScheduleClaimConfig

Name | Description
---- | -----------
`type` | `string`<br>
`value` | `string`<br>

## ChangeContentFlags (Enum)

Name | Description
---- | -----------
`ContainsCode` | 
`ContainsContent` | 

## SchedulePatternConfig

Name | Description
---- | -----------
`daysOfWeek` | [DayOfWeek](#dayofweek-enum)`[]`<br>
`minTime` | `string`<br>
`maxTime` | `string`<br>
`interval` | `string`<br>

## DayOfWeek (Enum)

Name | Description
---- | -----------
`Sunday` | 
`Monday` | 
`Tuesday` | 
`Wednesday` | 
`Thursday` | 
`Friday` | 
`Saturday` | 

## ChainedJobTemplateConfig

Name | Description
---- | -----------
`trigger` | `string`<br>
`templateId` | `string`<br>
`useDefaultChangeForTemplate` | `boolean`<br>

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

## Priority (Enum)

Priority of a job or step

Name | Description
---- | -----------
`Unspecified` | Not specified
`Lowest` | Lowest priority
`BelowNormal` | Below normal priority
`Normal` | Normal priority
`AboveNormal` | Above normal priority
`High` | High priority
`Highest` | Highest priority

## TemplateTextParameterConfig

Name | Description
---- | -----------
`type` | Text<br>Type discriminator
`id` | `string`<br>
`label` | `string`<br>
`argument` | `string`<br>
`default` | `string`<br>
`scheduleOverride` | `string`<br>
`hint` | `string`<br>
`validation` | `string`<br>
`validationError` | `string`<br>
`toolTip` | `string`<br>

## TemplateListParameterConfig

Name | Description
---- | -----------
`type` | List<br>Type discriminator
`label` | `string`<br>
`style` | [TemplateListParameterStyle](#templatelistparameterstyle-enum)<br>
`items` | [TemplateListParameterItemConfig](#templatelistparameteritemconfig)`[]`<br>
`toolTip` | `string`<br>

## TemplateListParameterStyle (Enum)

Style of list parameter

Name | Description
---- | -----------
`List` | Regular drop-down list. One item is always selected.
`MultiList` | Drop-down list with checkboxes
`TagPicker` | Tag picker from list of options

## TemplateListParameterItemConfig

Name | Description
---- | -----------
`id` | `string`<br>
`group` | `string`<br>
`text` | `string`<br>
`argumentIfEnabled` | `string`<br>
`argumentsIfEnabled` | `string[]`<br>
`argumentIfDisabled` | `string`<br>
`argumentsIfDisabled` | `string[]`<br>
`default` | `boolean`<br>
`scheduleOverride` | `boolean`<br>

## TemplateBoolParameterConfig

Name | Description
---- | -----------
`type` | Bool<br>Type discriminator
`id` | `string`<br>
`label` | `string`<br>
`argumentIfEnabled` | `string`<br>
`argumentsIfEnabled` | `string[]`<br>
`argumentIfDisabled` | `string`<br>
`argumentsIfDisabled` | `string[]`<br>
`default` | `boolean`<br>
`scheduleOverride` | `boolean`<br>
`toolTip` | `string`<br>

## StreamAliasConfig

Name | Description
---- | -----------
`name` | `string`<br>
`templates` | `string[]`<br>

## ReplicatorConfig

Name | Description
---- | -----------
`id` | `string`<br>
`enabled` | `boolean`<br>
`minChange` | `integer`<br>
`maxChange` | `integer`<br>
`includeContent` | `boolean`<br>
`namespaceId` | `string`<br>

## WorkflowConfig

Name | Description
---- | -----------
`id` | `string`<br>
`reportTimes` | `string[]`<br>
`summaryTab` | `string`<br>
`reportChannel` | `string`<br>
`reportWarnings` | `boolean`<br>
`groupIssuesByTemplate` | `boolean`<br>
`triageChannel` | `string`<br>
`triagePrefix` | `string`<br>
`triageSuffix` | `string`<br>
`triageInstructions` | `string`<br>
`triageAlias` | `string`<br>
`triageErrors` | `boolean`<br>
`triageWarnings` | `boolean`<br>
`triageTypeAliases` | `string` `->` `string`<br>
`escalateAlias` | `string`<br>
`escalateTimes` | `integer[]`<br>
`escalateRootCauseAnalysisTimes` | `integer[]`<br>
`autoRcaEnabled` | `boolean`<br>
`maxMentions` | `integer`<br>
`allowMentions` | `boolean`<br>
`inviteRestrictedUsers` | `boolean`<br>
`skipWhenEmpty` | `boolean`<br>
`showMergeWarnings` | `boolean`<br>
`annotations` | `string` `->` `string`<br>
`externalIssues` | [WorkflowExternalIssuesConfig](#workflowexternalissuesconfig)<br>
`issueHandlers` | `string[]`<br>

## WorkflowExternalIssuesConfig

Name | Description
---- | -----------
`projectKey` | `string`<br>
`defaultComponentId` | `string`<br>
`defaultIssueTypeId` | `string`<br>

## ArtifactTypeConfig

Name | Description
---- | -----------
`name` | `string`<br>
`type` | `string`<br>
`acl` | [AclConfig](#aclconfig)<br>
`keepCount` | `integer`<br>
`keepDays` | `integer`<br>
`namespaceId` | `string`<br>

## StreamTag

Name | Description
---- | -----------
`name` | `string`<br>
`enabled` | `boolean`<br>
