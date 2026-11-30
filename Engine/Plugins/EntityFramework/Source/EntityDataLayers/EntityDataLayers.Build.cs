// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class EntityDataLayers : ModuleRules
{
	public EntityDataLayers(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		SetupVerse("/UnrealEngine.com/EntityDataLayers", VerseScope.InternalUser);

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
			"Entity",
			"EntityStreaming",
			"VerseNative",
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"Component",
			"EntitySimulation",
			"Verse",
			"VerseSimulation",
		});
	}
}
