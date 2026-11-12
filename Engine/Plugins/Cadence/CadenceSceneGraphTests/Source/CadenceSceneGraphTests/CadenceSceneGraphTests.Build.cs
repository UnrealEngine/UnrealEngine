// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class CadenceSceneGraphTests : ModuleRules
	{
		public CadenceSceneGraphTests(ReadOnlyTargetRules Target) : base(Target)
		{
			SetupVerse("/UnrealEngine.com/Cadence/Tests", VerseScope.InternalAPI);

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
					"NetCore",
					"Verse",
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
