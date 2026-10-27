// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class ControlInput_Deprecated : ModuleRules
{
	public ControlInput_Deprecated(ReadOnlyTargetRules Target) : base(Target)
	{
		// EntityCore is NotForLicensees, so this binary must be too: UBT refuses an engine-only target otherwise (SolarisTestUtils does the same).
		BinariesSubFolder = "NotForLicensees";

		SetupVerse("/UnrealEngine.com", VerseScope.PublicAPI);
		
		// Uncomment this line to make for easier debugging 
		//OptimizeCode = CodeOptimization.Never;

		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"EntitySimulation",
				"VerseNative",
				"VerseInput"
			}
		);


		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"CoreUObject",
				"Engine",
				"EnhancedInput",
				"Entity",
				"EntityCore",
				"EpicGamesEngineRestricted",
				"EpicGamesTemporary",
				"InputCore",
				"LocalizableMessage",
				"NetCore",
				"Solaris",
				"uLangCore",
				"Verse",
				"VerseAssets",
				"VerseEngine",
				"VerseRestricted",
				"VerseSimulation",
				"VerseSpatialMath",
			}
		);
		
		// This is required to get the pre/post notifies working on FFastArraySerializer
		SetupIrisSupport(Target);
	}
}
