// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealToolbox
{
	enum ToolExtensionStateKind
	{
		Invalid,
		ProviderUnavailable,
		ProviderMissing,
		NotInstalled,
		Installed,
		UpdateAvailable,
		ReinstallAvailable,
		Unknown,
	}

	record class ToolExtensionState(ToolExtensionStateKind Kind, string Message)
	{
		public static ToolExtensionState Invalid(string message)
			=> new ToolExtensionState(ToolExtensionStateKind.Invalid, message);

		public static ToolExtensionState ProviderUnavailable(string message)
			=> new ToolExtensionState(ToolExtensionStateKind.ProviderUnavailable, message);

		public static ToolExtensionState ProviderMissing(string message)
			=> new ToolExtensionState(ToolExtensionStateKind.ProviderMissing, message);

		public static ToolExtensionState NotInstalled { get; } = new ToolExtensionState(ToolExtensionStateKind.NotInstalled, "Not installed.");

		public static ToolExtensionState Installed { get; } = new ToolExtensionState(ToolExtensionStateKind.Installed, "Installed.");

		public static ToolExtensionState UpdateAvailable(string message)
			=> new ToolExtensionState(ToolExtensionStateKind.UpdateAvailable, message);

		public static ToolExtensionState ReinstallAvailable(string message)
			=> new ToolExtensionState(ToolExtensionStateKind.ReinstallAvailable, message);

		public static ToolExtensionState Unknown(string message)
			=> new ToolExtensionState(ToolExtensionStateKind.Unknown, message);
	}
}
