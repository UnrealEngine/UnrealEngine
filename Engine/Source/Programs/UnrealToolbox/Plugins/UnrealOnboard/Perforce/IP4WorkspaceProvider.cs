// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealToolbox.Plugins.UnrealOnboard;

/// <summary>
/// Enumerates this machine's Perforce client workspaces for the flight-plan workspace picker. The seam the deploy-leg
/// configuration binds to, so the collection path is exercisable without a live Perforce server.
/// </summary>
interface IP4WorkspaceProvider
{
	Task<IReadOnlyList<P4Workspace>> GetWorkspacesAsync(CancellationToken ct);
}
