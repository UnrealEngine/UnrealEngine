// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealToolbox
{
	/// <summary>
	/// Tool Extension provider.
	/// </summary>
	interface IToolExtensionProvider
	{
		/// <summary>
		/// Whether this provider can install the extension.
		/// </summary>
		bool CanInstall(ToolExtensionInfo extension);

		/// <summary>
		/// Whether this provider can uninstall the extension.
		/// </summary>
		bool CanUninstall(ToolExtensionInfo extension);

		/// <summary>
		/// Gets the current state of this extension.
		/// </summary>
		Task<ToolExtensionState> GetStateAsync(ToolExtensionInfo extension, CancellationToken cancellationToken);

		/// <summary>
		/// Invalidates cached state query results.
		/// </summary>
		void InvalidateStateCache();

		/// <summary>Starts explicit source sign-in without installing an extension.</summary>
		Task<ToolExtensionInstallResult> SignInAsync(ToolExtensionInfo extension, CancellationToken cancellationToken)
			=> Task.FromResult(new ToolExtensionInstallResult(false, "No sign-in provider available.") { ErrorKind = ToolboxTelemetryErrorKind.InvalidConfiguration });

		/// <summary>
		/// Installs the extension.
		/// </summary>
		Task<ToolExtensionInstallResult> InstallAsync(ToolExtensionInfo extension, CancellationToken cancellationToken);

		/// <summary>
		/// Updates the extension, using installation when no separate update operation is available.
		/// </summary>
		Task<ToolExtensionInstallResult> UpdateAsync(ToolExtensionInfo extension, CancellationToken cancellationToken)
			=> InstallAsync(extension, cancellationToken);

		/// <summary>
		/// Uninstalls the extension.
		/// </summary>
		Task<ToolExtensionInstallResult> UninstallAsync(ToolExtensionInfo extension, CancellationToken cancellationToken);
	}
}
