// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealToolbox.Plugins.UnrealOnboard;

/// <summary>
/// Enumerates this machine's Perforce client workspaces for the flight-plan workspace picker. The seam the deploy-leg
/// configuration binds to, so the collection path is exercisable without a live Perforce server.
/// </summary>
interface IP4WorkspaceProvider
{
	/// <summary>Stops new work and awaits underlying connection disposal.</summary>
	Task StopAsync() => Task.CompletedTask;

	Task<P4WorkspaceList> GetWorkspacesAsync(string? port, string? user, CancellationToken ct);

	/// <summary>Checks workspace roots and reports existing workspace reuse and opened files before a stream change.</summary>
	Task<P4WorkspaceValidation> ValidateWorkspaceAsync(string? port, string? user, string client, string root, string? targetStream, CancellationToken ct);

	/// <summary>Accepted execution waits for underlying connection cleanup after cancellation.</summary>
	Task<P4WorkspaceValidation> ValidateWorkspaceForExecutionAsync(string? port, string? user, string client, string root, string? targetStream, CancellationToken ct)
		=> ValidateWorkspaceAsync(port, user, client, root, targetStream, ct);
}
