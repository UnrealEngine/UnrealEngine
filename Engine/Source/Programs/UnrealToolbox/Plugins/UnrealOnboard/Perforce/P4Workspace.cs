// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealToolbox.Plugins.UnrealOnboard;

/// <summary>A Perforce client workspace on this machine — used to fill the flight-plan root + client name.</summary>
record P4Workspace(string Name, string Root, string? Stream, string? Port = null, string? User = null);

/// <summary>A successful workspace query and its resolved connection, including when no workspaces exist.</summary>
record P4WorkspaceList(IReadOnlyList<P4Workspace> Workspaces, string? Port, string? User);
