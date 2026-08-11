// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealToolbox
{
	interface IProjectContextService
	{
		Task<ProjectContextSnapshot> GetSnapshotAsync(CancellationToken cancellationToken = default);
		Task<ProjectContextSnapshot> RefreshAsync(CancellationToken cancellationToken = default);
		Task StopAsync(CancellationToken cancellationToken = default);
	}
}
