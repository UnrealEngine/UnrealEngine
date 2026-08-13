// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

namespace UnrealBuildTool.Rules
{
	public class EntityTestSuite : ModuleRules
	{
		public EntityTestSuite(ReadOnlyTargetRules Target) : base(Target)
		{
			SetupVerse("/UnrealEngine.com", VerseScope.InternalAPI);

			PublicDependencyModuleNames.AddRange(
				[
					"Core",
					"VerseNative",
				]);

			PrivateDependencyModuleNames.AddRange(
				[
					"CoreUObject",
					"Component",
					"Engine",
					"Entity",
					"EntityModifiers",
					"EntitySkeletalAnimation",
					"MassCore",
					"MassEntity",
					"MassEngine",
					"MassSignals",
					"EntityLevel",
					"EntitySimulation",
					"EpicGamesEngineRestricted",
					"EpicGamesTemporary",
					"Execution",
					"IrisCore",
					"NetCore",
					"uLangCore",
					"Verse",
					"VerseAssets",
					"VerseColors",
					"VerseEngine",
					"VerseModifier",
					"VersePresentation",
					"VersePrint",
					"VersePredicts",
					"VerseSimulation",
					"VerseSimulationMetadata",
					"VerseTags",
					"VerseTagsTestSuite",
				]);
			
			if (Target.bBuildEditor == true)
			{
				PrivateDependencyModuleNames.AddRange(
					[
						"EntityEditor",
						"TypedElementFramework",
						"UnrealEd",
						"BlueprintGraph"
					]);
			}

			// We want to be able to run the Entity tests themselves under AutoRTFM to
			// test their behaviour under transactions. So we make sure we are not
			// disabling AutoRTFM.
			bDisableAutoRTFMInstrumentation = false;
		}
	}
}