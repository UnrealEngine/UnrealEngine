// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Diagnostics.CodeAnalysis;
using System.Linq;
using System.Security.Claims;
using System.Text.Json.Serialization;
using EpicGames.Core;
using EpicGames.Horde.Acls;
using HordeServer.Accounts;
using HordeServer.Acls;
using HordeServer.Configuration;
using HordeServer.Dashboard;
using HordeServer.Plugins;
using HordeServer.Server.Notices;
using HordeServer.ServiceAccounts;
using HordeServer.Utilities;

namespace HordeServer.Server
{
	using JsonObject = System.Text.Json.Nodes.JsonObject;

	/// <summary>
	/// Global configuration
	/// </summary>
	[JsonSchema("https://unrealengine.com/horde/global")]
	[JsonSchemaCatalog("Horde Globals", "Horde global configuration file", new[] { "globals.json", "*.global.json" })]
	[ConfigDoc("Globals.json", "[Horde](../../../README.md) > [Configuration](../../Config.md)", "Config/Schema/Globals.md")]
	[ConfigIncludeRoot]
	[ConfigMacroScope]
	public class GlobalConfig
	{
		/// <summary>
		/// Global server settings object
		/// </summary>
		[JsonIgnore]
		public ServerSettings ServerSettings { get; private set; } = null!;

		/// <summary>
		/// Unique identifier for this config revision. Useful to detect changes.
		/// </summary>
		[JsonIgnore]
		public string Revision { get; set; } = String.Empty;

		/// <summary>
		/// Version number for the server. Values are indicated by the <see cref="ConfigVersion"/>.
		/// </summary>
		public int Version { get; set; }

		/// <summary>
		/// Version number for the server, as an enum.
		/// </summary>
		[JsonIgnore]
		public ConfigVersion VersionEnum => (ConfigVersion)Version;

		/// <summary>
		/// Other paths to include
		/// </summary>
		public List<ConfigInclude> Include { get; set; } = new List<ConfigInclude>();

		/// <summary>
		/// Macros within the global scope
		/// </summary>
		public List<ConfigMacro> Macros { get; set; } = new List<ConfigMacro>();

		/// <summary>
		/// Settings for the dashboard
		/// </summary>
		public DashboardConfig Dashboard { get; set; } = new DashboardConfig();

		/// <summary>
		/// List of scheduled downtime
		/// </summary>
		public List<ScheduledDowntime> Downtime { get; set; } = new List<ScheduledDowntime>();

		/// <summary>
		/// Plugin config objects
		/// </summary>
		public PluginConfigCollection Plugins { get; set; } = new PluginConfigCollection();

		/// <summary>
		/// General parameters for other tools. Can be queried through the api/v1/parameters endpoint.
		/// </summary>
		public JsonObject Parameters { get; set; } = new JsonObject();

		/// <summary>
		/// Access control list
		/// </summary>
		public AclConfig Acl { get; set; } = new AclConfig();

		/// <summary>
		/// Accessor for the ACL scope lookup
		/// </summary>
		[JsonIgnore]
		public IReadOnlyDictionary<AclScopeName, AclConfig> AclScopes => _aclLookup;

		private readonly Dictionary<AclScopeName, AclConfig> _aclLookup = new Dictionary<AclScopeName, AclConfig>();

		/// <inheritdoc cref="AclConfig.Authorize(AclAction, ClaimsPrincipal)"/>
		public bool Authorize(AclAction action, ClaimsPrincipal user)
			=> Acl.Authorize(action, user);

		/// <summary>
		/// Called after the config file has been read
		/// </summary>
		public void PostLoad(ServerSettings serverSettings, IReadOnlyList<ILoadedPlugin> loadedPlugins, IEnumerable<IDefaultAclModifier> defaultAclModifiers)
		{
			ServerSettings = serverSettings;
			AclAction[] aclActions = AclConfig.GetActions(
			[
				typeof(AccountAclAction),
				typeof(ServiceAccountAclAction),
				typeof(NoticeAclAction),
				typeof(ServerAclAction),
				typeof(AdminAclAction),
			]);

			AclConfig defaultAcl = CreateRootAcl(defaultAclModifiers);
			Acl.PostLoad(defaultAcl, defaultAcl.ScopeName, aclActions);

			// Ensure that all plugins have an entry in the global config so they can register their ACLs
			foreach (ILoadedPlugin loadedPlugin in loadedPlugins)
			{
				if (!Plugins.TryGetValue(loadedPlugin.Name, out _))
				{
					IPluginConfig pluginConfig = (IPluginConfig)Activator.CreateInstance(loadedPlugin.GlobalConfigType)!;
					Plugins.Add(loadedPlugin.Name, pluginConfig);
				}
			}

			PluginConfigOptions pluginConfigOptions = new PluginConfigOptions(VersionEnum, Plugins.Values, Acl);
			foreach (IPluginConfig pluginConfig in Plugins.Values)
			{
				pluginConfig.PostLoad(pluginConfigOptions);
			}

			foreach (ScheduledDowntime downtime in Downtime)
			{
				downtime.PostLoad();
			}

			_aclLookup.Clear();
			BuildAclScopeLookup(Acl, _aclLookup);
		}

		/// <summary>
		/// Creates the default root ACL
		/// </summary>
		static AclConfig CreateRootAcl(IEnumerable<IDefaultAclModifier> defaultAclModifiers)
		{
			DefaultAclBuilder defaultAclBuilder = new DefaultAclBuilder();
			defaultAclBuilder.AddDefaultReadAction(ServerAclAction.IssueBearerToken);

			foreach (IDefaultAclModifier defaultAclModifier in defaultAclModifiers)
			{
				defaultAclModifier.Apply(defaultAclBuilder);
			}

			AclConfig defaultAcl = defaultAclBuilder.Build();
			defaultAcl.PostLoad(null, AclScopeName.Root, []);

			return defaultAcl;
		}

		static void BuildAclScopeLookup(AclConfig acl, Dictionary<AclScopeName, AclConfig> aclLookup)
		{
			aclLookup.Add(acl.ScopeName, acl);
			if (acl.LegacyScopeNames != null)
			{
				foreach (AclScopeName legacyScopeName in acl.LegacyScopeNames)
				{
					aclLookup.Add(legacyScopeName, acl);
				}
			}
			if (acl.Children != null)
			{
				foreach (AclConfig childAcl in acl.Children)
				{
					BuildAclScopeLookup(childAcl, aclLookup);
				}
			}
		}

		/// <summary>
		/// Authorizes a user to perform a given action
		/// </summary>
		/// <param name="scopeName">Name of the scope to auth against</param>
		/// <param name="scopeConfig">Configuration for the scope</param>
		public bool TryGetAclScope(AclScopeName scopeName, [NotNullWhen(true)] out AclConfig? scopeConfig)
			=> _aclLookup.TryGetValue(scopeName, out scopeConfig);

		/// <summary>
		/// Authorizes a user to perform a given action
		/// </summary>
		/// <param name="scopeName">Name of the scope to auth against</param>
		/// <param name="action">The action being performed</param>
		/// <param name="user">The principal to validate</param>
		public bool Authorize(AclScopeName scopeName, AclAction action, ClaimsPrincipal user)
			=> _aclLookup.TryGetValue(scopeName, out AclConfig? scopeConfig) && scopeConfig.Authorize(action, user);

		IReadOnlyList<string>? _cachedGroupClaims;

		/// <summary>
		/// Gets all the valid <see cref="HordeClaimTypes.Group"/> claims referenced by ACL entries within the config object.
		/// </summary>
		public IReadOnlyList<string> GetValidAccountGroupClaims()
		{
			if (_cachedGroupClaims == null)
			{
				HashSet<string> groups = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
				FindGroupClaimsFromObject(Acl, groups);
				_cachedGroupClaims = groups.ToArray();
			}
			return _cachedGroupClaims;
		}

		static void FindGroupClaimsFromObject(AclConfig config, HashSet<string> groups)
		{
			if (config.Entries != null)
			{
				foreach (AclEntryConfig entry in config.Entries)
				{
					AclClaimConfig claim = entry.Claim;
					if (claim.Type.Equals(HordeClaimTypes.Group, StringComparison.OrdinalIgnoreCase))
					{
						groups.Add(claim.Value);
					}
				}
			}
			if (config.Children != null)
			{
				foreach (AclConfig childConfig in config.Children)
				{
					FindGroupClaimsFromObject(childConfig, groups);
				}
			}
		}
	}

	/// <summary>
	/// How frequently the maintence window repeats
	/// </summary>
	public enum ScheduledDowntimeFrequency
	{
		/// <summary>
		/// Once
		/// </summary>
		Once,

		/// <summary>
		/// Every day
		/// </summary>
		Daily,

		/// <summary>
		/// Every week
		/// </summary>
		Weekly,
	}

	/// <summary>
	/// Settings for the maintenance window
	/// <para>
	/// In the JSON configuration file:
	/// <list type="bullet">
	/// <item>
	/// <description>
	/// The values for <see cref="StartTime"/> and <see cref="FinishTime"/> is a date time string in the 
	/// <see href="https://learn.microsoft.com/en-us/dotnet/standard/base-types/standard-date-and-time-format-strings#Roundtrip">ISO 8601</see>
	/// format or abbreviated form. The supported abbreviated strings are the strings supported by the
	/// <see cref="DateTimeOffset.Parse(String)"/> method.
	/// </description>
	/// </item>
	/// <item>
	/// <description>
	/// <see cref="FinishTime"/> can be omitted for <see cref="Duration"/> to set when the maintenance window will be completed.
	/// </description>
	/// </item>
	/// <item>
	/// <description>
	/// The UTC offset component in <see cref="StartTime"/> and <see cref="FinishTime"/> strings can be omitted and <see cref="TimeZone"/> used instead.
	/// </description>
	/// </item>
	/// </list>
	/// </para>
	/// <example>
	/// The following example creates a weekly maintenance window using the ISO 8601 format on the 6th September at 3AM and 4 hours behind UTC,
	/// for 30 minutes and repeats every 7 days.
	/// <code>
	/// "downtime": [
	///     {
	///         "startTime": "2020-09-06T03:00:00-04:00",
	///         "finishTime": "2020-09-06T03:30:00-04:00",
	///         "frequency": "Weekly"
	///     }
	/// ]
	/// </code>
	/// </example>
	/// <example>
	/// The following example creates a weekly maintenance window using the abbreviated format 4 hours behind UTC, using
	/// <see cref="Duration"/> instead of <see cref="FinishTime"/>. The day of the week name is optional.
	/// <code>
	/// "downtime": [
	///     {
	///         "startTime": "Sun Sep 6, 2020, 3AM -4",
	///         "duration": "0:30",
	///         "frequency": "Weekly"
	///     }
	/// ]
	/// </code>
	/// </example>
	/// <example>
	/// The following example creates a weekly maintenance window using the abbreviated format and <see cref="TimeZone"/>. By using a timezone the
	/// explicit offset component can be omitted.
	/// <code>
	/// "downtime": [
	///     {
	///         "startTime": "Sun Sep 6, 2020, 3AM",
	///         "timeZone": "Eastern Standard Time",
	///         "duration": "0:30",
	///         "frequency": "Weekly"
	///     }
	/// ]
	/// </code>
	/// </example>
	/// </summary>
	public class ScheduledDowntime
	{
		/// <summary>
		/// Start time
		/// </summary>
		public DateTimeOffset StartTime { get; set; }

		/// <summary>
		/// Finish time
		/// </summary>
		public DateTimeOffset FinishTime { get; set; }

		/// <summary>
		/// Duration of the maintenance window. An alternative to <see cref="FinishTime"/>.
		/// <example>
		/// The following example creates non-recurring maintenance windows of 1 hour and 15 minutes
		/// The supported strings for the duration are the strings supported by the <see cref="TimeSpan.Parse(String)"/> method.
		/// <code>
		/// "downtime": [
		///     {
		///         "startTime": "Dec 10, 2024, 1AM",
		///         "duration": "1:15"
		///     }
		/// ]
		/// </code>
		/// </example>
		/// <remarks>
		/// If <see cref="FinishTime"/> is also set in the JSON configuration then the value of Duration will take precedence.
		/// </remarks>
		/// </summary>
		public TimeSpan? Duration { get; set; }

		/// <summary>
		/// The name of time zone to set the Coordinated Universal Time (UTC) offset for <see cref="StartTime"/> and <see cref="FinishTime"/>.
		/// When TimeZone is not null will replace the existing offsets in StartTime and FinishTime.
		/// <example>
		/// The following example creates a maintenance window on Sunday 6th September 2020 at 3AM, US and Canada Eastern Time.
		/// <code>
		/// "downtime": [
		///     {
		///         "startTime": "Sun Sep 6, 2020, 3AM",
		///         "timeZone": "Eastern Standard Time",
		///         "duration": "0:30"
		///     }
		/// ]
		/// </code>
		/// </example>
		/// <remarks>
		/// The supported TimeZone values are the supported values for <see cref="TimeZoneInfo.FindSystemTimeZoneById(String)"/>, which
		/// includes the canonical values of the operating system, which are returned by <see cref="TimeZoneInfo.GetSystemTimeZones()"/>
		/// and the aliases provided by .NET.
		/// The names of aliases can be checked using <see cref="TimeZoneInfo.TryConvertWindowsIdToIanaId(String, out String?)"/> and
		/// <see cref="TimeZoneInfo.TryConvertIanaIdToWindowsId(String, out String?)"/>.
		/// For example, for North Carolina the time zone can be either "Eastern Standard Time" or "America/New_York".
		/// </remarks>
		/// </summary>
		public string? TimeZone { get; set; }
		
		/// <summary>
		/// Frequency that the window repeats
		/// </summary>
		public ScheduledDowntimeFrequency Frequency { get; set; } = ScheduledDowntimeFrequency.Once;

		internal void PostLoad()
		{
			if (TimeZone != null)
			{
				TimeZoneInfo timeZoneInfo = TimeZoneInfo.FindSystemTimeZoneById(TimeZone);
				TimeSpan offset = timeZoneInfo.GetUtcOffset(StartTime);
				StartTime = new DateTimeOffset(StartTime.Year, StartTime.Month, StartTime.Day,
					StartTime.Hour, StartTime.Minute, StartTime.Second, offset);
				FinishTime = new DateTimeOffset(FinishTime.Year, FinishTime.Month, FinishTime.Day,
					FinishTime.Hour, FinishTime.Minute, FinishTime.Second, offset);
			}

			if (Duration != null)
			{
				FinishTime = StartTime + Duration.Value;
			}
			else
			{
				Duration = FinishTime - StartTime;
			}
		}

		/// <summary>
		/// Gets the next scheduled downtime
		/// </summary>
		/// <param name="now">The current time</param>
		/// <returns>Start and finish time</returns>
		public (DateTimeOffset StartTime, DateTimeOffset FinishTime) GetNext(DateTimeOffset now)
		{
			TimeSpan offset = TimeSpan.Zero;
			if (Frequency == ScheduledDowntimeFrequency.Daily)
			{
				double days = (now - StartTime).TotalDays;
				if (days >= 1.0)
				{
					days -= days % 1.0;
				}
				offset = TimeSpan.FromDays(days);
			}
			else if (Frequency == ScheduledDowntimeFrequency.Weekly)
			{
				double days = (now - StartTime).TotalDays;
				if (days >= 7.0)
				{
					days -= days % 7.0;
				}
				offset = TimeSpan.FromDays(days);
			}
			return (StartTime + offset, FinishTime + offset);
		}

		/// <summary>
		/// Determines if this schedule is active
		/// </summary>
		/// <param name="now">The current time</param>
		/// <returns>True if downtime is active</returns>
		public bool IsActive(DateTimeOffset now)
		{
			if (Frequency == ScheduledDowntimeFrequency.Once)
			{
				return now >= StartTime && now < FinishTime;
			}
			else if (Frequency == ScheduledDowntimeFrequency.Daily)
			{
				double days = (now - StartTime).TotalDays;
				if (days < 0.0)
				{
					return false;
				}
				else
				{
					return (days % 1.0) < (FinishTime - StartTime).TotalDays;
				}
			}
			else if (Frequency == ScheduledDowntimeFrequency.Weekly)
			{
				double days = (now - StartTime).TotalDays;
				if (days < 0.0)
				{
					return false;
				}
				else
				{
					return (days % 7.0) < (FinishTime - StartTime).TotalDays;
				}
			}
			else
			{
				return false;
			}
		}
	}
}

