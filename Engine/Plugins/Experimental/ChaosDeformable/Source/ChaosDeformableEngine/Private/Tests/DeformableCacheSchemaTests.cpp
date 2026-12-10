// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "DeformableEngineTestUtils.h"
#include "Chaos/CollectionPropertyFacade.h"
#include "Chaos/ChaosCache.h"
#include "ChaosClothAsset/ClothAsset.h"
#include "ChaosClothAsset/ClothSimulationMesh.h"
#include "ChaosDeformable/DeformableAsset.h"
#include "ChaosDeformable/DeformableCacheSchema.h"
#include "ChaosDeformableBase/DeformableCacheFrame.h"
#include "ChaosDeformableBase/DeformableSimulationModelBase.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableSimulationCloth.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableSimulationConfig.h"
#include "ChaosUnifiedDeformableSolver/ChaosUnifiedDeformableSolver.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "Math/Matrix.h"
#include "Math/Transform.h"
#include "Templates/UniquePtr.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

namespace UE::Chaos::Deformable::Private::CacheSchemaTests
{
	/** Cloth asset simulation mesh posed at identity, standing in for the proxy's input buffer driven mesh. */
	class FCacheSchemaTestMesh final : public ::UE::Chaos::ClothAsset::FClothSimulationMesh
	{
	public:
		FCacheSchemaTestMesh(const FChaosDeformableSimulationModelBase& InModel, const TArray<TSharedRef<const FManagedArrayCollection>>& InCollections, int32 NumBones)
			: FClothSimulationMesh(InModel, InCollections, TEXT("CacheSchemaTestMesh"))
		{
			BoneTransforms.Init(FTransform::Identity, NumBones);
			RefToLocalMatrices.Init(FMatrix44f::Identity, NumBones);
		}

		virtual int32 GetLODIndex() const override { return 0; }
		virtual const TArray<FTransform>& GetBoneTransforms() const override { return BoneTransforms; }
		virtual const FTransform& GetComponentToWorldTransform() const override { return FTransform::Identity; }
		virtual const TArray<FMatrix44f>& GetRefToLocalMatrices() const override { return RefToLocalMatrices; }

	private:
		TArray<FTransform> BoneTransforms;
		TArray<FMatrix44f> RefToLocalMatrices;
	};

	/** Solver owning one-LOD cloth grid deformables built from transient deformable assets; deformables leave the solver before anything is destroyed. */
	class FCacheSchemaTestSolverScene
	{
	public:
		FCacheSchemaTestSolverScene()
		{
			// The solver keys are protected on FUnifiedDeformableSolver, so they stay literal
			const TSharedRef<FManagedArrayCollection> SolverCollection = MakeShared<FManagedArrayCollection>();
			::Chaos::Softs::FCollectionPropertyMutableFacade Properties(SolverCollection);
			Properties.DefineSchema();
			Properties.AddValue(FName("NumIterations"), 1);
			Properties.AddValue(FName("MaxNumIterations"), 1);
			Properties.AddValue(FName("NumSubsteps"), 1);
			SolverCollections.Add(SolverCollection);
			SolverConfig = MakeUnique<::Chaos::FDeformableSimulationConfig>(SolverCollections);
			Solver = MakeUnique<::Chaos::Softs::FUnifiedDeformableSolver>(SolverConfig.Get());
		}

		~FCacheSchemaTestSolverScene()
		{
			Solver->RemoveDeformables();
			Solver.Reset();
			Cloths.Reset();
			ClothConfigs.Reset();
			Meshes.Reset();
		}

		FCacheSchemaTestSolverScene(const FCacheSchemaTestSolverScene&) = delete;
		FCacheSchemaTestSolverScene& operator=(const FCacheSchemaTestSolverScene&) = delete;

		::Chaos::Softs::FUnifiedDeformableSolver& GetSolver() const { return *Solver; }

		/** Add a NumPerSide x NumPerSide cloth grid deformable to the solver. */
		const ::Chaos::FDeformableSimulationCloth* AddCloth(FAutomationTestBase& Test, int32 NumPerSide, uint32 GroupId)
		{
			EngineTestUtils::FClothGridParams Params;
			Params.NumPerSide = NumPerSide;
			const TStrongObjectPtr<UChaosClothAsset>& Cloth = ClothAssets.Add_GetRef(EngineTestUtils::MakeClothGridAsset(1, Params));
			const TStrongObjectPtr<UDeformableAsset>& Asset = Assets.Add_GetRef(EngineTestUtils::MakeDeformableAsset({ Cloth.Get() }));
			if (!Test.TestEqual(TEXT("Simulation model count"), Asset->GetNumSimulationModels(), 1)
				|| !Test.TestTrue(TEXT("Simulation model"), Asset->GetSimulationModel(0).IsValid()))
			{
				return nullptr;
			}
			const TSharedPtr<const FChaosDeformableSimulationModelBase>& Model = Models.Add_GetRef(Asset->GetSimulationModel(0));
			const TArray<TSharedRef<const FManagedArrayCollection>>& Collections = Asset->GetCollections(0);

			::UE::Chaos::ClothAsset::FClothSimulationMesh* const Mesh = Meshes.Add_GetRef(
				MakeUnique<FCacheSchemaTestMesh>(*Model, Collections, FMath::Max(1, Asset->GetRefSkeleton().GetNum()))).Get();
			TArray<TSharedPtr<const FManagedArrayCollection>> ConfigCollections;
			for (const TSharedRef<const FManagedArrayCollection>& Collection : Collections)
			{
				ConfigCollections.Add(Collection);
			}
			::Chaos::FDeformableSimulationConfig* const Config = ClothConfigs.Add_GetRef(MakeUnique<::Chaos::FDeformableSimulationConfig>(ConfigCollections)).Get();
			::Chaos::FDeformableSimulationCloth* const Deformable = Cloths.Add_GetRef(
				MakeUnique<::Chaos::FDeformableSimulationCloth>(Config, Mesh, TArray<::Chaos::FDeformableSimulationCollider*>(), GroupId)).Get();
			Solver->AddDeformable(Deformable);
			return Deformable;
		}

	private:
		TArray<TSharedPtr<const FManagedArrayCollection>> SolverCollections;
		TUniquePtr<::Chaos::FDeformableSimulationConfig> SolverConfig;
		TUniquePtr<::Chaos::Softs::FUnifiedDeformableSolver> Solver;
		TArray<TStrongObjectPtr<UChaosClothAsset>> ClothAssets;
		TArray<TStrongObjectPtr<UDeformableAsset>> Assets;  // Own the piece collections the meshes reference
		TArray<TSharedPtr<const FChaosDeformableSimulationModelBase>> Models;
		TArray<TUniquePtr<::UE::Chaos::ClothAsset::FClothSimulationMesh>> Meshes;
		TArray<TUniquePtr<::Chaos::FDeformableSimulationConfig>> ClothConfigs;
		TArray<TUniquePtr<::Chaos::FDeformableSimulationCloth>> Cloths;
	};
}

// Chaos::FDeformableCacheSchema playback validity, reference transform lookup and particle range layout

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeformableCacheSchemaValidForPlaybackTest, "ChaosDeformable.Cache.Schema.CacheIsValidForPlaybackRequiresChannelCurves",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDeformableCacheSchemaValidForPlaybackTest::RunTest(const FString& Parameters)
{
	using ::Chaos::FDeformableCacheSchema;

	TestFalse(TEXT("Null cache"), FDeformableCacheSchema::CacheIsValidForPlayback(nullptr));

	const TStrongObjectPtr<UChaosCache> Cache(NewObject<UChaosCache>(GetTransientPackage()));
	TestFalse(TEXT("Cache without channel curves"), FDeformableCacheSchema::CacheIsValidForPlayback(Cache.Get()));

	Cache->ChannelCurveToParticle.Add(0);
	TestTrue(TEXT("Cache with a channel curve"), FDeformableCacheSchema::CacheIsValidForPlayback(Cache.Get()));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeformableCacheSchemaReferenceTransformTest, "ChaosDeformable.Cache.Schema.FindReferenceTransformByGroupId",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDeformableCacheSchemaReferenceTransformTest::RunTest(const FString& Parameters)
{
	using namespace UE::Chaos::Deformable::Private::CacheSchemaTests;
	using ::Chaos::FDeformableCacheSchema;

	{
		const FCacheSchemaTestSolverScene EmptyScene;
		TestNull(TEXT("Empty solver"), FDeformableCacheSchema::FindReferenceTransform(EmptyScene.GetSolver(), 0));
	}

	FCacheSchemaTestSolverScene Scene;
	const ::Chaos::FDeformableSimulationCloth* const Cloth3 = Scene.AddCloth(*this, 3, /*GroupId =*/ 3);
	const ::Chaos::FDeformableSimulationCloth* const Cloth5 = Scene.AddCloth(*this, 3, /*GroupId =*/ 5);
	UTEST_NOT_NULL(TEXT("Cloth 3"), Cloth3);
	UTEST_NOT_NULL(TEXT("Cloth 5"), Cloth5);

	TestTrue(TEXT("Group 3 transform"), FDeformableCacheSchema::FindReferenceTransform(Scene.GetSolver(), 3) == &Cloth3->GetReferenceSpaceTransform());
	TestTrue(TEXT("Group 5 transform"), FDeformableCacheSchema::FindReferenceTransform(Scene.GetSolver(), 5) == &Cloth5->GetReferenceSpaceTransform());
	TestNull(TEXT("Unknown group"), FDeformableCacheSchema::FindReferenceTransform(Scene.GetSolver(), 4));
	TestNull(TEXT("INDEX_NONE group"), FDeformableCacheSchema::FindReferenceTransform(Scene.GetSolver(), INDEX_NONE));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeformableCacheSchemaParticleRangesTest, "ChaosDeformable.Cache.Schema.ParticleRangesFollowDeformableOrder",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDeformableCacheSchemaParticleRangesTest::RunTest(const FString& Parameters)
{
	using namespace UE::Chaos::Deformable::Private::CacheSchemaTests;
	using ::Chaos::FDeformableCacheSchema;
	using UE::Chaos::Deformable::FindCacheParticleRange;

	FCacheSchemaTestSolverScene Scene;
	UTEST_NOT_NULL(TEXT("3x3 cloth on group 5"), Scene.AddCloth(*this, 3, /*GroupId =*/ 5));
	UTEST_NOT_NULL(TEXT("2x2 cloth on group 3"), Scene.AddCloth(*this, 2, /*GroupId =*/ 3));

	TArray<UE::Chaos::Deformable::FDeformableCacheParticleRange> Ranges;
	TArray<int32> RangeIds;
	FDeformableCacheSchema::GetParticleRanges(Scene.GetSolver(), Ranges, RangeIds);
	UTEST_EQUAL(TEXT("Range count"), Ranges.Num(), 2);
	UTEST_EQUAL(TEXT("Range id count"), RangeIds.Num(), 2);
	TestEqual(TEXT("Range 0 offset"), Ranges[0].Offset, 0);
	TestEqual(TEXT("Range 0 count"), Ranges[0].Num, 9);
	TestEqual(TEXT("Range 0 group"), Ranges[0].GroupId, 5);
	TestEqual(TEXT("Range 1 offset"), Ranges[1].Offset, 9);
	TestEqual(TEXT("Range 1 count"), Ranges[1].Num, 4);
	TestEqual(TEXT("Range 1 group"), Ranges[1].GroupId, 3);
	TestNotEqual(TEXT("Distinct range ids"), RangeIds[0], RangeIds[1]);

	TestEqual(TEXT("First particle range"), FindCacheParticleRange(Ranges, 0), 0);
	TestEqual(TEXT("Last particle of range 0"), FindCacheParticleRange(Ranges, 8), 0);
	TestEqual(TEXT("First particle of range 1"), FindCacheParticleRange(Ranges, 9), 1);
	TestEqual(TEXT("Past the last range"), FindCacheParticleRange(Ranges, 13), (int32)INDEX_NONE);
	return true;
}

#endif  // WITH_DEV_AUTOMATION_TESTS
