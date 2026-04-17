// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Core;
using UnrealBuildBase;

namespace UnrealBuildBase;

/// <summary>
/// Coordinates logging for UnrealBuildTool.
/// </summary>
public static class UnrealBuildToolLogging
{
	/// <summary>
	/// The directory that UnrealBuildTool logs to.
	/// </summary>
	public static DirectoryReference LogDirectory => DirectoryReference.Combine(Unreal.EngineProgramSavedDirectory, "UnrealBuildTool");
}
