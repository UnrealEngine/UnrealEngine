// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "Tests/ChaosDeformableDataflowNodesTestUtils.h"
#include "ChaosDeformable/DeformableSolverLODProperties.h"
#include "DataflowNodes/ChaosDeformableSimulationAssetCollisionConfigNode.h"
#include "DataflowNodes/ChaosDeformableSimulationFleshConfigNode.h"
#include "DataflowNodes/ChaosDeformableSimulationSolverConfigNode.h"
#include "Misc/AutomationTest.h"
#include "UObject/Class.h"

namespace UE::Chaos::Deformable::Tests::ConfigNodes
{
	const FName CollectionsName("Collections");
	const TCHAR* const DuplicateWarning = TEXT("is set more than once");
	constexpr int32 NumLODInvariantSolverKeys = 8;

	bool HasKey(const ::Chaos::Softs::FCollectionPropertyConstFacade& Properties, const FName Key)
	{
		return Properties.GetKeyNameIndex(Key) != INDEX_NONE;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChaosDeformableSolverConfigLODKeysTest, "ChaosDeformable.Dataflow.SolverConfig.LODKeys", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FChaosDeformableSolverConfigLODKeysTest::RunTest(const FString& Parameters)
{
	using namespace UE::Chaos::Deformable::Tests;
	using namespace UE::Chaos::Deformable::SolverLODProperties;
	using ConfigNodes::HasKey;

	const TSharedRef<UE::Dataflow::FGraph> Graph = MakeShared<UE::Dataflow::FGraph>();
	const TSharedPtr<FChaosDeformableSimulationSolverConfigNode> Node = AddNode<FChaosDeformableSimulationSolverConfigNode>(*Graph, FName("SolverConfig"));
	TArray<FChaosDeformableSolverConfigLODEntry>* const LODConfigs = FindMember<TArray<FChaosDeformableSolverConfigLODEntry>>(*Node, FName("LODConfigs"));
	bool* const bUseFloor = FindMember<bool>(*Node, FName("bUseFloor"));
	float* const OmegaSOR = FindMember<float>(*Node, FName("OmegaSOR"));
	if (!TestNotNull(TEXT("LODConfigs member"), LODConfigs) || !TestNotNull(TEXT("bUseFloor member"), bUseFloor) || !TestNotNull(TEXT("OmegaSOR member"), OmegaSOR))
	{
		return false;
	}
	TestEqual(TEXT("A new node exposes one LOD entry"), LODConfigs->Num(), 1);

	*bUseFloor = true;
	*OmegaSOR = 1.25f;
	LODConfigs->SetNum(3);
	(*LODConfigs)[0].LODIndex = 0;
	(*LODConfigs)[0].NumIterations = 3;
	(*LODConfigs)[0].bEnableDynamicSubstepping = false;
	(*LODConfigs)[0].DynamicSubstepDeltaTime = 20.f;
	(*LODConfigs)[1].LODIndex = 2;
	(*LODConfigs)[1].NumIterations = 5;
	(*LODConfigs)[1].bEnableDynamicSubstepping = true;
	(*LODConfigs)[1].DynamicSubstepDeltaTime = 12.f;
	// Inactive entries neither author keys nor grow the output
	(*LODConfigs)[2].LODIndex = 5;
	(*LODConfigs)[2].bActive = false;
	(*LODConfigs)[2].NumIterations = 9;

	UE::Dataflow::FContextSingle Context;
	const TArray<FManagedArrayCollection> Collections = EvaluateOutput<TArray<FManagedArrayCollection>>(Context, *Node, ConfigNodes::CollectionsName);
	if (!TestEqual(TEXT("Output size is the highest active LOD index + 1"), Collections.Num(), 3))
	{
		return false;
	}

	const ::Chaos::Softs::FCollectionPropertyConstFacade LOD0 = MakePropertyFacade(Collections[0]);
	const ::Chaos::Softs::FCollectionPropertyConstFacade LOD1 = MakePropertyFacade(Collections[1]);
	const ::Chaos::Softs::FCollectionPropertyConstFacade LOD2 = MakePropertyFacade(Collections[2]);

	for (const FName Key : { FName("UseGaussSeidelConstraints"), FName("DoQuasistatics"), FName("AccelerateSolverUsingSOR"), FName("UseGSCorotatedCodimensionalStretch"),
		FName("UseSolverGravityOverride"), FName("SolverGravityOverride"), FName("UseFloor"), FName("OmegaSOR") })
	{
		TestTrue(FString::Printf(TEXT("LOD 0 has LOD-invariant key %s"), *Key.ToString()), HasKey(LOD0, Key));
		TestFalse(FString::Printf(TEXT("LOD 1 has no LOD-invariant key %s"), *Key.ToString()), HasKey(LOD1, Key));
		TestFalse(FString::Printf(TEXT("LOD 2 has no LOD-invariant key %s"), *Key.ToString()), HasKey(LOD2, Key));
	}
	TestTrue(TEXT("UseFloor value"), LOD0.GetValue<bool>(FName("UseFloor")));
	TestEqual(TEXT("OmegaSOR value"), LOD0.GetValue<float>(FName("OmegaSOR")), 1.25f);

	for (const FName& Key : GetPerLODPropertyNames())
	{
		TestTrue(FString::Printf(TEXT("LOD 0 has per-LOD key %s"), *Key.ToString()), HasKey(LOD0, Key));
		TestFalse(FString::Printf(TEXT("LOD 1 without an active entry has no per-LOD key %s"), *Key.ToString()), HasKey(LOD1, Key));
		TestTrue(FString::Printf(TEXT("LOD 2 has per-LOD key %s"), *Key.ToString()), HasKey(LOD2, Key));
	}
	TestEqual(TEXT("LOD 0 NumIterations"), LOD0.GetValue<int32>(NumIterationsName), 3);
	TestEqual(TEXT("LOD 2 NumIterations"), LOD2.GetValue<int32>(NumIterationsName), 5);
	TestEqual(TEXT("LOD 0 DynamicSubstepDeltaTime is 0 with dynamic substepping disabled"), LOD0.GetValue<float>(DynamicSubstepDeltaTimeName), 0.f);
	TestEqual(TEXT("LOD 2 DynamicSubstepDeltaTime is authored with dynamic substepping enabled"), LOD2.GetValue<float>(DynamicSubstepDeltaTimeName), 12.f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChaosDeformableSolverConfigDuplicateLODTest, "ChaosDeformable.Dataflow.SolverConfig.DuplicateLODEntry", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FChaosDeformableSolverConfigDuplicateLODTest::RunTest(const FString& Parameters)
{
	using namespace UE::Chaos::Deformable::Tests;
	using namespace UE::Chaos::Deformable::SolverLODProperties;

	const TSharedRef<UE::Dataflow::FGraph> Graph = MakeShared<UE::Dataflow::FGraph>();
	const TSharedPtr<FChaosDeformableSimulationSolverConfigNode> Node = AddNode<FChaosDeformableSimulationSolverConfigNode>(*Graph, FName("SolverConfig"));
	TArray<FChaosDeformableSolverConfigLODEntry>* const LODConfigs = FindMember<TArray<FChaosDeformableSolverConfigLODEntry>>(*Node, FName("LODConfigs"));
	if (!TestNotNull(TEXT("LODConfigs member"), LODConfigs))
	{
		return false;
	}
	LODConfigs->SetNum(2);
	(*LODConfigs)[0].LODIndex = 0;
	(*LODConfigs)[0].NumIterations = 2;
	(*LODConfigs)[1].LODIndex = 0;
	(*LODConfigs)[1].NumIterations = 7;

	// The second entry rewrites every per-LOD key of LOD 0
	AddExpectedMessagePlain(ConfigNodes::DuplicateWarning, ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, GetPerLODPropertyNames().Num());

	UE::Dataflow::FContextSingle Context;
	const TArray<FManagedArrayCollection> Collections = EvaluateOutput<TArray<FManagedArrayCollection>>(Context, *Node, ConfigNodes::CollectionsName);
	if (!TestEqual(TEXT("Two entries on the same LOD author one collection"), Collections.Num(), 1))
	{
		return false;
	}
	const ::Chaos::Softs::FCollectionPropertyConstFacade LOD0 = MakePropertyFacade(Collections[0]);
	TestEqual(TEXT("The last active entry wins"), LOD0.GetValue<int32>(NumIterationsName), 7);
	TestEqual(TEXT("Duplicate keys are not added twice"), LOD0.Num(), ConfigNodes::NumLODInvariantSolverKeys + GetPerLODPropertyNames().Num());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChaosDeformableBaseConfigOutputSizeTest, "ChaosDeformable.Dataflow.BaseConfig.OutputSizeAndPassThrough", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FChaosDeformableBaseConfigOutputSizeTest::RunTest(const FString& Parameters)
{
	using namespace UE::Chaos::Deformable::Tests;
	using ConfigNodes::HasKey;

	const TSharedRef<UE::Dataflow::FGraph> Graph = MakeShared<UE::Dataflow::FGraph>();
	const TSharedPtr<FChaosDeformableSimulationAssetCollisionConfigNode> Node = AddNode<FChaosDeformableSimulationAssetCollisionConfigNode>(*Graph, FName("AssetCollisionConfig"));

	// No input: at least one collection is output
	{
		UE::Dataflow::FContextSingle Context;
		const TArray<FManagedArrayCollection> Collections = EvaluateOutput<TArray<FManagedArrayCollection>>(Context, *Node, ConfigNodes::CollectionsName);
		TestEqual(TEXT("Empty input outputs one collection"), Collections.Num(), 1);
	}

	// Larger input: the size is kept and the upstream content passes through
	Node->Collections.SetNum(3);
	for (int32 LODIndex = 0; LODIndex < Node->Collections.Num(); ++LODIndex)
	{
		AddTestProperty(Node->Collections[LODIndex], FName("UpstreamKey"), (float)LODIndex, /*bAnimatable =*/ true);
	}
	const FName UpstreamGroup("UpstreamGroup");
	Node->Collections[2].AddGroup(UpstreamGroup);
	Node->Collections[2].AddElements(4, UpstreamGroup);
	// A collection copy only recreates groups that own an attribute
	Node->Collections[2].AddAttribute<int32>(FName("UpstreamAttribute"), UpstreamGroup);

	UE::Dataflow::FContextSingle Context;
	const TArray<FManagedArrayCollection> Collections = EvaluateOutput<TArray<FManagedArrayCollection>>(Context, *Node, ConfigNodes::CollectionsName);
	if (!TestEqual(TEXT("Output size is the input count when larger than the authored LOD count"), Collections.Num(), 3))
	{
		return false;
	}
	for (int32 LODIndex = 0; LODIndex < Collections.Num(); ++LODIndex)
	{
		const ::Chaos::Softs::FCollectionPropertyConstFacade Properties = MakePropertyFacade(Collections[LODIndex]);
		TestEqual(FString::Printf(TEXT("LOD %d upstream key passes through"), LODIndex), Properties.GetValue<float>(FName("UpstreamKey"), -1.f), (float)LODIndex);
		TestTrue(FString::Printf(TEXT("LOD %d LOD-invariant keys only on LOD 0"), LODIndex), HasKey(Properties, FName("UseAssetCollisions")) == (LODIndex == 0));
	}
	TestEqual(TEXT("Upstream groups pass through"), Collections[2].NumElements(UpstreamGroup), 4);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChaosDeformableBaseConfigOverwriteTest, "ChaosDeformable.Dataflow.BaseConfig.OverwriteWarns", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FChaosDeformableBaseConfigOverwriteTest::RunTest(const FString& Parameters)
{
	using namespace UE::Chaos::Deformable::Tests;

	const TSharedRef<UE::Dataflow::FGraph> Graph = MakeShared<UE::Dataflow::FGraph>();
	const TSharedPtr<FChaosDeformableSimulationAssetCollisionConfigNode> Node = AddNode<FChaosDeformableSimulationAssetCollisionConfigNode>(*Graph, FName("AssetCollisionConfig"));
	float* const AssetCollisionStiffness = FindMember<float>(*Node, FName("AssetCollisionStiffness"));
	if (!TestNotNull(TEXT("AssetCollisionStiffness member"), AssetCollisionStiffness))
	{
		return false;
	}
	*AssetCollisionStiffness = 0.75f;
	Node->Collections.SetNum(1);
	AddTestProperty(Node->Collections[0], FName("AssetCollisionStiffness"), 0.1f, /*bAnimatable =*/ true);

	AddExpectedMessagePlain(TEXT("'AssetCollisionStiffness' is set more than once"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);

	UE::Dataflow::FContextSingle Context;
	const TArray<FManagedArrayCollection> Collections = EvaluateOutput<TArray<FManagedArrayCollection>>(Context, *Node, ConfigNodes::CollectionsName);
	if (!TestEqual(TEXT("One collection"), Collections.Num(), 1))
	{
		return false;
	}
	const ::Chaos::Softs::FCollectionPropertyConstFacade Properties = MakePropertyFacade(Collections[0]);
	TestEqual(TEXT("The re-set key is overwritten by the node value"), Properties.GetValue<float>(FName("AssetCollisionStiffness")), 0.75f);
	TestTrue(TEXT("The re-set key is enabled"), Properties.IsEnabled(FName("AssetCollisionStiffness")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChaosDeformableAssetCollisionConfigKeysTest, "ChaosDeformable.Dataflow.AssetCollisionConfig.Keys", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FChaosDeformableAssetCollisionConfigKeysTest::RunTest(const FString& Parameters)
{
	using namespace UE::Chaos::Deformable::Tests;

	const TSharedRef<UE::Dataflow::FGraph> Graph = MakeShared<UE::Dataflow::FGraph>();
	const TSharedPtr<FChaosDeformableSimulationAssetCollisionConfigNode> Node = AddNode<FChaosDeformableSimulationAssetCollisionConfigNode>(*Graph, FName("AssetCollisionConfig"));
	bool* const bUseAssetCollisions = FindMember<bool>(*Node, FName("bUseAssetCollisions"));
	float* const Stiffness = FindMember<float>(*Node, FName("AssetCollisionStiffness"));
	float* const SearchRadius = FindMember<float>(*Node, FName("AssetCollisionSearchRadius"));
	float* const RepulsionRadius = FindMember<float>(*Node, FName("AssetCollisionRepulsionRadius"));
	if (!TestNotNull(TEXT("bUseAssetCollisions member"), bUseAssetCollisions) || !TestNotNull(TEXT("AssetCollisionStiffness member"), Stiffness) ||
		!TestNotNull(TEXT("AssetCollisionSearchRadius member"), SearchRadius) || !TestNotNull(TEXT("AssetCollisionRepulsionRadius member"), RepulsionRadius))
	{
		return false;
	}
	*bUseAssetCollisions = false;
	*Stiffness = 0.3f;
	*SearchRadius = 2.f;
	*RepulsionRadius = 1.5f;

	UE::Dataflow::FContextSingle Context;
	const TArray<FManagedArrayCollection> Collections = EvaluateOutput<TArray<FManagedArrayCollection>>(Context, *Node, ConfigNodes::CollectionsName);
	if (!TestEqual(TEXT("One collection"), Collections.Num(), 1))
	{
		return false;
	}
	const ::Chaos::Softs::FCollectionPropertyConstFacade Properties = MakePropertyFacade(Collections[0]);
	TestFalse(TEXT("UseAssetCollisions"), Properties.GetValue<bool>(FName("UseAssetCollisions"), true));
	TestEqual(TEXT("AssetCollisionStiffness"), Properties.GetValue<float>(FName("AssetCollisionStiffness")), 0.3f);
	TestEqual(TEXT("AssetCollisionSearchRadius"), Properties.GetValue<float>(FName("AssetCollisionSearchRadius")), 2.f);
	TestEqual(TEXT("AssetCollisionRepulsionRadius"), Properties.GetValue<float>(FName("AssetCollisionRepulsionRadius")), 1.5f);
	TestEqual(TEXT("The removed AssetCollisionGSAllowSliding key is not written"), Properties.GetKeyNameIndex(FName("AssetCollisionGSAllowSliding")), INDEX_NONE);
	TestTrue(TEXT("Config keys are animatable by default"), Properties.IsAnimatable(FName("AssetCollisionStiffness")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChaosDeformableFleshConfigKeysTest, "ChaosDeformable.Dataflow.FleshConfig.Keys", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FChaosDeformableFleshConfigKeysTest::RunTest(const FString& Parameters)
{
	using namespace UE::Chaos::Deformable::Tests;

	const TSharedRef<UE::Dataflow::FGraph> Graph = MakeShared<UE::Dataflow::FGraph>();
	const TSharedPtr<FChaosDeformableSimulationFleshConfigNode> Node = AddNode<FChaosDeformableSimulationFleshConfigNode>(*Graph, FName("FleshConfig"));
	EDeformableTetrahedralModel* const TetrahedralModel = FindMember<EDeformableTetrahedralModel>(*Node, FName("TetrahedralModel"));
	float* const BlendedZeta = FindMember<float>(*Node, FName("BlendedZeta"));
	FDeformableMuscleActivationConfig* const MuscleActivation = FindMember<FDeformableMuscleActivationConfig>(*Node, FName("SolverMuscleActivation"));
	if (!TestNotNull(TEXT("TetrahedralModel member"), TetrahedralModel) || !TestNotNull(TEXT("BlendedZeta member"), BlendedZeta) ||
		!TestNotNull(TEXT("SolverMuscleActivation member"), MuscleActivation))
	{
		return false;
	}
	*BlendedZeta = 0.4f;
	MuscleActivation->MuscleActivationMode = EDeformableMuscleActivationMode::InverseDynamics;
	MuscleActivation->bOverrideMuscleActivationWithAnimatedCurves = true;
	MuscleActivation->bClampInverseActivationToOne = false;

	struct FCase
	{
		EDeformableTetrahedralModel Model;
		bool bUseGSNeohookean;
		bool bDoBlended;
	};
	const FCase Cases[] =
	{
		{ EDeformableTetrahedralModel::Corotated, false, false },
		{ EDeformableTetrahedralModel::BlendedCorotated, false, true },
		{ EDeformableTetrahedralModel::Neohookean, true, false },
	};
	for (const FCase& Case : Cases)
	{
		*TetrahedralModel = Case.Model;
		const FString ModelName = StaticEnum<EDeformableTetrahedralModel>()->GetNameStringByValue((int64)Case.Model);

		UE::Dataflow::FContextSingle Context;
		const FManagedArrayCollection Collection = EvaluateOutput<FManagedArrayCollection>(Context, *Node, FName("Collection"));
		const ::Chaos::Softs::FCollectionPropertyConstFacade Properties = MakePropertyFacade(Collection);
		TestTrue(FString::Printf(TEXT("%s: UseGSNeohookean"), *ModelName), Properties.GetValue<bool>(FName("UseGSNeohookean"), !Case.bUseGSNeohookean) == Case.bUseGSNeohookean);
		TestTrue(FString::Printf(TEXT("%s: DoBlended"), *ModelName), Properties.GetValue<bool>(FName("DoBlended"), !Case.bDoBlended) == Case.bDoBlended);
		TestFalse(FString::Printf(TEXT("%s: UseGSNeohookean and DoBlended are mutually exclusive"), *ModelName),
			Properties.GetValue<bool>(FName("UseGSNeohookean")) && Properties.GetValue<bool>(FName("DoBlended")));
		TestFalse(FString::Printf(TEXT("%s: UseGSNeohookean is not animatable"), *ModelName), Properties.IsAnimatable(FName("UseGSNeohookean"), true));
		TestFalse(FString::Printf(TEXT("%s: DoBlended is not animatable"), *ModelName), Properties.IsAnimatable(FName("DoBlended"), true));
		TestFalse(FString::Printf(TEXT("%s: BlendedZeta is not animatable"), *ModelName), Properties.IsAnimatable(FName("BlendedZeta"), true));
		TestTrue(FString::Printf(TEXT("%s: UseGSNeohookean is enabled"), *ModelName), Properties.IsEnabled(FName("UseGSNeohookean")));
		TestEqual(FString::Printf(TEXT("%s: BlendedZeta"), *ModelName), Properties.GetValue<float>(FName("BlendedZeta")), 0.4f);
		TestFalse(FString::Printf(TEXT("%s: DoLengthBasedMuscleActivation"), *ModelName), Properties.GetValue<bool>(FName("DoLengthBasedMuscleActivation"), true));
		TestTrue(FString::Printf(TEXT("%s: DoInverseMuscleActivation"), *ModelName), Properties.GetValue<bool>(FName("DoInverseMuscleActivation")));
		TestTrue(FString::Printf(TEXT("%s: OverrideMuscleActivationWithAnimatedCurves"), *ModelName), Properties.GetValue<bool>(FName("OverrideMuscleActivationWithAnimatedCurves")));
		TestFalse(FString::Printf(TEXT("%s: ClampInverseActivationToOne"), *ModelName), Properties.GetValue<bool>(FName("ClampInverseActivationToOne"), true));
		TestTrue(FString::Printf(TEXT("%s: muscle activation keys stay animatable"), *ModelName), Properties.IsAnimatable(FName("DoInverseMuscleActivation")));
	}
	return true;
}

#endif  // WITH_DEV_AUTOMATION_TESTS
