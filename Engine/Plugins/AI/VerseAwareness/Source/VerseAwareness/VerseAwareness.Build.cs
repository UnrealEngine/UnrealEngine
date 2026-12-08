// Copyright Epic Games, Inc. All Rights Reserved.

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
