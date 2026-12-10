// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Common/ChaosDeformableTestHelpers.h"
#include "Common/ChaosDeformableSolverTestFixture.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableCrossAssetConstraints.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableCrossAssetDynamicWeakConstraintCreator.h"
#include <limits>

namespace ChaosDeformableTests::Private
{
	constexpr Chaos::Softs::FSolverReal CreatorTestClothSize = (Chaos::Softs::FSolverReal)100.;
	constexpr Chaos::Softs::FSolverReal CreatorTestClothZ = (Chaos::Softs::FSolverReal)50.;
	constexpr Chaos::Softs::FSolverReal CreatorTestRepulsionRadius = (Chaos::Softs::FSolverReal)3.;
	constexpr Chaos::Softs::FSolverReal CreatorTestSearchRadius = (Chaos::Softs::FSolverReal)20.;

	TSharedPtr<FManagedArrayCollection> MakeCreatorTestCollection(bool bUseAssetCollisions)
	{
		TSharedPtr<FManagedArrayCollection> Collection = MakeShared<FManagedArrayCollection>();
		Chaos::Softs::FCollectionPropertyMutableFacade Properties(Collection);
		Properties.DefineSchema();
		Properties.AddValue(Chaos::Softs::FCrossAssetDynamicSpringConstraintCreator::UseAssetCollisionsName, bUseAssetCollisions);
		Properties.AddValue(Chaos::Softs::FCrossAssetDynamicSpringConstraintCreator::AssetCollisionStiffnessName, 10000.f);
		Properties.AddValue(Chaos::Softs::FCrossAssetDynamicSpringConstraintCreator::AssetCollisionSearchRadiusName, (float)CreatorTestSearchRadius);
		Properties.AddValue(Chaos::Softs::FCrossAssetDynamicSpringConstraintCreator::AssetCollisionRepulsionRadiusName, (float)CreatorTestRepulsionRadius);
		return Collection;
	}

	/** Static kinematic cloth at Z = 50 and a dynamic unit cube starting 5 cm above its center, as in DeformableOffsetGeometricContact. */
	struct FCreatorTestSetup
	{
		TSharedPtr<FManagedArrayCollection> PropertyCollection = CreateZeroDampingCollection();
		Chaos::Softs::FCollectionPropertyMutableFacade Properties = Chaos::Softs::FCollectionPropertyMutableFacade(PropertyCollection);
		TUniquePtr<Chaos::Softs::FDeformableEvolution> Evolution = InitDeformableEvolution(Properties);
		Chaos::FTriangleMesh ClothTriangleMesh;
		Chaos::FTriangleMesh CubeTriangleMesh;
		TArray<Chaos::TVec4<int32>> CubeTetrahedra;
		int32 ClothBody = INDEX_NONE;
		int32 CubeBody = INDEX_NONE;
		TSharedRef<Chaos::FDeformableCrossAssetConstraints> CrossAssetConstraints = MakeShared<Chaos::FDeformableCrossAssetConstraints>();
		Chaos::Softs::FCrossAssetDynamicSpringConstraintCreator Creator;

		FCreatorTestSetup()
		{
			ClothBody = InitSquareClothSoftBody(ClothTriangleMesh, *Evolution, DefaultGroupId, CreatorTestClothSize, Chaos::Softs::FSolverVec3(0.f, 0.f, CreatorTestClothZ));
			Chaos::Softs::FSolverParticlesRange ClothParticles = Evolution->GetSoftBodyParticlesRange(ClothBody);
			for (int32 Index = 0; Index < ClothParticles.Size(); ++Index)
			{
				SetParticleKinematic(ClothParticles, Index);
			}

			const Chaos::Softs::FSolverReal CubeXY = (CreatorTestClothSize - DefaultFleshMeshSize) / (Chaos::Softs::FSolverReal)2.;
			CubeBody = InitCubeSoftBody(CubeTetrahedra, *Evolution, DefaultGroupId, DefaultFleshMeshSize, Chaos::Softs::FSolverVec3(CubeXY, CubeXY, CreatorTestClothZ + 5.f));
			InitCubeSurfaceTriangleMesh(CubeTriangleMesh);
			AddExternalForceConstraint(*Evolution, Properties, CubeBody);
		}

		void Initialize(const TSharedPtr<FManagedArrayCollection>& CollisionCollection, const TArray<const Chaos::FTriangleMesh*>& TriangleMeshes, const TArray<int32>& NumParticles)
		{
			const Chaos::Softs::FCollectionPropertyConstFacade CollisionProperties(CollisionCollection);
			const TArray<TMap<FGuid, TArray<int32>>> PerAssetGuidMaps = { TMap<FGuid, TArray<int32>>() };
			const TArray<TArray<TSharedRef<const FManagedArrayCollection>>> PerAssetCollections = { { CollisionCollection.ToSharedRef() } };
			const TMap<int32, TSharedPtr<Chaos::FDeformableSoftBodyConstraints>> ConstraintsMap;
			CrossAssetConstraints->Initialize(Evolution.Get(), PerAssetCollections, CollisionProperties, PerAssetGuidMaps, ConstraintsMap);
			Creator.Initialize(Evolution.Get(), CollisionCollection.ToSharedRef(), TriangleMeshes, NumParticles, CrossAssetConstraints);
		}

		void InitializeClothAndCube(const TSharedPtr<FManagedArrayCollection>& CollisionCollection)
		{
			Initialize(CollisionCollection, { &ClothTriangleMesh, &CubeTriangleMesh },
				{ Evolution->GetSoftBodyParticleNum(ClothBody), Evolution->GetSoftBodyParticleNum(CubeBody) });
		}

		void Advance()
		{
			AdvanceTime(*Evolution, Properties, DefaultNumFrames, DefaultNumIterations, DefaultFPS);
		}

		Chaos::Softs::FSolverReal GetLowestCubeZ() const
		{
			const Chaos::Softs::FSolverParticlesRange CubeParticles = Evolution->GetSoftBodyParticlesRange(CubeBody);
			Chaos::Softs::FSolverReal MinZ = TNumericLimits<Chaos::Softs::FSolverReal>::Max();
			for (int32 Index = 0; Index < CubeParticles.Size(); ++Index)
			{
				MinZ = FMath::Min(MinZ, CubeParticles.GetX(Index).Z);
			}
			return MinZ;
		}
	};
}

// Test: FCrossAssetDynamicSpringConstraintCreator gaps not covered by DeformableOffsetGeometricContact
// Setup: Kinematic cloth at Z = 50, dynamic cube falling onto it, offset geometric contact CVars pinned
// Verify: Disabled collisions, disabled offset contact, non finite particles, missing meshes and inactive bodies all leave the cube falling through
TEST_CASE("DeformableCrossAssetDynamicWeakConstraintCreator", "[ChaosDeformable][Evolution][OffsetGeometricContact][unit]")
{
	using namespace ChaosDeformableTests;
	using namespace ChaosDeformableTests::Private;

	const FScopedCVar EdgeEdge(TEXT("p.Chaos.Deformable.UseOffsetGeometricContactEdgeEdge"), TEXT("0"));

	SECTION("EnabledStopsCube")
	{
		const FScopedCVar OffsetContact(TEXT("p.Chaos.Deformable.UseOffsetGeometricContact"), TEXT("1"));
		REQUIRE(OffsetContact.IsValid());
		FCreatorTestSetup Setup;
		Setup.InitializeClothAndCube(MakeCreatorTestCollection(/*bUseAssetCollisions =*/ true));
		Setup.Advance();
		INFO("Lowest cube Z = " << Setup.GetLowestCubeZ());
		CHECK(Setup.GetLowestCubeZ() >= CreatorTestClothZ);
	}

	SECTION("AssetCollisionsDisabledIsNoOp")
	{
		const FScopedCVar OffsetContact(TEXT("p.Chaos.Deformable.UseOffsetGeometricContact"), TEXT("1"));
		FCreatorTestSetup Setup;
		Setup.InitializeClothAndCube(MakeCreatorTestCollection(/*bUseAssetCollisions =*/ false));
		Setup.Advance();
		INFO("Lowest cube Z = " << Setup.GetLowestCubeZ());
		CHECK(Setup.GetLowestCubeZ() < CreatorTestClothZ);
	}

	SECTION("OffsetGeometricContactDisabledIsNoOp")
	{
		const FScopedCVar OffsetContact(TEXT("p.Chaos.Deformable.UseOffsetGeometricContact"), TEXT("0"));
		REQUIRE(OffsetContact.IsValid());
		FCreatorTestSetup Setup;
		Setup.InitializeClothAndCube(MakeCreatorTestCollection(/*bUseAssetCollisions =*/ true));
		Setup.Advance();
		INFO("Lowest cube Z = " << Setup.GetLowestCubeZ());
		CHECK(Setup.GetLowestCubeZ() < CreatorTestClothZ);
	}

	SECTION("NonFiniteParticleSkipsDetection")
	{
		// One non finite body anywhere fails the whole detection pass, no contact is added for the others
		const FScopedCVar OffsetContact(TEXT("p.Chaos.Deformable.UseOffsetGeometricContact"), TEXT("1"));
		FCreatorTestSetup Setup;
		const int32 NaNBody = InitSingleParticleSoftBody(*Setup.Evolution, DefaultGroupId, Chaos::Softs::FSolverVec3(0.f, 0.f, 1000.f));
		Chaos::Softs::FSolverParticlesRange NaNParticles = Setup.Evolution->GetSoftBodyParticlesRange(NaNBody);
		SetParticleKinematic(NaNParticles, 0);
		NaNParticles.SetX(0, Chaos::Softs::FSolverVec3(std::numeric_limits<float>::quiet_NaN()));
		ResetStartPose(NaNParticles);

		Setup.Initialize(MakeCreatorTestCollection(/*bUseAssetCollisions =*/ true),
			{ &Setup.ClothTriangleMesh, &Setup.CubeTriangleMesh, nullptr },
			{ Setup.Evolution->GetSoftBodyParticleNum(Setup.ClothBody), Setup.Evolution->GetSoftBodyParticleNum(Setup.CubeBody), 1 });
		Setup.Advance();
		INFO("Lowest cube Z = " << Setup.GetLowestCubeZ());
		CHECK(FMath::IsFinite(Setup.GetLowestCubeZ()));
		CHECK(Setup.GetLowestCubeZ() < CreatorTestClothZ);
	}

	SECTION("MissingTriangleMeshIsNotCollidable")
	{
		const FScopedCVar OffsetContact(TEXT("p.Chaos.Deformable.UseOffsetGeometricContact"), TEXT("1"));
		FCreatorTestSetup Setup;
		Setup.Initialize(MakeCreatorTestCollection(/*bUseAssetCollisions =*/ true),
			{ nullptr, &Setup.CubeTriangleMesh },
			{ Setup.Evolution->GetSoftBodyParticleNum(Setup.ClothBody), Setup.Evolution->GetSoftBodyParticleNum(Setup.CubeBody) });
		Setup.Advance();
		INFO("Lowest cube Z = " << Setup.GetLowestCubeZ());
		CHECK(Setup.GetLowestCubeZ() < CreatorTestClothZ);
	}

	SECTION("InactiveBodyIsNotCollidable")
	{
		const FScopedCVar OffsetContact(TEXT("p.Chaos.Deformable.UseOffsetGeometricContact"), TEXT("1"));
		FCreatorTestSetup Setup;
		Setup.Evolution->ActivateSoftBody(Setup.ClothBody, false);
		Setup.InitializeClothAndCube(MakeCreatorTestCollection(/*bUseAssetCollisions =*/ true));
		Setup.Advance();
		INFO("Lowest cube Z = " << Setup.GetLowestCubeZ());
		CHECK(Setup.GetLowestCubeZ() < CreatorTestClothZ);
	}
}
