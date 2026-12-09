// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

public class VerseAwareness : ModuleRules
{
	public VerseAwareness(ReadOnlyTargetRules Target) : base(Target)
	{
		SetupVerse("/UnrealEngine.com", VerseScope.PublicAPI);

		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Component",
				"Core",
				"CoreUObject",
				"Entity",
				"Execution",
				"Verse",
				"VerseModifier",
				"VerseNative",
				"VersePerception",
				"VerseSimulation",
				"VerseSimulationMetadata",
				"VerseTags",
			}
		);
	}
}
