// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;
using System;
using System.IO;

public class Entity : ModuleRules
{
	public Entity(ReadOnlyTargetRules Target) : base(Target)
	{
		SetupVerse("/Verse.org/SceneGraph", VerseScope.PublicAPI);

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"Execution",
				"VerseNative",
				"MassCommon",
				"MassCore",
				"MassEntity",
				"MassEngine",
				"NetCore",
				"Solaris", // Public-ness was transitively inherited from EntityCore
				"VerseColors",
				"VerseSpatialMath",
				"VerseTags",
			});


		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"CoreUObject",
				"Engine",
				"AssetRegistry",
				"MassSignals",
				"Verse",
				"VerseAssets",
				"VerseEngine",
				"VersePredicts",
				"uLangCore",
				"VerseSimulationMetadata",
				"EpicGamesEngineRestricted",
				"Projects",
				"TypedElementFramework",
			});

		if (Target.bBuildWithEditorOnlyData || Target.Type == TargetType.Server)
		{
			PrivateDependencyModuleNames.Add("VerseCompiler");
		}

		if (Target.bBuildEditor == true)
		{
			PrivateDependencyModuleNames.AddRange(
				new string[] {
					"TypedElementFramework",
					"UnrealEd",
					"Kismet",
					"BlueprintGraph",
					"TedsVerseEntityFields",
					"TedsVersePathRegistry",
					"PropertyEditor",
			});

			// Only enables the integration. If TEDS isn't enabled the integration has nothing to call into.
			PublicDefinitions.Add("WITH_TEDS_PREFAB_INTEGRATION");
		}


		const bool bIrisAddAsPublicDependency = true;
		SetupIrisSupport(Target, bIrisAddAsPublicDependency);
	}
}



