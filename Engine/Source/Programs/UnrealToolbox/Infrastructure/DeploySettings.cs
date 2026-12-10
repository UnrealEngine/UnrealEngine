// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Text.Json;

namespace UnrealToolbox
{
	class HordeDeploySettings
	{
		/// <summary>
		/// Horde server to use when the user has not configured one. The Windows installer records its server itself.
		/// </summary>
		public string DefaultServerUrl { get; set; } = String.Empty;
	}

	class HordeMarketplaceDeploySettings
	{
		public bool Enabled { get; set; } = false;
	}

	class GitHubMarketplaceDeploySettings
	{
		public bool Enabled { get; set; } = false;
		public string DefaultServerUrl { get; set; } = String.Empty;
	}

	class UnrealGameSyncMarketplaceDeploySettings
	{
		public bool Enabled { get; set; } = false;
	}

	class HordeAgentDeploySettings
	{
		public bool Enabled { get; set; } = false;
	}

	class HordeProxyDeploySettings
	{
		public bool Enabled { get; set; } = false;
	}

	class SelfUpdateDeploySettings
	{
		public bool Enabled { get; set; } = true;
		public string ToolId { get; set; } = "unreal-toolbox";

		/// <summary>
		/// Horde tool that Linux builds update from. <see cref="ToolId"/> names a Windows build, so Linux builds self-update only when this is set.
		/// </summary>
		public string LinuxToolId { get; set; } = String.Empty;

		/// <summary>
		/// Whether this platform has a build to update from. macOS has none yet.
		/// </summary>
		public bool IsSupported(bool isWindows, bool isLinux)
			=> isWindows || (isLinux && !String.IsNullOrWhiteSpace(LinuxToolId));

		public string GetToolId(bool isLinux)
			=> isLinux && !String.IsNullOrWhiteSpace(LinuxToolId) ? LinuxToolId : ToolId;
	}

	class PreReleaseDeploySettings
	{
		public string SourceNote { get; set; } = String.Empty;
		public string SupportUrl { get; set; } = String.Empty;
		public string ReleaseGuidance { get; set; } = String.Empty;
	}

	class TelemetryDeploySettings
	{
		public bool Enabled { get; set; } = false;
		public string Audience { get; set; } = String.Empty;
		public string EndpointUrl { get; set; } = String.Empty;
		public string BuildChannel { get; set; } = String.Empty;
		public bool DryRun { get; set; } = false;
		public int MaxQueueLength { get; set; } = ToolboxTelemetryBuffer.DefaultMaxQueueLength;
	}

	class SentryDeploySettings
	{
		public bool Enabled { get; set; } = false;
		public string Dsn { get; set; } = String.Empty;
		public bool SendDefaultPii { get; set; } = false;
		public bool DryRun { get; set; } = false;
		public bool LogsEnabled { get; set; } = false;
		public bool TracingEnabled { get; set; } = false;
		public double TracesSampleRate { get; set; } = 0.0;
	}

	class ToolExtensionsDeploySettings
	{
		public List<ToolExtensionHostDeploySettings> Hosts { get; set; } = new List<ToolExtensionHostDeploySettings>();
		public List<ToolExtensionSourceDeploySettings> Sources { get; set; } = new List<ToolExtensionSourceDeploySettings>();
	}

	class ToolUpdatesDeploySettings
	{
		public bool AutoUpdateEnabled { get; set; } = true;
		// Fixed host sources require explicit approval. Existing managed sources retain their default.
		public Dictionary<string, bool> AutoUpdateAllowed { get; set; } = new Dictionary<string, bool>(StringComparer.Ordinal);
	}

	class AiToolsDeploySettings
	{
		public bool PageEnabled { get; set; } = false;
	}

	class ToolExtensionSourceDeploySettings
	{
		public bool Enabled { get; set; } = true;
		public string Type { get; set; } = String.Empty;
		public string Name { get; set; } = String.Empty;
		public string? DisplayName { get; set; }
		public string Url { get; set; } = String.Empty;
		public string Host { get; set; } = String.Empty;
		public string Kind { get; set; } = String.Empty;
		public string Policy { get; set; } = "optional";
		public string Management { get; set; } = "install";
		public string? Profile { get; set; }
		public Dictionary<string, string> Parameters { get; set; } = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
	}

	class ToolExtensionHostDeploySettings
	{
		public string Host { get; set; } = String.Empty;
		public List<string>? Aliases { get; set; }
		public string? DisplayName { get; set; }
		public string? MissingStatusText { get; set; }
		public string? InstallActionText { get; set; }
		public string? SetupUrl { get; set; }
		public ToolExtensionHostIconDeploySettings? Icon { get; set; }
		public ToolExtensionHostAdapterDeploySettings? Adapter { get; set; }
	}

	class ToolExtensionHostIconDeploySettings
	{
		public string Type { get; set; } = String.Empty;
		public string? FileName { get; set; }
		public List<ToolExtensionCommandCandidateDeploySettings> Commands { get; set; } = new List<ToolExtensionCommandCandidateDeploySettings>();
	}

	class ToolExtensionHostAdapterDeploySettings
	{
		public string Type { get; set; } = String.Empty;
		public string? SkillAgent { get; set; }
		public string? WorkingDirectory { get; set; }
		public bool AcceptNewerVersions { get; set; } = false;
		public List<string> SupportedKinds { get; set; } = new List<string>();
		public List<ToolExtensionCommandCandidateDeploySettings> Commands { get; set; } = new List<ToolExtensionCommandCandidateDeploySettings>();
		public List<ToolExtensionInstallTargetDeploySettings> InstallTargets { get; set; } = new List<ToolExtensionInstallTargetDeploySettings>();
		public Dictionary<string, string> Parameters { get; set; } = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
		public List<string> AllowedParameters { get; set; } = new List<string>();
		public List<string> ProfileArguments { get; set; } = new List<string>();
		public ToolExtensionCommandDeploySettings? Query { get; set; }
		public List<ToolExtensionCommandDeploySettings> PreInstall { get; set; } = new List<ToolExtensionCommandDeploySettings>();
		public ToolExtensionCommandDeploySettings? Install { get; set; }
		public ToolExtensionCommandDeploySettings? Update { get; set; }
		public ToolExtensionCommandDeploySettings? Uninstall { get; set; }
	}

	class ToolExtensionCommandCandidateDeploySettings
	{
		public string FileName { get; set; } = String.Empty;
		public List<string> Arguments { get; set; } = new List<string>();
		public string? Platform { get; set; }
		public bool UseNativeBatchArgumentQuoting { get; set; } = false;
	}

	class ToolExtensionCommandDeploySettings
	{
		public string Name { get; set; } = String.Empty;
		public List<string> Arguments { get; set; } = new List<string>();
		public List<int> SuccessExitCodes { get; set; } = new List<int>();
		public string Parser { get; set; } = String.Empty;
		public string ArrayProperty { get; set; } = String.Empty;
		public string EmptyArrayFallbackProperty { get; set; } = String.Empty;
		public string IdTemplate { get; set; } = String.Empty;
		public List<string> AlternateIdTemplates { get; set; } = new List<string>();
		public string IdProperty { get; set; } = "id";
		public bool IdIncludesVersion { get; set; }
		public string VersionProperty { get; set; } = "version";
		public Dictionary<string, string> MatchProperties { get; set; } = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
		public ToolExtensionCommandDeploySettings? SkipIfQueryMatches { get; set; }
	}

	class ToolExtensionInstallTargetDeploySettings
	{
		public string Kind { get; set; } = String.Empty;
		public string Template { get; set; } = String.Empty;
	}

	partial class DeploySettings
	{
		// Parse descriptors individually so one invalid entry cannot reject the deployment settings.
		public JsonElement? ToolOwnedTools { get; set; }

		public HordeDeploySettings Horde { get; set; } = new HordeDeploySettings();
		public HordeAgentDeploySettings HordeAgent { get; set; } = new HordeAgentDeploySettings();
		public HordeProxyDeploySettings HordeProxy { get; set; } = new HordeProxyDeploySettings();
		public HordeMarketplaceDeploySettings HordeMarketplace { get; set; } = new HordeMarketplaceDeploySettings();
		public GitHubMarketplaceDeploySettings GitHubMarketplace { get; set; } = new GitHubMarketplaceDeploySettings();
		public UnrealGameSyncMarketplaceDeploySettings UnrealGameSyncMarketplace { get; set; } = new UnrealGameSyncMarketplaceDeploySettings();
		public SelfUpdateDeploySettings SelfUpdate { get; set; } = new SelfUpdateDeploySettings();
		public PreReleaseDeploySettings? PreRelease { get; set; } = new PreReleaseDeploySettings();
		public TelemetryDeploySettings Telemetry { get; set; } = new TelemetryDeploySettings();
		public SentryDeploySettings? Sentry { get; set; } = new SentryDeploySettings();
		public ToolExtensionsDeploySettings ToolExtensions { get; set; } = new ToolExtensionsDeploySettings();
		public ToolUpdatesDeploySettings ToolUpdates { get; set; } = new ToolUpdatesDeploySettings();
		public AiToolsDeploySettings AiTools { get; set; } = new AiToolsDeploySettings();
	}
}
