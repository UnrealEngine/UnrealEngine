// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class VersePerceptionEditor : ModuleRules
{
	public VersePerceptionEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"AIModule",
				"Chaos",
				"Component",
				"Core",
				"CoreUObject",
				"Engine",
				"Entity",
				"GameplayInsights",
				"InputCore",
				"LevelEditor",
				"PhysicsCore",
				"RewindDebuggerInterface",
				"Slate",
				"SlateCore",
				"TraceAnalysis",
				"TraceLog",
				"ToolMenus",
				"TraceServices",
				"TypedElementFramework",
				"UnrealEd",
				"Verse",
				"VerseNative",
				"VersePerception",
			}
		);
	}
}
