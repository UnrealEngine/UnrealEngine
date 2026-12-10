// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Perforce;

namespace UnrealToolbox
{
	interface IPerforceProjectContextSource
	{
		// A timeout may return incomplete results. Caller cancellation must still throw.
		Task<PerforceDiscoveryResult> DiscoverAsync(PerforceSettings settings, CancellationToken timeoutToken, CancellationToken cancellationToken);
	}

	record class PerforceDiscoveryResult
	{
		public required string ServerIdentity { get; init; }
		public required bool IsCaseSensitive { get; init; }
		public int EligibleWorkspaceCount { get; init; }
		public bool TimedOut { get; init; }
		public required IReadOnlyList<PerforceWorkspaceCandidate> Workspaces { get; init; }
		public required IReadOnlyList<PerforceWorkspaceIssue> Issues { get; init; }
	}

	record class PerforceWorkspaceIssue
	{
		public required string ClientName { get; init; }
		public required string Message { get; init; }
		public bool IsTransient { get; init; } = true;
	}

	record class PerforceWorkspaceCandidate
	{
		public required string ClientName { get; init; }
		public required string RootDirectory { get; init; }
		public string? Stream { get; init; }
		public required IReadOnlyList<PerforceProjectCandidate> Projects { get; init; }
	}

	record class PerforceProjectCandidate
	{
		public required string ProjectRelativePath { get; init; }
		public required string ProjectFile { get; init; }
		public required string DepotFile { get; init; }
		public string? BranchDirectory { get; init; }
		public string? BranchDepotFile { get; init; }
		public required ProjectContextAvailability Availability { get; init; }
		public string? UnavailableReason { get; init; }
	}
}
