// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class VerseAssets : ModuleRules
{
	public VerseAssets(ReadOnlyTargetRules Target) : base(Target)
	{
		SetupVerse("/Verse.org", VerseScope.PublicAPI);
		
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicIncludePathModuleNames.AddRange(
			new string[] {
				"Engine",
				"NetCore",
			}
		);
		
		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"FieldNotification",
				"LocalizableMessage",
				"uLangCore",
				"VerseColors",
				"VerseNative",
			}
			);
			
		
		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"AssetRegistry",
				"CoreUObject",
				"CoreOnline",
				"Engine",
				"EnhancedInput",
				"EpicGamesEngineRestricted",
				"EpicGamesTemporary", // needed for Vector2
				"NetCore",
				"Niagara",
				"Projects",
				"Solaris",
				"Verse",
				"VerseRestricted",
				"VerseSimulationMetadata",
				"VerseSpatialMath",
				"GameplayCameras",
				"MetasoundGraphCore",
				"MetasoundFrontend",
				"MetasoundEngine",
				"VersePredicts",
				"Landscape",
				"ControlRig",
				"UAF",
				"RigVM",
				"Slate",
				"SlateCore"
			}
			);

		if (Target.bBuildEditor)
		{
			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"ControlRigDeveloper",
					"UAFUncookedOnly"
				}
			);
		}

		SetupModulePhysicsSupport(Target);
		SetupIrisSupport(Target);
	}
}
