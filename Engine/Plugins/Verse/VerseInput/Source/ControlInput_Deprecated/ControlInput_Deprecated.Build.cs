// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

public class ControlInput_Deprecated : ModuleRules
{
	public ControlInput_Deprecated(ReadOnlyTargetRules Target) : base(Target)
	{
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
				"CadenceInput",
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
