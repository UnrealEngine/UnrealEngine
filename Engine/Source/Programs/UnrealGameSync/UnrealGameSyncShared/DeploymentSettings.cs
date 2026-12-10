// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma warning disable IDE0005
#pragma warning disable CA1802 // warning CA1802: Field 'EnableAlerts' is declared as 'readonly' but is initialized with a constant value. Mark this field as 'const' instead.

using System.Collections.Generic;
using System.Reflection;
using System.Text.Json;
using System.Text.Json.Serialization;
using EpicGames.Core;
using EpicGames.Horde.Tools;

namespace UnrealGameSync
{
	/// <summary>
	/// This class contains settings for a site-specific deployment of UGS, and is read from the Deployment.json file in the application directory.
	/// </summary>
	public partial class DeploymentSettings
	{
		/// <summary>
		/// Default update source for UGS
		/// </summary>
		public LauncherUpdateSource UpdateSource { get; set; }

		/// <summary>
		/// Url for the Horde server
		/// </summary>
		public string? HordeUrl { get; set; }

		/// <summary>
		/// Additional host names that badge links may open, besides the HordeUrl host which is always allowed.
		/// Entries are exact host names (eg. "metadata.example.com"), or "*.example.com" to also allow subdomains. Only http and https links are ever opened.
		/// </summary>
#pragma warning disable CA2227 // Collection properties should be read only
		public List<string> AllowedLinkHosts { get; set; } = new List<string>();
#pragma warning restore CA2227 // Collection properties should be read only

		/// <summary>
		/// Identifier for the tool to sync from UGS
		/// </summary>
		public ToolId HordeToolId { get; set; } = new ToolId("ugs-win");

		/// <summary>
		/// SQL connection string used to connect to the database for telemetry and review data.
		/// </summary>
		public string? ApiUrl { get; set; }

		/// <summary>
		/// Default Perforce server to connect to
		/// </summary>
		public string? DefaultPerforceServer { get; set; }

		/// <summary>
		/// Whether to log in to Perforce with 'p4 login -a' by default, producing tickets that are valid from any IP address. Users can override this in the application settings.
		/// </summary>
		public bool LoginAllHosts { get; set; } = false;

		/// <summary>
		/// Whether syncs ask the Perforce server to leave out the files that the sync filter would discard (a 'limit map'). Off unless a
		/// deployment turns it on; a user's own setting (<c>Perforce.LimitMap</c>) takes precedence. Servers that do not support it are detected and the sync continues without.
		/// </summary>
		public LimitMapMode LimitMap { get; set; } = LimitMapMode.Off;

		/// <summary>
		/// Servers to connect to for issue details by default
		/// </summary>
#pragma warning disable CA2227 // Collection properties should be read only
		public List<string> DefaultIssueApiUrls { get; set; } = new List<string>();
#pragma warning restore CA2227 // Collection properties should be read only

		/// <summary>
		/// The issue api to use for URL handler events
		/// </summary>
		public string? UrlHandleIssueApi { get; set; } = null;

		/// <summary>
		/// Specifies the depot path to sync down the stable version of UGS from, without a trailing slash (eg. //depot/UnrealGameSync/bin). This is a site-specific setting. 
		/// The UnrealGameSync executable should be located at Release/UnrealGameSync.exe under this path, with any dependent DLLs.
		/// </summary>
		public string? DefaultDepotPath { get; set; } = null;

		/// <summary>
		/// Depot path to sync additional tools from
		/// </summary>
		public string? ToolsDepotPath { get; set; } = null;

		/// <summary>
		/// Page that downloads the Unreal Toolbox installer, opened for a tool that is now installed from Toolbox when Toolbox is not installed
		/// </summary>
		public string? ToolboxInstallUrl { get; set; } = null;

		/// <summary>
		/// DSN for sending crash reports to Sentry.
		/// </summary>
		public string? SentryDsn { get; set; } = null;

		/// <summary>
		/// Whether to allow notifications about build failures
		/// </summary>
		public bool EnableAlerts { get; set; } = true;

		public bool AllowUEFNProjects { get; set; } = false;

		/// <summary>
		/// Whether to still show streams when you do not have permission to access their parent.
		/// This affects the select stream dialog.
		/// If enabled placeholder nodes will be shown in the tree for any streams you do not have permission to access, allowing the child streams to still be selected.
		/// </summary>
		public bool ShowStreamsWithRestrictedParents { get; set; } = false;

		/// <summary>
		/// Allows particular stream names to be excluded from the above ShowStreamsWithRestrictedParents behaviour and remain hidden.
		/// Matches against the start of the stream name the user has access to rather than the parent stream name.
		/// </summary>
#pragma warning disable CA2227 // Collection properties should be read only
		public List<string> StreamPrefixesToExcludeWhenParentRestricted { get; set; } = new List<string>();

		/// <summary>
		/// Commands that ugs://runcustomtool links may run without asking the user, keyed by tool name. Tool names and paths are not case sensitive. For example:
		///   { "My Tool": [ { "program": "Launch.bat", "arguments": "-Open [A-Za-z0-9_]+" } ] }
		/// "program" is relative to the tool's folder or absolute. "arguments" is a regular expression the whole argument string must match; leave it out to accept any arguments.
		/// Links to other programs inside a tool's folder ask the user first. Links to programs outside a tool's folder are refused unless they are listed here.
		/// </summary>
		public Dictionary<string, List<UriToolCommandRule>> UriToolCommands { get; set; } = new Dictionary<string, List<UriToolCommandRule>>();

		/// <summary>
		/// Glob patterns (Perforce/UGS FileFilter syntax relative to the stream root, eg. "/Sandbox/..." or ".../Plugins/...")
		/// of project directories to exclude when discovering candidate badge projects for .uprojectdirs workspaces. Prefix a
		/// pattern with '+' (or omit '-') to re-include a specific path under an excluded folder. Additional stream or project
		/// rules can also be specified in UnrealGameSync.ini via [Badges] +ExcludeProjects=... or per-section +BadgeExcludeProjects=...
		/// </summary>
		public List<string> BadgeExcludeProjects { get; set; } = new List<string>();
#pragma warning restore CA2227 // Collection properties should be read only

		static DeploymentSettings? s_instance;

		public static DeploymentSettings Instance
		{
			get
			{
				if (s_instance == null)
				{
					FileReference assemblyFile = new FileReference(Assembly.GetExecutingAssembly().Location);
					FileReference settingsFile = FileReference.Combine(assemblyFile.Directory, "Deployment.json");

					if (FileReference.Exists(settingsFile))
					{
						byte[] data = FileReference.ReadAllBytes(settingsFile);
						JsonSerializerOptions options = new JsonSerializerOptions { AllowTrailingCommas = true, PropertyNameCaseInsensitive = true, ReadCommentHandling = JsonCommentHandling.Skip };
						options.Converters.Add(new JsonStringEnumConverter());
						s_instance = JsonSerializer.Deserialize<DeploymentSettings>(data, options);
					}

					s_instance ??= new DeploymentSettings();
				}
				return s_instance;
			}
		}
	}
}
