// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealToolbox.Plugins.UnrealOnboard;

/// <summary>
/// One cached tool version in the management surface (the Tools tab): the <see cref="ToolId"/> it belongs to, its
/// <see cref="DeploymentId"/> and descriptive <see cref="Version"/>, and its on-disk <see cref="SizeBytes"/>. No Horde
/// type and no cache path.
/// </summary>
record CachedTool(string ToolId, string DeploymentId, string Version, long SizeBytes);
