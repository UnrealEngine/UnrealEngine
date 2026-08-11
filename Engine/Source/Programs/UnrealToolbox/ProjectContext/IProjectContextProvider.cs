// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealToolbox
{
	record class ProjectContextDiscoveryResult(IReadOnlyList<ProjectContext> Contexts, bool IsComplete);

	interface IProjectContextProvider
	{
		string ProviderId { get; }
		Task<ProjectContextDiscoveryResult> DiscoverAsync(CancellationToken cancellationToken);
	}
}
