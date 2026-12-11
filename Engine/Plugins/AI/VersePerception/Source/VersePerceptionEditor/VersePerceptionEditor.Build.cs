// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

public class VersePerceptionEditor : ModuleRules
{
	public VersePerceptionEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		// This module enables AutoRTFM for callbacks bound to FDebugDrawDelegate.
		AutoRTFM.DefaultMode = AutoRTFMMode.Enabled;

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
