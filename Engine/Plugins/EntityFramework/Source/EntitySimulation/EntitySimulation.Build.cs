// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using System;
using System.IO;

public class EntitySimulation : ModuleRules
{
	public EntitySimulation(ReadOnlyTargetRules Target) : base(Target)
	{
		SetupVerse("/Verse.org", VerseScope.PublicAPI);

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"Execution",
				"VerseNative",
				"MassCommon",
				"MassCore",
				"MassEntity",
				"VerseSpatialMath",
				"Entity",
				"VerseTags",
				"VerseSimulation",
				"Verse"
			});

		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"CoreUObject",
				"Engine",
				"AssetRegistry",
				"MassSignals",
				"NetCore",
				"Verse",
				"VerseAssets",
				"VerseEngine",
				"VersePredicts",
				"uLangCore",
				"VerseSimulationMetadata",
				"EpicGamesEngineRestricted",
				"TypedElementFramework",
				"CoreOnline"
			});

		if (Target.bBuildEditor == true)
		{
			PrivateDependencyModuleNames.AddRange(
				new string[] {
					"TypedElementFramework",
					"UnrealEd",
					"Kismet"
			});

			// Only enables the integration. If TEDS isn't enabled the integration has nothing to call into.
			PublicDefinitions.Add("WITH_TEDS_PREFAB_INTEGRATION");
		}


		const bool bIrisAddAsPublicDependency = true;
		SetupIrisSupport(Target, bIrisAddAsPublicDependency);
	}
}



