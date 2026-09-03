// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealToolbox
{
	record class ProjectContextDiscoveryStatus(string Connection, string Message, bool Succeeded);

	record class ProjectContextDiscoveryResult(IReadOnlyList<ProjectContext> Contexts, bool IsComplete)
	{
		public IReadOnlyList<ProjectContextDiscoveryStatus> Statuses { get; init; } = Array.Empty<ProjectContextDiscoveryStatus>();
		public bool TimedOut { get; init; }
	}

	interface IProjectContextProvider
	{
		string ProviderId { get; }
		string? ConfigurationKey => null;
		Task<ProjectContextDiscoveryResult> DiscoverAsync(CancellationToken cancellationToken);
	}
}
