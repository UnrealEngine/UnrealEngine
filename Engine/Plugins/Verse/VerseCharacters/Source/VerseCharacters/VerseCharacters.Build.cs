// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class VerseCharacters : ModuleRules
{
	public VerseCharacters(ReadOnlyTargetRules Target) : base(Target)
	{
		SetupVerse("/UnrealEngine.com/Characters", VerseScope.InternalAPI);

		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"VerseNative"
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"CoreUObject",
				"uLangCore",
				"Verse",
				"VerseAssets",
				"VerseEngine",
				"VersePresentation",
				"VerseSimulation"
			}
		);
	}
}