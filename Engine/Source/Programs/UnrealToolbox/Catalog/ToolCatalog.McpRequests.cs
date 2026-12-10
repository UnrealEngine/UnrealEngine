// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Horde.Tools;

namespace UnrealToolbox
{
	partial class ToolCatalog
	{
		// The message is shown to users and MCP clients unchanged, so it describes what Toolbox needs rather than who asked.
		internal sealed class McpInstallerRefusedException : Exception
		{
			internal const string RefusalMessage = "This needs a Windows installer or administrator approval, so it must be done in Unreal Toolbox.";

			public McpInstallerRefusedException()
				: base(RefusalMessage)
			{
			}
		}

		// Policy refusals are expected outcomes, not faults. They are logged as warnings rather than errors and telemetry counts them apart.
		// Only a missing MSI hash reaches Sentry, at most once per tool and session (see CaptureOperationFailure).
		internal static bool IsExpectedRefusal(Exception exception)
			=> exception is McpInstallerRefusedException or MsiPackageHashUnavailableException or MsiexecCommandException;

		// Known without a download: removing or replacing the current deployment, or resuming its interrupted MSI operation,
		// runs a Windows installer or an elevated process. UGS runs install and uninstall actions that the tool defines and Toolbox cannot inspect.
		// An MCP request already refused for the latest or current deployment counts too.
		static bool RunsWindowsInstallerOrElevates(ItemState state, bool isWindows)
			=> state.MarketplaceSource?.Kind == ToolSourceKind.UnrealGameSync
				|| state.IsManifestMsi || state.CurrentMsiProductCode != null || state.MsiLifecycleIntent != null
				|| (isWindows && !String.IsNullOrEmpty(state.MsiProductId))
				|| state.CurrentMsiRequiresElevation || state.Current?.Config.RequiresElevation == true
				|| (state.Current != null && LifecycleCommandsStartMsiexec(state.Current.Config))
				|| (state.McpRefusedDeploymentId is { } refused && (refused == state.LatestMarketplace?.Id || refused == state.Current?.Id));

		// Decided once the new manifest is extracted and before anything starts, including removal of the current version.
		static bool InstallRunsWindowsInstallerOrElevates(ToolConfig toolConfig, ItemState state, bool isWindows)
			=> toolConfig.Installer != null || toolConfig.RequiresElevation || LifecycleCommandsStartMsiexec(toolConfig) || RunsWindowsInstallerOrElevates(state, isWindows);

		// Any msiexec form counts for MCP, product-code removal included. Only msiexec started directly by Toolbox is recognized.
		static bool LifecycleCommandsStartMsiexec(ToolConfig toolConfig)
			=> new[] { toolConfig.InstallCommand, toolConfig.UpdateCommand, toolConfig.UninstallCommand, toolConfig.PostInstallCommand }
				.Any(command => ToolCommand.IsWindowsInstallerExecutable(command?.FileName));

		// The places that start msiexec or an elevated process check this too, so a new path cannot skip the earlier decision.
		static void ThrowIfRequestedByMcp(ToolOperationContext? operationContext)
		{
			if (operationContext?.RequestedByMcp == true)
			{
				throw new McpInstallerRefusedException();
			}
		}

		// Kept in memory only, per item and deployment. An MCP refusal lets an agent be told up front instead of downloading the same deployment again.
		// Any other refusal applies to every origin, so automatic updates skip that deployment instead of retrying it on every refresh.
		// A new release has a new deployment ID and is tried again. A restart forgets both.
		void RememberRefusal(Item item, ToolDeploymentId deploymentId, Exception exception)
			=> UpdateStateAndNotify(item, state => exception is McpInstallerRefusedException
				? state with { McpRefusedDeploymentId = deploymentId }
				: state with { RefusedDeploymentId = deploymentId });
	}
}
