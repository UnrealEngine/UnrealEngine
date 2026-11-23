// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class BenchmarkTool : ModuleRules
{
	public BenchmarkTool(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.Add("Core");
		PrivateDependencyModuleNames.Add("MainLoop");
		PrivateDependencyModuleNames.Add("Projects");
	}
}
