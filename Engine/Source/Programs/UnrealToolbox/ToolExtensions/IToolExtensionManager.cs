// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealToolbox
{
	/// <summary>
	/// Coordinates Tool Extension providers.
	/// </summary>
	interface IToolExtensionManager
	{
		/// <summary>
		/// Whether this extension can be installed by a registered provider.
		/// </summary>
		bool CanInstall(ToolExtensionInfo extension);

		/// <summary>
		/// Whether this extension can be uninstalled by a registered provider.
		/// </summary>
		bool CanUninstall(ToolExtensionInfo extension);

		/// <summary>
		/// Whether setup can be started for this extension's host.
		/// </summary>
		bool CanInstallHost(ToolExtensionInfo extension);

		/// <summary>
		/// Gets user-facing host metadata, if known.
		/// </summary>
		ToolExtensionHostInfo? GetHostInfo(ToolExtensionInfo extension);

		/// <summary>
		/// Gets the current state of this extension.
		/// </summary>
		Task<ToolExtensionState> GetStateAsync(ToolExtensionInfo extension, CancellationToken cancellationToken);

		/// <summary>
		/// Invalidates cached extension state query results.
		/// </summary>
		void InvalidateStateCache();

		/// <summary>Signs in to this extension's source before resuming the selected action.</summary>
		Task<ToolExtensionInstallResult> SignInAsync(ToolExtensionInfo extension, CancellationToken cancellationToken)
			=> Task.FromResult(new ToolExtensionInstallResult(false, "No sign-in provider available.") { ErrorKind = ToolboxTelemetryErrorKind.InvalidConfiguration });

		/// <summary>
		/// Installs this extension through the matching provider.
		/// </summary>
		Task<ToolExtensionInstallResult> InstallAsync(ToolExtensionInfo extension, CancellationToken cancellationToken);

		/// <summary>
		/// Updates this extension through the matching provider.
		/// </summary>
		Task<ToolExtensionInstallResult> UpdateAsync(ToolExtensionInfo extension, CancellationToken cancellationToken)
			=> InstallAsync(extension, cancellationToken);

		/// <summary>
		/// Uninstalls this extension through the matching provider.
		/// </summary>
		Task<ToolExtensionInstallResult> UninstallAsync(ToolExtensionInfo extension, CancellationToken cancellationToken);

		/// <summary>
		/// Starts setup for this extension's host through the matching provider.
		/// </summary>
		Task<ToolExtensionInstallResult> InstallHostAsync(ToolExtensionInfo extension, CancellationToken cancellationToken);
	}
}
