// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;

namespace UnrealGameSync.P4X;

/// <summary>
/// What UGS knows of a workspace that is a p4x virtual workspace. Such a workspace is synced with p4x, never with p4 sync,
/// which would download every file and write it through the mount.
/// </summary>
public sealed class P4XWorkspaceInfo
{
	/// <summary>
	/// The mount of the workspace, ready to be synced; null when the workspace isn't mounted now
	/// </summary>
	public P4XMount? Mount { get; }

	/// <summary>
	/// The p4x program to sync with; null when the workspace isn't mounted or none was found
	/// </summary>
	public FileReference? Executable { get; }

	/// <summary>
	/// Why the workspace can't be synced now (the service isn't running, the workspace isn't mounted, no p4x program was
	/// found); null when it can
	/// </summary>
	public string? Problem { get; }

	/// <summary>
	/// Creates the description of a virtual workspace
	/// </summary>
	/// <param name="mount">The mount of the workspace, null when it isn't mounted</param>
	/// <param name="executable">The p4x program to sync with, null when none was found</param>
	/// <param name="problem">Why the workspace can't be synced now, null when it can</param>
	public P4XWorkspaceInfo(P4XMount? mount, FileReference? executable, string? problem)
	{
		Mount = mount;
		Executable = executable;
		Problem = problem;
	}
}
