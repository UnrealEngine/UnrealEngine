// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "Tests/ChaosDeformableDataflowNodesTestUtils.h"
#include "ChaosDeformable/DeformableAsset.h"
#include "ChaosDeformable/DeformableSolverLODProperties.h"
#include "Dataflow/DataflowTerminalNode.h"
#include "DataflowNodes/ChaosDeformableSimulationSolverConfigNode.h"
#include "DataflowNodes/DeformableAssetAnyType.h"
#include "DataflowNodes/DeformableAssetTerminalNode.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"

namespace UE::Chaos::Deformable::Tests::TerminalNode
{
	constexpr float PlaneSize = 10.f;
	const FName NonAnimatableKey("TestNonAnimatable");

	/** The per-build guid (UDeformableAsset::AssetGuid, private) which Build regenerates and the properties-only update keeps. */
	FGuid GetBuildGuid(const UDeformableAsset& Asset)
	{
		const FProperty* const Property = UDeformableAsset::StaticClass()->FindPropertyByName(FName("AssetGuid"));
		const FGuid* const Guid = Property ? Property->ContainerPtrToValuePtr<FGuid>(&Asset) : nullptr;
		return Guid ? *Guid : FGuid();
	}

	UChaosClothAsset* MakePlaneClothAsset(const FVector3f& Origin, const TSet<int32>* SimVertexSelection = nullptr)
	{
		return MakeClothAsset({ MakePlaneClothCollection(Origin, PlaneSize, SimVertexSelection) });
	}

	/** Solver config node wired into a deformable terminal whose first asset pin holds the specified input asset. */
	struct FFixture
	{
		TSharedRef<UE::Dataflow::FGraph> Graph = MakeShared<UE::Dataflow::FGraph>();
		TSharedPtr<FChaosDeformableSimulationSolverConfigNode> SolverNode;
		TSharedPtr<FDeformableAssetTerminalNode> TerminalNode;
		TArray<FChaosDeformableSolverConfigLODEntry>* LODConfigs = nullptr;
		UDeformableAsset* DeformableAsset = nullptr;

		bool Init(const FDeformableSupportedAssetOrArrayType& InputAsset)
		{
			SolverNode = AddNode<FChaosDeformableSimulationSolverConfigNode>(*Graph, FName("SolverConfig"));
			TerminalNode = AddNode<FDeformableAssetTerminalNode>(*Graph, FName("DeformableTerminal"));
			LODConfigs = FindMember<TArray<FChaosDeformableSolverConfigLODEntry>>(*SolverNode, FName("LODConfigs"));
			FDataflowOutput* const SolverOutput = SolverNode->FindOutput(FName("Collections"));
			FDataflowInput* const TerminalInput = TerminalNode->FindInput(FName("DeformableCollections"));
			if (!LODConfigs || !SolverOutput || !TerminalInput || !TerminalNode->Assets.Num())
			{
				return false;
			}
			// A connected upstream fills the context cache, which the terminal's checksum validity depends on
			Graph->Connect(SolverOutput, TerminalInput);
			TerminalNode->Assets[0].Value = InputAsset;
			DeformableAsset = NewObject<UDeformableAsset>(GetTransientPackage(), NAME_None, RF_Transient);
			return true;
		}

		FGuid SetAssetValue(UE::Dataflow::FContext& Context) const
		{
			static_cast<const FDataflowTerminalNode&>(*TerminalNode).SetAssetValue(DeformableAsset, Context);
			return GetBuildGuid(*DeformableAsset);
		}

		/** Mimic an edit in the node details: mark the solver node dirty so the context re-evaluates it. */
		void InvalidateSolver() const
		{
			SolverNode->Invalidate();
		}

		int32 GetDeformableCollectionsNumIterations() const
		{
			const TArray<TSharedRef<const FManagedArrayCollection>>& Collections = DeformableAsset->GetDeformableCollections();
			return Collections.Num() ? MakePropertyFacade(*Collections[0]).GetValue<int32>(UE::Chaos::Deformable::SolverLODProperties::NumIterationsName, INDEX_NONE) : INDEX_NONE;
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeformableAssetTerminalAnimatableEditTest, "ChaosDeformable.Dataflow.DeformableAssetTerminal.AnimatableEditKeepsAsset", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDeformableAssetTerminalAnimatableEditTest::RunTest(const FString& Parameters)
{
	using namespace UE::Chaos::Deformable::Tests;
	using namespace UE::Chaos::Deformable::Tests::TerminalNode;

	UChaosClothAsset* const ClothAsset = MakePlaneClothAsset(FVector3f::ZeroVector);
	FFixture Fixture;
	if (!TestTrue(TEXT("Fixture"), Fixture.Init(FDeformableSupportedAssetOrArrayType(TObjectPtr<UChaosClothAsset>(ClothAsset)))))
	{
		return false;
	}

	UE::Dataflow::FContextSingle Context;
	const FGuid BuildGuid = Fixture.SetAssetValue(Context);
	TestTrue(TEXT("The first evaluation builds the asset"), BuildGuid.IsValid());
	TestEqual(TEXT("The built asset has the cloth piece"), Fixture.DeformableAsset->GetNumSimulationModels(), 1);
	TestFalse(TEXT("The upstream evaluation filled the context"), Context.IsEmpty());

	// Animatable value change: properties-only update, no rebuild
	(*Fixture.LODConfigs)[0].NumIterations = 4;
	Fixture.InvalidateSolver();
	TestTrue(TEXT("An animatable property edit keeps the build guid"), Fixture.SetAssetValue(Context) == BuildGuid);
	TestEqual(TEXT("The animatable edit reaches the asset collections"), Fixture.GetDeformableCollectionsNumIterations(), 4);

	// LOD count change: full rebuild
	FChaosDeformableSolverConfigLODEntry& LOD1Entry = Fixture.LODConfigs->AddDefaulted_GetRef();
	LOD1Entry.LODIndex = 1;
	Fixture.InvalidateSolver();
	const FGuid LODCountGuid = Fixture.SetAssetValue(Context);
	TestTrue(TEXT("A LOD count change rebuilds the asset"), LODCountGuid != BuildGuid);
	TestEqual(TEXT("The rebuilt asset has the new LOD count"), Fixture.DeformableAsset->GetDeformableCollections().Num(), 2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeformableAssetTerminalNonAnimatableEditTest, "ChaosDeformable.Dataflow.DeformableAssetTerminal.NonAnimatableEditRebuilds", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDeformableAssetTerminalNonAnimatableEditTest::RunTest(const FString& Parameters)
{
	using namespace UE::Chaos::Deformable::Tests;
	using namespace UE::Chaos::Deformable::Tests::TerminalNode;

	UChaosClothAsset* const ClothAsset = MakePlaneClothAsset(FVector3f::ZeroVector);
	FFixture Fixture;
	if (!TestTrue(TEXT("Fixture"), Fixture.Init(FDeformableSupportedAssetOrArrayType(TObjectPtr<UChaosClothAsset>(ClothAsset)))))
	{
		return false;
	}
	// The solver config only writes animatable keys, so a non-animatable key is fed through its upstream input
	Fixture.SolverNode->Collections.SetNum(1);
	AddTestProperty(Fixture.SolverNode->Collections[0], NonAnimatableKey, 1.f, /*bAnimatable =*/ false);

	UE::Dataflow::FContextSingle Context;
	const FGuid BuildGuid = Fixture.SetAssetValue(Context);
	TestTrue(TEXT("The first evaluation builds the asset"), BuildGuid.IsValid());

	AddTestProperty(Fixture.SolverNode->Collections[0], NonAnimatableKey, 2.f, /*bAnimatable =*/ false);
	Fixture.InvalidateSolver();
	const FGuid NonAnimatableGuid = Fixture.SetAssetValue(Context);
	TestTrue(TEXT("A non-animatable property edit rebuilds the asset"), NonAnimatableGuid != BuildGuid);

	// Control: the properties-only path is otherwise reachable with this input
	(*Fixture.LODConfigs)[0].NumIterations = 3;
	Fixture.InvalidateSolver();
	TestTrue(TEXT("An animatable edit after the rebuild keeps the build guid"), Fixture.SetAssetValue(Context) == NonAnimatableGuid);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeformableAssetTerminalGeometryEditTest, "ChaosDeformable.Dataflow.DeformableAssetTerminal.GeometryAndSelectionEditRebuilds", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDeformableAssetTerminalGeometryEditTest::RunTest(const FString& Parameters)
{
	using namespace UE::Chaos::Deformable::Tests;
	using namespace UE::Chaos::Deformable::Tests::TerminalNode;

	UChaosClothAsset* const ClothAsset = MakePlaneClothAsset(FVector3f::ZeroVector);
	FFixture Fixture;
	if (!TestTrue(TEXT("Fixture"), Fixture.Init(FDeformableSupportedAssetOrArrayType(TObjectPtr<UChaosClothAsset>(ClothAsset)))))
	{
		return false;
	}

	UE::Dataflow::FContextSingle Context;
	const FGuid BuildGuid = Fixture.SetAssetValue(Context);
	TestTrue(TEXT("Control: an evaluation without any change keeps the build guid"), Fixture.SetAssetValue(Context) == BuildGuid);

	// Same cloth asset object, moved geometry
	ClothAsset->Build({ MakePlaneClothCollection(FVector3f(0.f, 0.f, 5.f), PlaneSize) });
	const FGuid GeometryGuid = Fixture.SetAssetValue(Context);
	TestTrue(TEXT("A geometry change rebuilds the asset"), GeometryGuid != BuildGuid);

	// Same geometry, new sim vertex selection
	const TSet<int32> Selection = { 0, 1 };
	ClothAsset->Build({ MakePlaneClothCollection(FVector3f(0.f, 0.f, 5.f), PlaneSize, &Selection) });
	const FGuid SelectionGuid = Fixture.SetAssetValue(Context);
	TestTrue(TEXT("A selection change rebuilds the asset"), SelectionGuid != GeometryGuid);
	TestTrue(TEXT("Control: an evaluation without any change keeps the build guid"), Fixture.SetAssetValue(Context) == SelectionGuid);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeformableAssetTerminalInvalidateChecksumTest, "ChaosDeformable.Dataflow.DeformableAssetTerminal.RefreshAndContextResetRebuild", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDeformableAssetTerminalInvalidateChecksumTest::RunTest(const FString& Parameters)
{
	using namespace UE::Chaos::Deformable::Tests;
	using namespace UE::Chaos::Deformable::Tests::TerminalNode;

	UChaosClothAsset* const ClothAsset = MakePlaneClothAsset(FVector3f::ZeroVector);
	FFixture Fixture;
	if (!TestTrue(TEXT("Fixture"), Fixture.Init(FDeformableSupportedAssetOrArrayType(TObjectPtr<UChaosClothAsset>(ClothAsset)))))
	{
		return false;
	}

	UE::Dataflow::FContextSingle Context;
	const FGuid BuildGuid = Fixture.SetAssetValue(Context);

	Fixture.TerminalNode->Refresh.Execute(Context);
	const FGuid RefreshGuid = Fixture.SetAssetValue(Context);
	TestTrue(TEXT("Refresh invalidates the checksum and rebuilds the asset"), RefreshGuid != BuildGuid);

	UE::Dataflow::FContextSingle ResetContext;
	const FGuid ResetGuid = Fixture.SetAssetValue(ResetContext);
	TestTrue(TEXT("An empty context invalidates the checksum and rebuilds the asset"), ResetGuid != RefreshGuid);
	TestTrue(TEXT("Control: the refilled context keeps the build guid"), Fixture.SetAssetValue(ResetContext) == ResetGuid);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeformableAssetTerminalNonClothInputTest, "ChaosDeformable.Dataflow.DeformableAssetTerminal.NonClothInputsAlwaysRebuild", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDeformableAssetTerminalNonClothInputTest::RunTest(const FString& Parameters)
{
	using namespace UE::Chaos::Deformable::Tests;
	using namespace UE::Chaos::Deformable::Tests::TerminalNode;

	UChaosClothAsset* const ClothAsset = MakePlaneClothAsset(FVector3f::ZeroVector);
	FFixture SourceFixture;
	if (!TestTrue(TEXT("Source fixture"), SourceFixture.Init(FDeformableSupportedAssetOrArrayType(TObjectPtr<UChaosClothAsset>(ClothAsset)))))
	{
		return false;
	}
	UE::Dataflow::FContextSingle SourceContext;
	SourceFixture.SetAssetValue(SourceContext);

	// Nested deformable input, like flesh inputs, isn't covered by the cloth checksum
	FFixture Fixture;
	if (!TestTrue(TEXT("Fixture"), Fixture.Init(FDeformableSupportedAssetOrArrayType(TObjectPtr<UDeformableAsset>(SourceFixture.DeformableAsset)))))
	{
		return false;
	}
	UE::Dataflow::FContextSingle Context;
	const FGuid BuildGuid = Fixture.SetAssetValue(Context);
	TestFalse(TEXT("The upstream evaluation filled the context"), Context.IsEmpty());
	TestTrue(TEXT("A non-cloth input rebuilds on every evaluation"), Fixture.SetAssetValue(Context) != BuildGuid);
	return true;
}

#endif  // WITH_DEV_AUTOMATION_TESTS
