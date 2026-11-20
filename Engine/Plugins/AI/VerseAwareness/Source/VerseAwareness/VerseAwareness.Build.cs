// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class VerseAwareness : ModuleRules
{
	public VerseAwareness(ReadOnlyTargetRules Target) : base(Target)
	{
		SetupVerse("/UnrealEngine.com", VerseScope.InternalAPI);

		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Component",
				"Core",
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
