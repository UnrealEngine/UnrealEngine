// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
				"AutoRTFM",
				"CoreUObject",
				"CoreOnline",
				"Engine",
				"EnhancedInput",
				"EpicGamesEngineRestricted",
				"EpicGamesTemporary", // needed for Vector2
				"NetCore",
				"Niagara",
				"Projects",
				"RenderCore",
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
					"AssetTools",
					"ControlRigDeveloper",
					"UAFUncookedOnly"
				}
			);
		}

		// The reflection cache only uses the DDC with editor-only data, and DerivedDataCache is not redistributable.
		if (Target.bBuildWithEditorOnlyData)
		{
			PrivateDependencyModuleNames.Add("DerivedDataCache");
		}

		// The digest generator reads face attributes and metrics from font files.
		// Servers never render text and have no FreeType.
		if (Target.bBuildWithEditorOnlyData && Target.Type != TargetType.Server && Target.bCompileFreeType)
		{
			AddEngineThirdPartyPrivateStaticDependencies(Target, "FreeType2");
			PrivateDefinitions.Add("VERSEASSETS_WITH_FONT_PROBE=1");
		}
		else
		{
			PrivateDefinitions.Add("VERSEASSETS_WITH_FONT_PROBE=0");
		}

		SetupModulePhysicsSupport(Target);
		SetupIrisSupport(Target);
	}
}
