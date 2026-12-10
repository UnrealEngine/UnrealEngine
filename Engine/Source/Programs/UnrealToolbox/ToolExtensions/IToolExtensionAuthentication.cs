// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealToolbox
{
	/// <summary>Supplies source-scoped credentials for an explicit extension operation.</summary>
	interface IToolExtensionAuthentication
	{
		string DisplayName { get; }
		bool CanAuthenticate(ToolExtensionInfo extension);

		/// <summary>Returns null when sign-in is required. Only an explicit sign-in may be interactive.</summary>
		Task<ToolExtensionProcessOptions?> GetProcessOptionsAsync(ToolExtensionInfo extension, bool allowInteractive, CancellationToken cancellationToken);
	}
}
