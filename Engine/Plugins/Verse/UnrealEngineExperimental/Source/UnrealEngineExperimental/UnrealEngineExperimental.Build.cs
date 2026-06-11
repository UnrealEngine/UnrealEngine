// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class UnrealEngineExperimental : ModuleRules
{
	public UnrealEngineExperimental(ReadOnlyTargetRules Target) : base(Target)
	{
		SetupVerse("/UnrealEngine.com/Temporary", VerseScope.PublicAPI);

		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicIncludePaths.AddRange(
			new string[] {
				// ... add public include paths required here ...
			}
			);


		PrivateIncludePaths.AddRange(
			new string[] {
				// ... add other private include paths required here ...
			}
			);


		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"VerseNative",
				"LocalizableMessage",
				// ... add other public dependencies that you statically link with here ...
			}
			);


		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"uLangCore",
				"CoreUObject",
				"EpicGamesTemporary",
				"ModularGameplay",
				"Solaris",
				"Engine",
				"Verse",
				"VerseColors",
				"VersePredicts",
				"VersePrint",
				"VerseSpatialMath",
				// ... add private dependencies that you statically link with here ...	
			}
			);

		ShortName = "UEExp";
	}
}
