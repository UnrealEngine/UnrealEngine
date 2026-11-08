// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Core;
using EpicGames.Horde.Tools;

namespace UnrealToolbox
{
	sealed record ExternalToolProfileIdentity(ToolId ToolId, ToolSourceInfo Source, string Revision, string SnapshotKey);

	/// <summary>Application context for launch and profiles, independent of deployment ownership.</summary>
	sealed record ToolLaunchContext(ToolId ToolId, ToolLaunchProfileId Identity, DirectoryReference ApplicationDirectory, ToolConfig Config, string? ExternalExecutablePath = null, string? ApplicationUserModelId = null)
	{
		public static ToolLaunchContext FromDeployment(ToolId toolId, CurrentToolDeploymentInfo current)
			=> new ToolLaunchContext(toolId, new ToolLaunchProfileId { DeploymentId = current.Id }, current.Dir!, current.Config);

		public bool MatchesApplication(ToolLaunchContext other)
			=> ToolId == other.ToolId && Identity.DeploymentId == other.Identity.DeploymentId
				&& Identity.ExternalIdentity?.Source == other.Identity.ExternalIdentity?.Source
				&& ApplicationUserModelId == other.ApplicationUserModelId
				&& String.Equals(ApplicationDirectory.FullName, other.ApplicationDirectory.FullName, StringComparison.OrdinalIgnoreCase)
				&& String.Equals(ExternalExecutablePath, other.ExternalExecutablePath, StringComparison.OrdinalIgnoreCase);
	}
}
