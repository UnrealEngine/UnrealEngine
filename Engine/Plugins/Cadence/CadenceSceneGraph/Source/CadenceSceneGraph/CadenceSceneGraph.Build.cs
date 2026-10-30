// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class CadenceSceneGraph : ModuleRules
	{
		public CadenceSceneGraph(ReadOnlyTargetRules Target) : base(Target)
		{
			SetupVerse("/UnrealEngine.com/Cadence", VerseScope.InternalAPI);

			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"Core",
					"CoreUObject",
					"Engine",
					"EnhancedInput",
					"Cadence",
					"CadenceInput",
					"Component",
					"Entity",
					"EntitySimulation",
					"Execution",
					"NetCore",
					"PhysicsCore",
					"Verse",
					"VerseAssets",
					"VerseEngine",
					"VerseInput",
					"VerseNative",
					"VersePredicts",
					"VerseSpatialMath"
				}
			);

			SetupIrisSupport(Target);
		}
	}
}
