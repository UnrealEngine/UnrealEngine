// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
using HordeServer.Authentication;
using HordeServer.Configuration;
using HordeServer.Dashboard;
using HordeServer.Plugins;
using HordeServer.Server.Notices;
using HordeServer.ServiceAccounts;
using HordeServer.Utilities;
using Microsoft.Extensions.Logging;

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
		/// Time limits for requests and the database operations they issue
		/// </summary>
		public TimeoutsConfig Timeouts { get; set; } = new TimeoutsConfig();

		/// <summary>
		/// Plugin config objects
		/// </summary>
		public PluginConfigCollection Plugins { get; set; } = new PluginConfigCollection();

		/// <summary>
		/// General parameters for other tools. Can be queried through the api/v1/parameters endpoint.
		/// </summary>
		public JsonObject Parameters { get; set; } = new JsonObject();

		/// <summary>
		/// Whether to enable resolving secrets in config properties
		/// </summary>
		public bool ResolveSecrets { get; set; }

		/// <summary>
		/// Access control list
		/// </summary>
		public AclConfig Acl { get; set; } = new AclConfig();

		/// <summary>
		/// Roles granted to principals from external issuers (see the ExternalIssuers server setting). ACL entries match a
		/// role through the http://epicgames.com/ue/horde/external-role claim.
		/// </summary>
		public List<ExternalRoleConfig> ExternalRoles { get; set; } = new List<ExternalRoleConfig>();

		/// <summary>
		/// Service accounts from external issuers, each with the user who owns it. A job that an account starts without naming a
		/// user is recorded as started by its owner.
		/// </summary>
		public List<ExternalAccountConfig> ExternalAccounts { get; set; } = new List<ExternalAccountConfig>();

		/// <summary>
		/// Accessor for the ACL scope lookup
		/// </summary>
		[JsonIgnore]
		public IReadOnlyDictionary<AclScopeName, AclConfig> AclScopes => _aclLookup;

		private readonly Dictionary<AclScopeName, AclConfig> _aclLookup = new Dictionary<AclScopeName, AclConfig>();

		// Subjects are matched exactly, as the issuer wrote them
		private readonly Dictionary<string, List<ExternalRoleConfig>> _externalRolesBySubject = new Dictionary<string, List<ExternalRoleConfig>>(StringComparer.Ordinal);

		/// <summary>
		/// Gets the external roles held by an external subject
		/// </summary>
		/// <param name="externalSubject">External subject, in the form "{prefix}:{subject}"</param>
		public IReadOnlyList<ExternalRoleConfig> FindExternalRolesForSubject(string externalSubject)
			=> _externalRolesBySubject.TryGetValue(externalSubject, out List<ExternalRoleConfig>? roles) ? roles : [];

		private readonly Dictionary<string, string> _externalOwnerBySubject = new Dictionary<string, string>(StringComparer.Ordinal);

		/// <summary>
		/// Gets the login of the user who owns an external subject, if the config names one
		/// </summary>
		/// <param name="externalSubject">External subject, in the form "{prefix}:{subject}"</param>
		public string? FindExternalAccountOwner(string externalSubject)
			=> _externalOwnerBySubject.TryGetValue(externalSubject, out string? owner) ? owner : null;

		/// <inheritdoc cref="AclConfig.Authorize(AclAction, ClaimsPrincipal)"/>
		public bool Authorize(AclAction action, ClaimsPrincipal user)
			=> Acl.Authorize(action, user);

		/// <summary>
		/// Called after the config file has been read
		/// </summary>
		public void PostLoad(ServerSettings serverSettings, IReadOnlyList<ILoadedPlugin> loadedPlugins, IEnumerable<IDefaultAclModifier> defaultAclModifiers, ILogger? logger = null)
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

			IReadOnlyCollection<IPluginConfig> pluginConfigs;
			if (loadedPlugins.Count == 0)
			{
				pluginConfigs = Plugins.Values;
			}
			else
			{
				List<IPluginConfig> sortedPluginConfigs = [];
				HashSet<PluginName> seen = [];
				foreach (ILoadedPlugin loadedPlugin in PluginCollection.GetTopologicalSort(loadedPlugins))
				{
					sortedPluginConfigs.Add(Plugins[loadedPlugin.Name]);
					seen.Add(loadedPlugin.Name);
				}
				// Add configs that do not have a plugin
				foreach (KeyValuePair<PluginName, IPluginConfig> kvp in Plugins)
				{
					if (!seen.Contains(kvp.Key))
					{
						sortedPluginConfigs.Add(kvp.Value);
					}
				}
				pluginConfigs = sortedPluginConfigs;
			}

			PluginConfigOptions pluginConfigOptions = new PluginConfigOptions(VersionEnum, Plugins.Values, Acl, logger);
			foreach (IPluginConfig pluginConfig in pluginConfigs)
			{
				pluginConfig.PostLoad(pluginConfigOptions);
			}

			foreach (ScheduledDowntime downtime in Downtime)
			{
				downtime.PostLoad();
			}

			Dashboard.PostLoad();
			Timeouts.PostLoad();
			PostLoadExternalRoles(serverSettings, logger);
			PostLoadExternalAccounts(serverSettings, logger);

			_aclLookup.Clear();
			BuildAclScopeLookup(Acl, _aclLookup);
		}

		void PostLoadExternalRoles(ServerSettings serverSettings, ILogger? logger)
		{
			_externalRolesBySubject.Clear();

			if (serverSettings.ExternalIssuers.Count > 0 || ExternalRoles.Count > 0)
			{
				// Entries that match any external subject, or every principal, rather than one that is listed as a member. An external
				// subject that no role lists is still authenticated, and it carries these claims: its user and name claims are its
				// subject, which starts with the prefix of the issuer. An entry for a role id that no config defines grants nothing, and is
				// checked if a role of that id is added. The user id claim is assigned at first sign-in, so an entry for one cannot be
				// matched here.
				CheckNoReservedActions("External principals", claim => IsClaimOfType(claim, HordeClaimTypes.ExternalSubject) || IsClaimOfType(claim, HordeClaimTypes.ExternalOwner) || IsClaimOfType(claim, HordeClaimTypes.Version) || IsExternalSubjectIdentityClaim(claim, serverSettings));
			}

			HashSet<string> roleIds = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
			for (int idx = 0; idx < ExternalRoles.Count; idx++)
			{
				ExternalRoleConfig role = ExternalRoles[idx];
				if (String.IsNullOrWhiteSpace(role.Id))
				{
					throw new InvalidOperationException($"External role at index {idx} has no Id");
				}
				if (!roleIds.Add(role.Id))
				{
					throw new InvalidOperationException($"External role '{role.Id}' is defined more than once");
				}
				if (String.IsNullOrWhiteSpace(role.Owner))
				{
					throw new InvalidOperationException($"External role '{role.Id}' has no Owner");
				}

				// A list written as null in the config file replaces the empty default
				role.Claims ??= new List<AclClaimConfig>();
				role.Members ??= new List<string>();
				if (role.Claims.Any(x => x == null || String.IsNullOrEmpty(x.Type) || x.Value == null))
				{
					throw new InvalidOperationException($"External role '{role.Id}' has a claim with no type or no value");
				}
				if (role.Members.Any(x => String.IsNullOrWhiteSpace(x)))
				{
					throw new InvalidOperationException($"External role '{role.Id}' has an empty member");
				}

				foreach (AclClaimConfig claim in role.Claims)
				{
					if (IsReservedExternalRoleClaim(claim, serverSettings))
					{
						throw new InvalidOperationException($"External role '{role.Id}' cannot grant the claim {claim.Type}={claim.Value}");
					}
				}

				// The ACL has been loaded for every scope by now (plugins register their scopes in their PostLoad), so this
				// covers entries in projects and streams as well as the root.
				CheckNoReservedActions($"External role '{role.Id}'", claim => IsClaimOfType(claim, HordeClaimTypes.ExternalRole) && String.Equals(claim.Value, role.Id, StringComparison.Ordinal));
				foreach (AclClaimConfig conferred in role.Claims)
				{
					CheckNoReservedActions($"External role '{role.Id}', through the claim {conferred.Type}={conferred.Value},", claim => IsSameClaim(claim, conferred));
				}

				foreach (string member in role.Members)
				{
					// The identity claims every principal of this subject carries are matchable by ACL entries too
					CheckNoReservedActions($"External subject '{member}'", claim => (IsClaimOfType(claim, HordeClaimTypes.User) || IsClaimOfType(claim, HordeClaimTypes.ExternalSubject) || IsClaimOfType(claim, ClaimTypes.Name)) && String.Equals(claim.Value, member, StringComparison.Ordinal));

					if (!serverSettings.ExternalIssuers.Any(x => member.StartsWith(x.EffectiveSubjectPrefix + ":", StringComparison.Ordinal)))
					{
						// Not an error, so a mistake in a role cannot stop the whole config from loading. It would otherwise be silent.
						logger?.LogWarning("External role '{RoleId}' lists member '{Member}', which does not start with the subject prefix of any configured external issuer", role.Id, member);
					}

					if (!_externalRolesBySubject.TryGetValue(member, out List<ExternalRoleConfig>? memberRoles))
					{
						memberRoles = new List<ExternalRoleConfig>();
						_externalRolesBySubject.Add(member, memberRoles);
					}
					memberRoles.Add(role);
				}
			}
		}

		void PostLoadExternalAccounts(ServerSettings serverSettings, ILogger? logger)
		{
			_externalOwnerBySubject.Clear();

			// A list written as null in the config file replaces the empty default
			ExternalAccounts ??= new List<ExternalAccountConfig>();

			for (int idx = 0; idx < ExternalAccounts.Count; idx++)
			{
				ExternalAccountConfig? account = ExternalAccounts[idx];
				if (account == null || String.IsNullOrWhiteSpace(account.Subject))
				{
					throw new InvalidOperationException($"External account at index {idx} has no Subject");
				}
				if (String.IsNullOrWhiteSpace(account.Owner))
				{
					throw new InvalidOperationException($"External account '{account.Subject}' has no Owner");
				}
				if (!String.Equals(account.Subject, account.Subject.Trim(), StringComparison.Ordinal) || !String.Equals(account.Owner, account.Owner.Trim(), StringComparison.Ordinal))
				{
					// Subjects and logins are matched exactly, so a stray space would leave the account without its owner
					throw new InvalidOperationException($"External account '{account.Subject}' has a Subject or an Owner that starts or ends with a space");
				}
				if (account.Owner.Contains(':', StringComparison.Ordinal))
				{
					// Logins of this form are the subjects of external issuers. An account is owned by a person.
					throw new InvalidOperationException($"External account '{account.Subject}' has the owner '{account.Owner}', which is not the login of a person");
				}
				if (!_externalOwnerBySubject.TryAdd(account.Subject, account.Owner))
				{
					throw new InvalidOperationException($"External account '{account.Subject}' is defined more than once");
				}

				if (!serverSettings.ExternalIssuers.Any(x => account.Subject.StartsWith(x.EffectiveSubjectPrefix + ":", StringComparison.Ordinal)))
				{
					// Not an error, for the same reason as a role member with an unknown prefix
					logger?.LogWarning("External account '{Subject}' does not start with the subject prefix of any configured external issuer", account.Subject);
				}
			}

			// An account that holds a role and has no owner starts jobs as itself. Say so, since nothing else would.
			foreach (string member in _externalRolesBySubject.Keys)
			{
				if (!_externalOwnerBySubject.ContainsKey(member))
				{
					logger?.LogWarning("External subject '{Member}' holds a role and has no owner in externalAccounts. Jobs it starts are recorded as started by the account itself.", member);
				}
			}
		}

		// External roles may not make anyone an administrator, or impersonate another identity. Claim types are compared
		// case-insensitively, matching ClaimsIdentity.HasClaim.
		static bool IsReservedExternalRoleClaim(AclClaimConfig claim, ServerSettings serverSettings)
		{
			if (IsClaim(claim, HordeClaims.AdminClaim.Type, HordeClaims.AdminClaim.Value))
			{
				return true;
			}
			if (!String.IsNullOrEmpty(serverSettings.AdminClaimType) && IsClaim(claim, serverSettings.AdminClaimType, serverSettings.AdminClaimValue))
			{
				return true;
			}

			// Horde reads most of its own claim types directly, outside the ACL (agent and session identity, leases, storage
			// namespaces, the account id, the user that external issues are filed as), so a role may confer only the few that ACL entries
			// match. Anything else that is Horde's is refused, including claim types added later. Claim types that Horde does not define
			// are the config's own, but code can read some of them directly too, such as a role name that a service checks.
			string[] allowedHordeClaimTypes = [HordeClaimTypes.Role, HordeClaimTypes.Group, HordeClaimTypes.PerforceUser, HordeClaimTypes.ServiceAccount];
			return HordeClaimTypes.IsHordeClaimType(claim.Type) && !allowedHordeClaimTypes.Contains(claim.Type, StringComparer.OrdinalIgnoreCase);
		}

		// An ACL claim that names a subject of a configured issuer, through the user, name or external-subject claim that every principal
		// of that subject carries
		static bool IsExternalSubjectIdentityClaim(AclClaimConfig claim, ServerSettings serverSettings)
		{
			if (!IsClaimOfType(claim, HordeClaimTypes.User) && !IsClaimOfType(claim, HordeClaimTypes.ExternalSubject) && !IsClaimOfType(claim, ClaimTypes.Name))
			{
				return false;
			}
			return claim.Value != null && serverSettings.ExternalIssuers.Any(x => claim.Value.StartsWith(x.EffectiveSubjectPrefix + ":", StringComparison.Ordinal));
		}

		static bool IsClaim(AclClaimConfig claim, string type, string? value)
			=> String.Equals(claim.Type, type, StringComparison.OrdinalIgnoreCase) && String.Equals(claim.Value, value, StringComparison.Ordinal);

		static bool IsClaimOfType(AclClaimConfig claim, string type)
			=> String.Equals(claim.Type, type, StringComparison.OrdinalIgnoreCase);

		static bool IsSameClaim(AclClaimConfig claim, AclClaimConfig other)
			=> IsClaim(claim, other.Type, other.Value);

		// An external principal must not be granted any reserved action, in any scope. Horde ACLs have no deny entries, so the
		// only place to enforce this is when the config is loaded.
		void CheckNoReservedActions(string who, Predicate<AclClaimConfig> matchesClaim)
		{
			// The built-in roles of the default ACL (agent registration, configure-projects and so on) are the parent of the root scope,
			// and a claim that matches one of them grants its actions in every scope, so they are checked as well
			List<AclConfig> roots = [Acl];
			if (Acl.Parent != null)
			{
				roots.Add(Acl.Parent);
			}

			foreach (AclConfig root in roots)
			{
				foreach ((AclScopeName scope, HashSet<AclAction> actions) in root.FindEntitlements(matchesClaim))
				{
					foreach (AclAction reserved in ExternalRoleConfig.ReservedActions)
					{
						if (actions.Contains(reserved))
						{
							throw new InvalidOperationException($"{who} would be granted the reserved action {reserved.Name} in scope {scope}. External principals cannot hold actions that mint credentials or change configuration.");
						}
					}
				}
			}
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
	/// How frequently the maintenance window repeats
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
		/// Duration of the maintenance window. An alternative to FinishTime.
		/// </summary>
		public TimeSpan? Duration { get; set; }

		/// <summary>
		/// The name of time zone to set the Coordinated Universal Time (UTC) offset for StartTime and FinishTime.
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
		/// Gets the next scheduled downtime or the current one if it is active
		/// </summary>
		/// <param name="now">The current time</param>
		/// <returns>Start and finish time</returns>
		public (DateTimeOffset StartTime, DateTimeOffset FinishTime) GetNext(DateTimeOffset now)
		{
			TimeSpan offset = TimeSpan.Zero;
			if (Frequency is ScheduledDowntimeFrequency.Daily or ScheduledDowntimeFrequency.Weekly)
			{
				double days = (now - StartTime).TotalDays;
				if (IsActive(now))
				{
					// Clamp active schedule to "now"
					offset = TimeSpan.FromDays(Math.Floor(days));
				}
				else
				{
					// Round up to the next schedule window after "now"
					if (days > 0.0)
					{
						if (Frequency == ScheduledDowntimeFrequency.Daily)
						{
							offset = TimeSpan.FromDays(Math.Ceiling(days));
						}
						else if (Frequency == ScheduledDowntimeFrequency.Weekly)
						{
							offset = TimeSpan.FromDays(Math.Ceiling(days / 7.0) * 7.0);
						}
					}
				}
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

