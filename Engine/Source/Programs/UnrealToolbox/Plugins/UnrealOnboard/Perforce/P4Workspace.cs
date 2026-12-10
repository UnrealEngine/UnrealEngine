// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealToolbox.Plugins.UnrealOnboard;

/// <summary>A Perforce client workspace on this machine — used to fill the flight-plan root + client name.</summary>
record P4Workspace(string Name, string Root, string? Stream, string? Port = null, string? User = null);

/// <summary>A successful workspace query and its resolved connection, including when no workspaces exist.</summary>
record P4WorkspaceList(IReadOnlyList<P4Workspace> Workspaces, string? Port, string? User, StringComparison NameComparison = StringComparison.Ordinal);

/// <summary>The checked workspace and any reason it cannot be used for this boarding pass.</summary>
record P4WorkspaceValidation(string? Message, P4Workspace? Workspace = null, bool HasOpenedFiles = false, StringComparison StreamComparison = StringComparison.Ordinal)
{
	public bool IsValid => Message == null && !HasOpenedFiles;
}
