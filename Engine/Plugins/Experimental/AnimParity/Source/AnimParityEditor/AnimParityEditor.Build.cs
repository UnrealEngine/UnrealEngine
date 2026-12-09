// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class AnimParityEditor : ModuleRules
{
	public AnimParityEditor(ReadOnlyTargetRules Target) : base(Target)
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
				"AnimParity",
				"GameplayInsights",
				"InputCore",
				"PropertyEditor",
				"RewindDebuggerInterface",
				"Slate",
				"SlateCore",
				"TraceAnalysis",
				"TraceServices",
				"UAF",
				"WorkspaceMenuStructure",
			}
		);
	}
}
