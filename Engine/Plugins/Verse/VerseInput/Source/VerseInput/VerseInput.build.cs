// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class VerseInput : ModuleRules
{
	public VerseInput(ReadOnlyTargetRules Target) : base(Target)
	{
		SetupVerse("/Verse.org", VerseScope.PublicAPI);
		
		// Uncomment this line to make for easier debugging 
		//OptimizeCode = CodeOptimization.Never;

		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"CadenceInput",
				"Core",
				"EntitySimulation",
				"Verse",
				"VerseEngine",
				"VerseNative"
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"ApplicationCore",
				"CommonInput",
				"CommonUI",
				"CoreUObject",
				"DeveloperSettings",
				"Engine",
				"EnhancedInput",
				"Entity",
				"EpicGamesEngineRestricted",
				"EpicGamesTemporary",
				"InputCore",
				"LocalizableMessage",
				"NetCore",
				"SlateCore",
				"Solaris",
				"uLangCore",
				"VerseAssets",
				"VersePredicts",
				"VerseRestricted",
				"VerseSimulation",
				"VerseSpatialMath",
			}
		);
		
		// This is required to get the pre/post notifies working on FFastArraySerializer
		SetupIrisSupport(Target);
	}
}