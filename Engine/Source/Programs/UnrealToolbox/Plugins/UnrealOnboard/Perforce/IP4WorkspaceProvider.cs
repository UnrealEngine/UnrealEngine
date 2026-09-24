// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealToolbox.Plugins.UnrealOnboard;

/// <summary>
/// Enumerates this machine's Perforce client workspaces for the flight-plan workspace picker. The seam the deploy-leg
/// configuration binds to, so the collection path is exercisable without a live Perforce server.
/// </summary>
interface IP4WorkspaceProvider
{
	Task<P4WorkspaceList> GetWorkspacesAsync(string? port, string? user, CancellationToken ct);

	/// <summary>Checks workspace roots and reports existing workspace reuse and opened files before a stream change.</summary>
	Task<P4WorkspaceValidation> ValidateWorkspaceAsync(string? port, string? user, string client, string root, string? targetStream, CancellationToken ct);
}
