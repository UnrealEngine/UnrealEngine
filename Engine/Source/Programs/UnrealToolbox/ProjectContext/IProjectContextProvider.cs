// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealToolbox
{
	interface IProjectContextProvider
	{
		string ProviderId { get; }
		Task<IReadOnlyList<ProjectContext>> DiscoverAsync(CancellationToken cancellationToken);
	}
}
