// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Horde.Tools;

namespace UnrealToolbox
{
	/// <summary>The narrow installation identity that a user confirms before removal.</summary>
	public sealed record ToolRemovalSnapshot(
		ToolId ToolId, ToolDeploymentId DeploymentId, string Version, string? Directory, string? ManagedToolsRoot,
		ToolSourceInfo? Source, bool IsManifestMsi, string? LegacyMsiProductId, string? ProductCode,
		string? UpgradeCode, int? InstallContext, string? UserSid, string? PackageSha256, string? UninstallCommandKey, bool RequiresElevation);
}
