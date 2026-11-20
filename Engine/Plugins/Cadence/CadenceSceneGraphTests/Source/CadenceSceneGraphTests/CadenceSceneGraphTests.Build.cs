// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class CadenceSceneGraphTests : ModuleRules
	{
		public CadenceSceneGraphTests(ReadOnlyTargetRules Target) : base(Target)
		{
			SetupVerse("/UnrealEngine.com/Cadence/Tests", VerseScope.InternalAPI);

			if (Target.bBuildEditor)
			{
				PrivateDependencyModuleNames.Add("UnrealEd");
			}

			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"Core",
					"CoreUObject",
					"Engine",
					/** UCadenceSubsystem queries, and the Cadence client/server fixture the specs tick with. */
					"Cadence",
					/** The perf counters and the memory footprint the perf spec reads. */
					"CadenceInput",
					"CadenceTests",
					"ActorEntity",
					"Component",
					"Entity",
					/** verse::player, the agent a spec possesses an entity with. */
					"EntitySimulation",
					/** FSetupEntityNetTests and FEntityAutomationAccess. */
					"EntityTestSuite",
					/** verse::execution_listenable, the phase object a spec hands to Predicts. */
					"Execution",
					/** UReplicationSystem and FNetRefHandle: the replication spec reads an entity's server frame stamp. */
					"IrisCore",
					/** FMassEntityView and FMassRenderTransformOverrideFragment: the render smoothing spec reads the offset an entity's Mass render-only pose holds. */
					"MassCore",
					"MassEngine",
					"NetCore",
					"Verse",
					/** /Verse.org/Assets: MakeAsset and the metasound type the transform probe's sound names its asset with. */
					"VerseAssets",
					"VerseEngine",
					"VerseNative",
					/** IVersePredictsModule: the predicts per-client state is reset between specs. */
					"VersePredicts",
					/** VerseSpatialMath::CreateFromFTransform: the payload copy the pickup tests hand a client's transform. */
					"VerseSpatialMath",
				}
			);
		}
	}
}
