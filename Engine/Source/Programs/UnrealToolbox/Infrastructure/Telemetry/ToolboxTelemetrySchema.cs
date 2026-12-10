// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealToolbox
{
	static class ToolboxTelemetrySchema
	{
		public const int SchemaVersion = 1;

		public static bool IsAiActionToolId(string toolId) => toolId is
			"external-claude-code" or "external-codex" or "external-opencode" or "external-copilot-cli"
			or "external-claude-desktop" or "external-chatgpt" or "external-chatgpt-classic" or "external-cursor" or "external-wispr-flow"
			or "external-antigravity" or "external-epic-ai-gateway";

		// Set on Toolbox.ToolUninstallCompleted when the user removed a tool without running its uninstall command, which the msiexec rule refused.
		public const string UninstallCommandSkippedProperty = "uninstallCommandSkipped";
	}

	static partial class ToolboxTelemetryEventNames
	{
		public const string AppProcessStarted = "Toolbox.AppProcessStarted";
		public const string AppStartupCompleted = "Toolbox.AppStartupCompleted";
		public const string AppClosed = "Toolbox.AppClosed";
		public const string CatalogRefreshCompleted = "Toolbox.CatalogRefreshCompleted";
		public const string WorkspaceCacheLoadCompleted = "Toolbox.WorkspaceCacheLoadCompleted";
		public const string WorkspaceDiscoveryCompleted = "Toolbox.WorkspaceDiscoveryCompleted";
		public const string WorkspaceProfilesGenerated = "Toolbox.WorkspaceProfilesGenerated";
		public const string ToolExtensionCatalogRefreshCompleted = "Toolbox.ToolExtensionCatalogRefreshCompleted";
		public const string ToolInstallCompleted = "Toolbox.ToolInstallCompleted";
		public const string ToolUpdateCompleted = "Toolbox.ToolUpdateCompleted";
		public const string ToolUninstallCompleted = "Toolbox.ToolUninstallCompleted";
		public const string ToolLaunchHandoffCompleted = "Toolbox.ToolLaunchHandoffCompleted";
		public const string ToolExtensionActionCompleted = "Toolbox.ToolExtensionActionCompleted";
		public const string SelfUpdateStageCompleted = "Toolbox.SelfUpdateStageCompleted";
		public const string DiagnosticsBundleCreated = "Toolbox.DiagnosticsBundleCreated";
		public const string AiToolActionCompleted = "Toolbox.AiToolActionCompleted";
	}

	enum ToolboxTelemetryAuthState
	{
		SignedIn,
		MissingToken,
		Expired,
		Unknown,
	}

	enum ToolboxTelemetryErrorKind
	{
		None,
		Network,
		Auth,
		Permission,
		ElevationRequired,
		MsiBusy,
		MsiFailed,
		ProcessFailed,
		InvalidManifest,
		UnsupportedPlatform,
		MissingFile,
		MissingHost,
		InvalidConfiguration,
		DependencyBlocked,
		Timeout,
		Cancelled,
		Unknown,
		Io,
		MsiHashMismatch,
		MsiHashUnavailable,
		DownloadHashMismatch,
		McpInstallerRefused,
	}

	enum ToolboxTelemetryFailureStage
	{
		Preparation,
		PayloadAcquisition,
		DeploymentApplication,
		StatePersistence,
		CleanupRequest,
	}

	enum ToolboxTelemetryInstallKind
	{
		Msi,
		Command,
		DownloadOnly,
		Local,
		Unknown,
	}

	enum ToolboxTelemetryLaunchKind
	{
		Command,
		Executable,
		Url,
		Manual,
	}

	enum ToolboxTelemetryExtensionKind
	{
		StatusProvider,
		UrlHandler,
		SettingsPage,
		ContextMenu,
		BackgroundService,
		Unknown,
	}

	enum ToolboxTelemetryExtensionHostKind
	{
		InProcess,
		OutOfProcess,
		External,
		Unknown,
	}

	enum ToolboxTelemetryExtensionAction
	{
		Refresh,
		HandleUrl,
		Unknown,
	}

	enum ToolboxTelemetryToolExtensionAction
	{
		InstallExtension,
		UpdateExtension,
		ReinstallExtension,
		InstallHost,
		UninstallExtension,
		Unknown,
	}

	enum ToolboxTelemetrySelfUpdateStage
	{
		Check,
		Download,
		Relaunch,
	}

	enum ToolboxTelemetrySourceKind
	{
		Horde,
		GitHub,
		UnrealGameSync,
		Roost,
		External,
		Local,
		Future,
		Unknown,
	}

	enum ToolboxTelemetryStartupCatalogState
	{
		Success,
		Failed,
		Skipped,
		Offline,
	}
}
