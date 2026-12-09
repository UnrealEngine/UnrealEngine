// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class AnimParity : ModuleRules
{
	public AnimParity(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"Engine",
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"RewindDebuggerRuntimeInterface",
				"TraceLog",
				"UAF",
			}
		);
	}
}
