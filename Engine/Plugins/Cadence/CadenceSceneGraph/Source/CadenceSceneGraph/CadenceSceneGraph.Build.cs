// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class CadenceSceneGraph : ModuleRules
	{
		public CadenceSceneGraph(ReadOnlyTargetRules Target) : base(Target)
		{
			/** VerseInput links the NotForLicensees EntityCore module, so every binary that links VerseInput must sit in a NotForLicensees folder too: UBT refuses an engine-only target otherwise. */
			BinariesSubFolder = "NotForLicensees";

			SetupVerse("/UnrealEngine.com/Cadence", VerseScope.InternalAPI);

			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"Core",
					"CoreUObject",
					"Engine",
					"EnhancedInput",
					"Cadence",
					"Component",
					"Entity",
					"EntitySimulation",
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
