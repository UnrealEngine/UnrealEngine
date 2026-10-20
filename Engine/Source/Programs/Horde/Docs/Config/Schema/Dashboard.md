[Horde](../../../README.md) > [Configuration](../../Config.md) > *.dashboard.json

# *.dashboard.json

Configuration for dashboard features

Name | Description
---- | -----------
`showLandingPage` | `boolean`<br>Navigate to the landing page by default
`landingPageRoute` | `string`<br>Custom landing page route to direct users to
`showCI` | `boolean`<br>Enable CI functionality
`showAgents` | `boolean`<br>Whether to show functionality related to agents, pools, and utilization on the dashboard.
`showAgentRegistration` | `boolean`<br>Whether to show the agent registration page. When using registration tokens from elsewhere this is not needed.
`showPerforceServers` | `boolean`<br>Show the Perforce server option on the server menu
`showDeviceManager` | `boolean`<br>Show the device manager on the server menu
`showTests` | `boolean`<br>Show automated tests (legacy) on the server menu
`agentCategories` | [DashboardAgentCategoryConfig](#dashboardagentcategoryconfig)`[]`<br>Configuration for different agent pages
`poolCategories` | [DashboardPoolCategoryConfig](#dashboardpoolcategoryconfig)`[]`<br>Configuration for different pool pages
`include` | [ConfigInclude](#configinclude)`[]`<br>Includes for other configuration files
`macros` | [ConfigMacro](#configmacro)`[]`<br>Macros within this configuration
`holidays` | [DashboardHolidayConfig](#dashboardholidayconfig)`[]`<br>Holiday events that swap the dashboard logo and show a header image while active. Each event's window is either a one-off (yyyy-MM-dd dates) or yearly recurring (MM-dd dates); both ends are inclusive and the dashboard evaluates them against the viewer's local date. When windows overlap the first matching event wins; entries from included files come before those of the including file. Each event needs at least one image.

## DashboardAgentCategoryConfig

Configuration for a category of agents

Name | Description
---- | -----------
`name` | `string`<br>Name of the category
`condition` | `string`<br>Condition string to be evaluated for this page

## DashboardPoolCategoryConfig

Configuration for a category of pools

Name | Description
---- | -----------
`name` | `string`<br>Name of the category
`condition` | `string`<br>Condition string to be evaluated for this page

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

## DashboardHolidayConfig

Configuration for a holiday event shown on the dashboard

Name | Description
---- | -----------
`id` | `string`<br>Unique identifier for the event, used in image URLs and the ?holiday= preview override
`name` | `string`<br>Display name of the event
`start` | `string`<br>First day of the event, inclusive. Use yyyy-MM-dd for a one-off event or MM-dd for one that recurs every year (02-29 is allowed). Must be in the same form as . Compared with the viewer's local date by the dashboard.
`end` | `string`<br>Last day of the event, inclusive. Use yyyy-MM-dd for a one-off event, which must not end before it starts, or MM-dd for one that recurs every year, which may wrap past New Year (for example 12-20 to 01-02). Must be in the same form as .
`logo` | `string`<br>Logo shown in place of the default dashboard logo. An event needs at least one image.
`logoDarkTheme` | `string`<br>Logo shown instead of  when the dashboard uses the dark theme. Requires .
`headerImage` | `string`<br>Image shown in a header below the navigation bar. An event needs at least one image.
