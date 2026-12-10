// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "DeformableEngineTestUtils.h"
#include "Chaos/PBDSphericalConstraint.h"
#include "ChaosClothAsset/ClothAsset.h"
#include "ChaosDeformable/DeformableAsset.h"
#include "ChaosDeformable/DeformableSolverLODProperties.h"
#include "ChaosDeformableBase/DeformableSimulationModelBase.h"
#include "ChaosFlesh/FleshAsset.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "Misc/Guid.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "Serialization/ObjectReader.h"
#include "Serialization/ObjectWriter.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"

namespace UE::Chaos::Deformable::Private::AssetTests
{
	/** AssetGuid is a private UPROPERTY, read it through reflection. */
	FGuid GetAssetTestGuid(const UDeformableAsset& Asset)
	{
		const FStructProperty* const Property = FindFProperty<FStructProperty>(UDeformableAsset::StaticClass(), FName("AssetGuid"));
		return Property ? *Property->ContainerPtrToValuePtr<FGuid>(&Asset) : FGuid();
	}

	int32 GetAssetTestNumRenderLODs(const UDeformableAsset& Asset)
	{
		const FSkeletalMeshRenderData* const RenderData = Asset.GetResourceForRendering();
		return RenderData ? RenderData->LODRenderData.Num() : 0;
	}

	/** Render mesh free cloth grid LODs; the cloth asset still builds one (empty) render LOD per cloth LOD. */
	TStrongObjectPtr<UChaosClothAsset> MakeAssetTestCloth(int32 NumLODs, int32 NumIterations)
	{
		using namespace UE::Chaos::Deformable::Private::EngineTestUtils;

		FClothGridParams Params;
		Params.bWithRenderMesh = false;
		TArray<TSharedRef<FManagedArrayCollection>> LODs;
		for (int32 LODIndex = 0; LODIndex < NumLODs; ++LODIndex)
		{
			const TSharedRef<FManagedArrayCollection> Collection = MakeClothGrid(Params);
			SetIntProperty(Collection, SolverLODProperties::NumIterationsName, NumIterations);
			LODs.Add(Collection);
		}
		return MakeClothAsset(LODs);
	}

	/** Asset built from a one LOD cloth (NumIterations 3) with one authored LOD collection (NumIterations 7), as held by a running simulation. */
	struct FUpdateCollectionPropertiesSetup
	{
		FUpdateCollectionPropertiesSetup()
			: Cloth(MakeAssetTestCloth(1, 3))
			, Asset(EngineTestUtils::MakeDeformableAsset({ Cloth.Get() }))
		{
			TArray<FManagedArrayCollection> Authored;
			Authored.Add(EngineTestUtils::MakePropertyCollection({ { SolverLODProperties::NumIterationsName, 7 } }));
			Asset->SetDeformableCollections(MoveTemp(Authored));
		}

		bool Initialize(FAutomationTestBase& Test)
		{
			if (!Test.TestEqual(TEXT("Simulation model count"), Asset->GetNumSimulationModels(), 1)
				|| !Test.TestEqual(TEXT("Piece collection count"), Asset->GetCollections(0).Num(), 1)
				|| !Test.TestEqual(TEXT("Deformable collection count"), Asset->GetDeformableCollections().Num(), 1))
			{
				return false;
			}
			HeldDeformableCollection = Asset->GetDeformableCollections()[0];
			HeldPieceCollection = Asset->GetCollections(0)[0];
			return true;
		}

		static TSharedRef<const FManagedArrayCollection> MakePieceUpdate(int32 NumIterations)
		{
			return MakeShared<const FManagedArrayCollection>(EngineTestUtils::MakePropertyCollection({ { SolverLODProperties::NumIterationsName, NumIterations } }));
		}

		/** A failed update must leave the held collections in place and unchanged. */
		bool TestUntouched(FAutomationTestBase& Test) const
		{
			using namespace UE::Chaos::Deformable::Private::EngineTestUtils;
			using SolverLODProperties::NumIterationsName;

			if (!Test.TestEqual(TEXT("Deformable collection count"), Asset->GetDeformableCollections().Num(), 1))
			{
				return false;
			}
			Test.TestTrue(TEXT("Deformable collection kept"), &Asset->GetDeformableCollections()[0].Get() == HeldDeformableCollection.Get());
			Test.TestTrue(TEXT("Piece collection kept"), &Asset->GetCollections(0)[0].Get() == HeldPieceCollection.Get());
			Test.TestEqual(TEXT("Held deformable NumIterations"), GetIntProperty(HeldDeformableCollection.ToSharedRef(), NumIterationsName), 7);
			Test.TestEqual(TEXT("Held piece NumIterations"), GetIntProperty(HeldPieceCollection.ToSharedRef(), NumIterationsName), 3);
			return true;
		}

		TStrongObjectPtr<UChaosClothAsset> Cloth;
		TStrongObjectPtr<UDeformableAsset> Asset;
		TSharedPtr<const FManagedArrayCollection> HeldDeformableCollection;
		TSharedPtr<const FManagedArrayCollection> HeldPieceCollection;
	};
}

// UDeformableAsset::Build merging of the source assets: pieces merged per source, LODInfo matches the merged render LOD count, zero sources give one empty LOD 0, a new AssetGuid per build

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeformableAssetBuildZeroSourcesTest, "ChaosDeformable.Asset.Build.ZeroSourcesGiveOneEmptyLOD",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDeformableAssetBuildZeroSourcesTest::RunTest(const FString& Parameters)
{
	using namespace UE::Chaos::Deformable::Private::AssetTests;
	using namespace UE::Chaos::Deformable::Private::EngineTestUtils;

	const TStrongObjectPtr<UDeformableAsset> Asset = MakeDeformableAsset({});
	TestEqual(TEXT("Simulation model count"), Asset->GetNumSimulationModels(), 0);
	TestFalse(TEXT("No valid simulation models"), Asset->HasValidSimulationModels());
	TestEqual(TEXT("Render LOD count"), GetAssetTestNumRenderLODs(*Asset), 1);
	TestEqual(TEXT("LOD count"), Asset->GetLODNum(), 1);
	TestEqual(TEXT("Solver property collection count"), Asset->GetSolverPropertyCollections().Num(), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeformableAssetBuildClothSourceTest, "ChaosDeformable.Asset.Build.ClothSourceMergesOnePiece",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDeformableAssetBuildClothSourceTest::RunTest(const FString& Parameters)
{
	using namespace UE::Chaos::Deformable::Private::AssetTests;
	using namespace UE::Chaos::Deformable::Private::EngineTestUtils;

	const TStrongObjectPtr<UChaosClothAsset> Cloth = MakeAssetTestCloth(2, 3);
	const TStrongObjectPtr<UDeformableAsset> Asset = MakeDeformableAsset({ Cloth.Get() });

	UTEST_EQUAL(TEXT("Simulation model count"), Asset->GetNumSimulationModels(), 1);
	TestTrue(TEXT("Piece is cloth"), Asset->GetAssetType(0) == EChaosDeformablePieceAssetType::Cloth);
	TestEqual(TEXT("Piece name"), Asset->GetSimulationModelName(0), Cloth->GetFName());
	TestTrue(TEXT("Piece guid"), Asset->GetAssetGuid(0) == Cloth->GetAssetGuid(0));
	TestEqual(TEXT("Piece collection count"), Asset->GetCollections(0).Num(), 2);
	UTEST_TRUE(TEXT("Piece simulation model"), Asset->GetSimulationModel(0).IsValid());
	TestEqual(TEXT("Simulation model LOD count"), Asset->GetSimulationModel(0)->GetNumLods(), 2);
	TestTrue(TEXT("Valid simulation models"), Asset->HasValidSimulationModels());
	TestTrue(TEXT("LOD 0 has simulation mesh data"), Asset->HasAnySimulationMeshData(0));
	TestTrue(TEXT("LOD 1 has simulation mesh data"), Asset->HasAnySimulationMeshData(1));
	TestFalse(TEXT("LOD 2 has no simulation mesh data"), Asset->HasAnySimulationMeshData(2));

	// The piece owns copies, not the source collections
	TestTrue(TEXT("Piece collection is a copy"), &Asset->GetCollections(0)[0].Get() != &Cloth->GetCollections(0)[0].Get());

	// The merged count follows the source's render LODs, one per cloth LOD
	TestEqual(TEXT("LODInfo matches the render data"), Asset->GetLODNum(), GetAssetTestNumRenderLODs(*Asset));
	TestEqual(TEXT("LOD count"), Asset->GetLODNum(), 2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeformableAssetBuildFleshSourceTest, "ChaosDeformable.Asset.Build.FleshSourceMergesOneFleshPiece",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDeformableAssetBuildFleshSourceTest::RunTest(const FString& Parameters)
{
	using namespace UE::Chaos::Deformable::Private::AssetTests;
	using namespace UE::Chaos::Deformable::Private::EngineTestUtils;

	const TStrongObjectPtr<UFleshAsset> Flesh(NewObject<UFleshAsset>(GetTransientPackage()));
	const TStrongObjectPtr<UDeformableAsset> Asset = MakeDeformableAsset({ Flesh.Get() });

	UTEST_EQUAL(TEXT("Simulation model count"), Asset->GetNumSimulationModels(), 1);
	TestTrue(TEXT("Piece is flesh"), Asset->GetAssetType(0) == EChaosDeformablePieceAssetType::Flesh);
	TestEqual(TEXT("Piece collection count"), Asset->GetCollections(0).Num(), 1);
	UTEST_TRUE(TEXT("Piece simulation model"), Asset->GetSimulationModel(0).IsValid());
	TestEqual(TEXT("Simulation model LOD count"), Asset->GetSimulationModel(0)->GetNumLods(), 1);
	TestEqual(TEXT("LOD count"), Asset->GetLODNum(), 1);
	TestEqual(TEXT("LODInfo matches the render data"), Asset->GetLODNum(), GetAssetTestNumRenderLODs(*Asset));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeformableAssetBuildMixedSourcesTest, "ChaosDeformable.Asset.Build.MixedSourcesKeepSourceOrder",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDeformableAssetBuildMixedSourcesTest::RunTest(const FString& Parameters)
{
	using namespace UE::Chaos::Deformable::Private::AssetTests;
	using namespace UE::Chaos::Deformable::Private::EngineTestUtils;

	const TStrongObjectPtr<UChaosClothAsset> Cloth = MakeAssetTestCloth(1, 3);
	const TStrongObjectPtr<UFleshAsset> Flesh(NewObject<UFleshAsset>(GetTransientPackage()));
	const TStrongObjectPtr<UDeformableAsset> Asset = MakeDeformableAsset({ Flesh.Get(), Cloth.Get() });

	UTEST_EQUAL(TEXT("Simulation model count"), Asset->GetNumSimulationModels(), 2);
	TestTrue(TEXT("Piece 0 is flesh"), Asset->GetAssetType(0) == EChaosDeformablePieceAssetType::Flesh);
	TestTrue(TEXT("Piece 1 is cloth"), Asset->GetAssetType(1) == EChaosDeformablePieceAssetType::Cloth);
	TestEqual(TEXT("LODInfo matches the render data"), Asset->GetLODNum(), GetAssetTestNumRenderLODs(*Asset));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeformableAssetBuildNestedDeformableTest, "ChaosDeformable.Asset.Build.NestedDeformableSourceCopiesPieces",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDeformableAssetBuildNestedDeformableTest::RunTest(const FString& Parameters)
{
	using namespace UE::Chaos::Deformable::Private::AssetTests;
	using namespace UE::Chaos::Deformable::Private::EngineTestUtils;

	const TStrongObjectPtr<UChaosClothAsset> Cloth = MakeAssetTestCloth(2, 3);
	const TStrongObjectPtr<UDeformableAsset> Inner = MakeDeformableAsset({ Cloth.Get() });
	const TStrongObjectPtr<UDeformableAsset> Outer = MakeDeformableAsset({ Inner.Get() });

	UTEST_EQUAL(TEXT("Simulation model count"), Outer->GetNumSimulationModels(), 1);
	TestTrue(TEXT("Piece is cloth"), Outer->GetAssetType(0) == EChaosDeformablePieceAssetType::Cloth);
	TestTrue(TEXT("Piece guid"), Outer->GetAssetGuid(0) == Inner->GetAssetGuid(0));
	TestTrue(TEXT("Simulation model is a copy"), Outer->GetSimulationModel(0).Get() != Inner->GetSimulationModel(0).Get());
	TestEqual(TEXT("LODInfo matches the render data"), Outer->GetLODNum(), GetAssetTestNumRenderLODs(*Outer));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeformableAssetBuildRebuildGuidTest, "ChaosDeformable.Asset.Build.RebuildReplacesPiecesAndGuid",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDeformableAssetBuildRebuildGuidTest::RunTest(const FString& Parameters)
{
	using namespace UE::Chaos::Deformable::Private::AssetTests;
	using namespace UE::Chaos::Deformable::Private::EngineTestUtils;

	const TStrongObjectPtr<UChaosClothAsset> Cloth = MakeAssetTestCloth(1, 3);
	const TStrongObjectPtr<UDeformableAsset> Asset = MakeDeformableAsset({ Cloth.Get() });
	const FGuid FirstGuid = GetAssetTestGuid(*Asset);
	TestTrue(TEXT("First guid is valid"), FirstGuid.IsValid());
	TestEqual(TEXT("Simulation model count"), Asset->GetNumSimulationModels(), 1);

	Asset->Build({});
	const FGuid SecondGuid = GetAssetTestGuid(*Asset);
	TestTrue(TEXT("Second guid is valid"), SecondGuid.IsValid());
	TestTrue(TEXT("Rebuild changes the guid"), SecondGuid != FirstGuid);
	TestEqual(TEXT("Simulation model count after the empty rebuild"), Asset->GetNumSimulationModels(), 0);
	TestEqual(TEXT("LOD count after the empty rebuild"), Asset->GetLODNum(), 1);

	// Same sources, still a new guid
	const TArray<TObjectPtr<UObject>> Sources = { Cloth.Get() };
	Asset->Build(Sources);
	const FGuid ThirdGuid = GetAssetTestGuid(*Asset);
	Asset->Build(Sources);
	TestTrue(TEXT("Same sources rebuild changes the guid"), GetAssetTestGuid(*Asset) != ThirdGuid);
	return true;
}

// UDeformableAsset::IsValidLODIndex requires both a LODInfo entry and a render data LOD
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeformableAssetIsValidLODIndexTest, "ChaosDeformable.Asset.IsValidLODIndex",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDeformableAssetIsValidLODIndexTest::RunTest(const FString& Parameters)
{
	using namespace UE::Chaos::Deformable::Private::EngineTestUtils;

	const TStrongObjectPtr<UDeformableAsset> Unbuilt(NewObject<UDeformableAsset>(GetTransientPackage()));
	TestFalse(TEXT("Unbuilt LOD 0"), Unbuilt->IsValidLODIndex(0));

	// LODInfo without render data
	SetNumLODInfos(*Unbuilt, 1);
	TestFalse(TEXT("Unbuilt LOD 0 with a LODInfo"), Unbuilt->IsValidLODIndex(0));

	const TStrongObjectPtr<UDeformableAsset> Built = MakeDeformableAsset({});
	TestTrue(TEXT("Built LOD 0"), Built->IsValidLODIndex(0));
	TestFalse(TEXT("Built LOD 1"), Built->IsValidLODIndex(1));
	TestFalse(TEXT("Built INDEX_NONE"), Built->IsValidLODIndex(INDEX_NONE));

	// LODInfo sized past the single render LOD
	SetNumLODInfos(*Built, 2);
	TestTrue(TEXT("Built LOD 0 with two LODInfos"), Built->IsValidLODIndex(0));
	TestFalse(TEXT("Built LOD 1 with two LODInfos"), Built->IsValidLODIndex(1));
	return true;
}

// UDeformableAsset::UpdateCollectionProperties: any layout mismatch returns false before consuming input; a match replaces the collections without mutating the shared originals and re-resolves the solver collections

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeformableAssetUpdateDeformableCountMismatchTest, "ChaosDeformable.Asset.UpdateCollectionProperties.DeformableCountMismatchFails",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDeformableAssetUpdateDeformableCountMismatchTest::RunTest(const FString& Parameters)
{
	using namespace UE::Chaos::Deformable::Private::AssetTests;
	using namespace UE::Chaos::Deformable::Private::EngineTestUtils;
	using UE::Chaos::Deformable::SolverLODProperties::NumIterationsName;

	FUpdateCollectionPropertiesSetup Setup;
	if (!Setup.Initialize(*this))
	{
		return false;
	}

	TArray<FManagedArrayCollection> Deformable;
	Deformable.Add(MakePropertyCollection({ { NumIterationsName, 99 } }));
	Deformable.Add(MakePropertyCollection({ { NumIterationsName, 99 } }));
	TArray<TArray<TSharedRef<const FManagedArrayCollection>>> Pieces;
	Pieces.Add({ FUpdateCollectionPropertiesSetup::MakePieceUpdate(99) });
	TestFalse(TEXT("Update fails"), Setup.Asset->UpdateCollectionProperties(MoveTemp(Deformable), Pieces));
	return Setup.TestUntouched(*this);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeformableAssetUpdatePieceCountMismatchTest, "ChaosDeformable.Asset.UpdateCollectionProperties.PieceCountMismatchFails",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDeformableAssetUpdatePieceCountMismatchTest::RunTest(const FString& Parameters)
{
	using namespace UE::Chaos::Deformable::Private::AssetTests;
	using namespace UE::Chaos::Deformable::Private::EngineTestUtils;
	using UE::Chaos::Deformable::SolverLODProperties::NumIterationsName;

	FUpdateCollectionPropertiesSetup Setup;
	if (!Setup.Initialize(*this))
	{
		return false;
	}

	TArray<FManagedArrayCollection> Deformable;
	Deformable.Add(MakePropertyCollection({ { NumIterationsName, 99 } }));
	const TArray<TArray<TSharedRef<const FManagedArrayCollection>>> Pieces;
	TestFalse(TEXT("Update fails"), Setup.Asset->UpdateCollectionProperties(MoveTemp(Deformable), Pieces));
	return Setup.TestUntouched(*this);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeformableAssetUpdatePieceLODCountMismatchTest, "ChaosDeformable.Asset.UpdateCollectionProperties.PieceLODCountMismatchFailsBeforeConsumingInput",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDeformableAssetUpdatePieceLODCountMismatchTest::RunTest(const FString& Parameters)
{
	using namespace UE::Chaos::Deformable::Private::AssetTests;
	using namespace UE::Chaos::Deformable::Private::EngineTestUtils;
	using UE::Chaos::Deformable::SolverLODProperties::NumIterationsName;

	FUpdateCollectionPropertiesSetup Setup;
	if (!Setup.Initialize(*this))
	{
		return false;
	}

	TArray<FManagedArrayCollection> Deformable;
	Deformable.Add(MakePropertyCollection({ { NumIterationsName, 99 } }));
	TArray<TArray<TSharedRef<const FManagedArrayCollection>>> Pieces;
	Pieces.Add({ FUpdateCollectionPropertiesSetup::MakePieceUpdate(99), FUpdateCollectionPropertiesSetup::MakePieceUpdate(99) });
	TestFalse(TEXT("Update fails"), Setup.Asset->UpdateCollectionProperties(MoveTemp(Deformable), Pieces));
	return Setup.TestUntouched(*this);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeformableAssetUpdateMatchingLayoutTest, "ChaosDeformable.Asset.UpdateCollectionProperties.MatchingLayoutReplacesWithoutMutatingShared",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDeformableAssetUpdateMatchingLayoutTest::RunTest(const FString& Parameters)
{
	using namespace UE::Chaos::Deformable::Private::AssetTests;
	using namespace UE::Chaos::Deformable::Private::EngineTestUtils;
	using UE::Chaos::Deformable::SolverLODProperties::NumIterationsName;

	FUpdateCollectionPropertiesSetup Setup;
	if (!Setup.Initialize(*this))
	{
		return false;
	}
	UDeformableAsset& Asset = *Setup.Asset;

	TArray<FManagedArrayCollection> Deformable;
	Deformable.Add(MakePropertyCollection({ { NumIterationsName, 8 } }));
	TArray<TArray<TSharedRef<const FManagedArrayCollection>>> Pieces;
	Pieces.Add({ FUpdateCollectionPropertiesSetup::MakePieceUpdate(11) });
	TestTrue(TEXT("Update succeeds"), Asset.UpdateCollectionProperties(MoveTemp(Deformable), Pieces));

	const TSharedRef<const FManagedArrayCollection>& NewPieceCollection = Asset.GetCollections(0)[0];
	TestTrue(TEXT("Piece collection replaced"), &NewPieceCollection.Get() != Setup.HeldPieceCollection.Get());
	TestEqual(TEXT("New piece NumIterations"), GetIntProperty(NewPieceCollection, NumIterationsName), 11);
	// Only existing keys are updated, the cloth keys are kept
	TestTrue(TEXT("Cloth keys kept"), HasProperty(NewPieceCollection, ::Chaos::Softs::FPBDSphericalConstraint::MaxDistanceName));

	TestEqual(TEXT("New deformable NumIterations"), GetIntProperty(Asset.GetDeformableCollections()[0], NumIterationsName), 8);

	// The held originals and the source cloth asset are unchanged
	TestEqual(TEXT("Held piece NumIterations"), GetIntProperty(Setup.HeldPieceCollection.ToSharedRef(), NumIterationsName), 3);
	TestEqual(TEXT("Held deformable NumIterations"), GetIntProperty(Setup.HeldDeformableCollection.ToSharedRef(), NumIterationsName), 7);
	TestEqual(TEXT("Source cloth NumIterations"), GetIntProperty(Setup.Cloth->GetCollections(0)[0], NumIterationsName), 3);

	// Re-resolved: the authored entry wins over the piece
	const TArray<TSharedRef<const FManagedArrayCollection>>& Resolved = Asset.GetSolverPropertyCollections();
	UTEST_EQUAL(TEXT("Resolved LOD count"), Resolved.Num(), 1);
	TestEqual(TEXT("Resolved NumIterations"), GetIntProperty(Resolved[0], NumIterationsName), 8);
	return true;
}

// UDeformableAsset::Serialize round trip and FChaosDeformablePiece copy semantics

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeformableAssetSerializationRoundTripTest, "ChaosDeformable.Asset.Serialization.ObjectRoundTripKeepsCollections",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDeformableAssetSerializationRoundTripTest::RunTest(const FString& Parameters)
{
	using namespace UE::Chaos::Deformable::Private::AssetTests;
	using namespace UE::Chaos::Deformable::Private::EngineTestUtils;
	using UE::Chaos::Deformable::SolverLODProperties::NumIterationsName;

	const TStrongObjectPtr<UChaosClothAsset> Cloth = MakeAssetTestCloth(2, 3);
	const TStrongObjectPtr<UDeformableAsset> Source = MakeDeformableAsset({ Cloth.Get() });
	{
		TArray<FManagedArrayCollection> Authored;
		Authored.Add(MakePropertyCollection({ { NumIterationsName, 7 } }));
		Authored.Add(MakePropertyCollection({ { NumIterationsName, 8 } }));
		Source->SetDeformableCollections(MoveTemp(Authored));
	}

	TArray<uint8> Bytes;
	FObjectWriter Writer(Bytes);
	Source->Serialize(Writer);
	UTEST_FALSE(TEXT("Writer error"), Writer.IsError());

	const TStrongObjectPtr<UDeformableAsset> Target(NewObject<UDeformableAsset>(GetTransientPackage()));
	FObjectReader Reader(Bytes);
	// The memory reader carries no version header
	Reader.SetCustomVersions(Writer.GetCustomVersions());
	Target->Serialize(Reader);
	UTEST_FALSE(TEXT("Reader error"), Reader.IsError());
	TestEqual(TEXT("All bytes read"), Reader.Tell(), (int64)Bytes.Num());

	UTEST_EQUAL(TEXT("Deformable collection count"), Target->GetDeformableCollections().Num(), 2);
	TestEqual(TEXT("Deformable LOD 0 NumIterations"), GetIntProperty(Target->GetDeformableCollections()[0], NumIterationsName), 7);
	TestEqual(TEXT("Deformable LOD 1 NumIterations"), GetIntProperty(Target->GetDeformableCollections()[1], NumIterationsName), 8);
	TestEqual(TEXT("Cross piece collection count"), Target->GetCrossPieceCollections().Num(), Source->GetCrossPieceCollections().Num());

	UTEST_EQUAL(TEXT("Simulation model count"), Target->GetNumSimulationModels(), 1);
	TestEqual(TEXT("Piece name"), Target->GetSimulationModelName(0), Source->GetSimulationModelName(0));
	TestTrue(TEXT("Piece guid"), Target->GetAssetGuid(0) == Source->GetAssetGuid(0));
	TestTrue(TEXT("Piece is cloth"), Target->GetAssetType(0) == EChaosDeformablePieceAssetType::Cloth);
	UTEST_EQUAL(TEXT("Piece collection count"), Target->GetCollections(0).Num(), 2);
	TestEqual(TEXT("Piece LOD 0 NumIterations"), GetIntProperty(Target->GetCollections(0)[0], NumIterationsName), 3);
	TestEqual(TEXT("Simulation model LOD count"), Target->GetSimulationModel(0)->GetNumLods(), 2);
	TestEqual(TEXT("Simulation model vertex count"), Target->GetSimulationModel(0)->GetNumVertices(0), Source->GetSimulationModel(0)->GetNumVertices(0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeformableAssetPieceCopyTest, "ChaosDeformable.Asset.Serialization.PieceCopyDeepCopiesSimulationModel",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDeformableAssetPieceCopyTest::RunTest(const FString& Parameters)
{
	using namespace UE::Chaos::Deformable::Private::EngineTestUtils;
	using UE::Chaos::Deformable::SolverLODProperties::NumIterationsName;

	FChaosDeformableSimulationModelBase Model;
	Model.DeformableSimulationLodModels.SetNum(2);
	Model.UsedBoneNames.Add(FName("Root"));
	const TArray<TSharedRef<const FManagedArrayCollection>> Collections = { MakeShared<const FManagedArrayCollection>(MakePropertyCollection({ { NumIterationsName, 3 } })) };

	const FChaosDeformablePiece Original(FName("Piece"), FGuid::NewGuid(), nullptr, Model, Collections, EChaosDeformablePieceAssetType::Cloth);
	UTEST_EQUAL(TEXT("Original LOD count"), Original.SimulationModel->GetNumLods(), 2);

	FChaosDeformablePiece Copy(Original);
	TestTrue(TEXT("Copy owns its simulation model"), &Copy.SimulationModel.Get() != &Original.SimulationModel.Get());
	TestTrue(TEXT("Copy type"), Copy.Type == Original.Type);
	TestTrue(TEXT("Copy guid"), Copy.AssetGuid == Original.AssetGuid);
	UTEST_EQUAL(TEXT("Copy collection count"), Copy.Collections.Num(), 1);
	TestTrue(TEXT("Copy owns its collections"), &Copy.Collections[0].Get() != &Original.Collections[0].Get());

	Copy.SimulationModel->UsedBoneNames.Add(FName("Extra"));
	Copy.SimulationModel->DeformableSimulationLodModels.SetNum(3);
	TestEqual(TEXT("Original bone names unchanged"), Original.SimulationModel->UsedBoneNames.Num(), 1);
	TestEqual(TEXT("Original LOD count unchanged"), Original.SimulationModel->GetNumLods(), 2);

	FChaosDeformablePiece Assigned;
	Assigned = Original;
	TestTrue(TEXT("Assigned owns its simulation model"), &Assigned.SimulationModel.Get() != &Original.SimulationModel.Get());
	Assigned.SimulationModel->UsedBoneNames.Reset();
	TestEqual(TEXT("Original bone names unchanged by the assigned copy"), Original.SimulationModel->UsedBoneNames.Num(), 1);
	TestTrue(TEXT("Assigned type"), Assigned.Type == EChaosDeformablePieceAssetType::Cloth);
	return true;
}

#endif  // WITH_DEV_AUTOMATION_TESTS
