// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealToolbox
{
	interface IWorkspaceProfileLoading
	{
		bool IsLoadingWorkspaceProfiles { get; }
		bool HasStaleWorkspaceProfiles { get; }
		DateTimeOffset? WorkspaceProfileLoadingStartedAt { get; }
		ProjectContextSnapshot WorkspaceSnapshot { get; }
		Task RefreshWorkspaceProfilesAsync(CancellationToken cancellationToken);
		event Action? OnWorkspaceProfileLoadingChanged;
	}
}
