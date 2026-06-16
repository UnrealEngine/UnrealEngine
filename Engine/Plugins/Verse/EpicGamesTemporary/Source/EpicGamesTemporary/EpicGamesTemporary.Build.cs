// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class EpicGamesTemporary : ModuleRules
{
	public EpicGamesTemporary(ReadOnlyTargetRules Target) : base(Target)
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
				"VerseSpatialMath",
				// ... add other public dependencies that you statically link with here ...
			}
		);


		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"EpicGamesEngineRestricted",
				"uLangCore",
				"CorePreciseFP",
				"CoreUObject",
				"Solaris",
				"Verse",
				"VerseSimulationMetadata",
				// ... add private dependencies that you statically link with here ...	
			}
		);

	}
}
