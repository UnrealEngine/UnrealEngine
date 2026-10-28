// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Horde.Tools;

namespace UnrealToolbox
{
	/// <summary>The narrow installation identity that a user confirms before removal.</summary>
	public sealed record ToolRemovalSnapshot(
		ToolId ToolId, ToolDeploymentId DeploymentId, string Version, string? Directory, string? ManagedToolsRoot,
		ToolSourceInfo? Source, bool IsManifestMsi, string? LegacyMsiProductId, string? ProductCode,
		string? UpgradeCode, int? InstallContext, string? UserSid, string? PackageSha256, string? UninstallCommandKey, bool RequiresElevation);
}
