// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
					/** FMassEntityView and FMassRenderOffsetFragment: the render smoothing spec reads the render offset an entity carries. */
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
