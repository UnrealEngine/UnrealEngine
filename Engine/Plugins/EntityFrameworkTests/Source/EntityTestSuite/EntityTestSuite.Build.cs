// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
					"AssetRegistry",
					"AutoRTFM",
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
					"Projects",
					"RenderCore",
					"Solaris",
					"uLangCore",
					"Verse",
					"VerseAssets",
					"VerseColors",
					"VerseEngine",
					"VerseModifier",
					"VersePrint",
					"VersePredicts",
					"VerseSimulation",
					"VerseSimulationMetadata",
					"VerseSpatialMath",
					"VerseTags",
					"VerseTagsTestSuite",
				]);
			
			// SceneGraphPhysicsTests records CVD traces from the BeginCVD/EndCVD Verse natives. Starting and
			// stopping a recording lives in TraceBasedDebuggers, and the data channels live in Chaos, so both are
			// listed on the same condition as the code that calls them. Chaos gets away with being conditional
			// because the spec's Chaos::FPhysicsSolver use, which came before any of this and sits outside the CVD
			// guard, already leans on Engine re-exporting Chaos publicly.
			SetupModuleChaosVisualDebuggerSupport(Target);
			if (IsChaosVisualDebuggerSupported(Target))
			{
				PrivateDependencyModuleNames.AddRange(
					[
						"Chaos",
						"TraceBasedDebuggers",
					]);
			}

			if (Target.bBuildWithEditorOnlyData || Target.Type == TargetType.Server)
			{
				PrivateDependencyModuleNames.Add("VerseCompiler");
			}

			if (Target.bBuildEditor == true)
			{
				PrivateDependencyModuleNames.AddRange(
					[
						"EntityEditor",
						"SlateCore",
						"TedsOperations",
						"TypedElementFramework",
						"UnrealEd",
						"BlueprintGraph",
						"RigVM",
						"RigVMDeveloper",
						"UAF",
						"UAFEditor",
						"UAFUncookedOnly",
					]);
			}

			// We want to be able to run the Entity tests themselves under AutoRTFM to
			// test their behaviour under transactions. So we make sure we are not
			// disabling AutoRTFM.
			AutoRTFM.DefaultMode = AutoRTFMMode.Enabled;
		}
	}
}