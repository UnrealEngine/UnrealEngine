// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using System.IO;

public class mimalloc332 : ModuleRules
{
	readonly string Version = "3.3.2";

	public mimalloc332(ReadOnlyTargetRules Target) : base(Target)
	{
		Type = ModuleType.External;

		PublicSystemIncludePaths.Add(Path.Combine(ModuleDirectory, Version, "include"));
		PublicSystemIncludePaths.Add(Path.Combine(ModuleDirectory, Version, "src"));
	}
}
