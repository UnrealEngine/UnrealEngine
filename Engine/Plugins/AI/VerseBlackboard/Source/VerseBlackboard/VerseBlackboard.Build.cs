// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class VerseBlackboard : ModuleRules
{
	public VerseBlackboard(ReadOnlyTargetRules Target) : base(Target)
	{
		SetupVerse("/UnrealEngine.com", VerseScope.PublicAPI);

		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"AIModule",
				"Core",
				"CoreUObject",
				"Engine",
				"Verse",
				"VerseNative",
				"VerseSimulation",
				"VerseSpatialMath",
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"ActorEntity",
				"Component",
				"Entity",
				"Execution",
				"Solaris",
				"uLangCore",
				"VerseEngine",
			}
		);
	}
}
