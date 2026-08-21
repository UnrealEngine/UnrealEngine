// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealToolbox.Plugins.UnrealOnboard;

/// <summary>A Perforce client workspace on this machine — used to fill the flight-plan root + client name.</summary>
record P4Workspace(string Name, string Root, string? Stream);
