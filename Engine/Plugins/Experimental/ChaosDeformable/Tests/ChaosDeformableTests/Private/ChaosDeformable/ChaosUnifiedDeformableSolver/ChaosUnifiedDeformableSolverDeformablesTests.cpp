// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Common/ChaosDeformableTestHarness.h"
#include "Common/ChaosDeformableSolverTestFixture.h"
#include "Chaos/TriangleMesh.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableCrossAssetDynamicWeakConstraintCreator.h"
#include "ChaosUnifiedDeformableSolver/DeformableEvolution.h"
#include "Misc/Guid.h"

namespace ChaosDeformableTests::Private
{
	constexpr float SolverDeformablesSpacing = 10.f;

	TArray<FFakeMeshLOD> MakeSolverDeformablesLODs(const FVector3f& Origin)
	{
		TArray<FFakeMeshLOD> LODs;
		LODs.Add(MakeGridLOD(3, 3, SolverDeformablesSpacing, Origin));
		FFakeMeshLOD& LOD1 = LODs.Add_GetRef(MakeGridLOD(3, 3, SolverDeformablesSpacing, Origin));
		LOD1.TransitionUpSkinData = MakeIdentityTransitionSkinData(LOD1.Positions.Num());
		LODs[0].TransitionDownSkinData = MakeIdentityTransitionSkinData(LODs[0].Positions.Num());
		return LODs;
	}

	Chaos::FDeformableSimulationCloth* AddSolverDeformablesCloth(FDeformableSolverTestScene& Scene, const FVector3f& Origin)
	{
		return Scene.AddCloth(MakeSolverDeformablesLODs(Origin), { MakeClothPropertyCollection(), MakeClothPropertyCollection() });
	}

	/** Initialize the solver cross asset constraints with asset collisions on, one triangle mesh per soft body id. */
	void InitializeSolverDeformablesCrossAssets(FDeformableSolverTestScene& Scene)
	{
		TSharedPtr<FManagedArrayCollection> Collection = MakeShared<FManagedArrayCollection>();
		Chaos::Softs::FCollectionPropertyMutableFacade Properties(Collection);
		Properties.DefineSchema();
		Properties.AddValue(Chaos::Softs::FCrossAssetDynamicSpringConstraintCreator::UseAssetCollisionsName, true);
		Properties.AddValue(Chaos::Softs::FCrossAssetDynamicSpringConstraintCreator::AssetCollisionStiffnessName, 10000.f);
		Properties.AddValue(Chaos::Softs::FCrossAssetDynamicSpringConstraintCreator::AssetCollisionSearchRadiusName, 20.f);
		Properties.AddValue(Chaos::Softs::FCrossAssetDynamicSpringConstraintCreator::AssetCollisionRepulsionRadiusName, 3.f);

		TArray<Chaos::Softs::FDeformableCrossAssetSource> Sources;
		Sources.AddDefaulted_GetRef().SpringCollections.AddDefaulted_GetRef().Add(Collection.ToSharedRef());
		Scene.GetSolver().SetLODInvariantCollection(Collection);
		Scene.GetSolver().InitializeCrossAssetConstraints(Collection, MoveTemp(Sources));
	}
}

// Test: FUnifiedDeformableSolver deformable bookkeeping across removals and LOD switches
// Setup: Two LOD grid cloths with identity transition data, far enough apart to never touch
// Verify: RemoveSwap reordering keeps the remaining deformables consistent; LOD switches after a removal and with cross asset constraints stay valid
TEST_CASE("UnifiedDeformableSolverDeformables", "[ChaosDeformable][Solver][LOD][unit]")
{
	using namespace ChaosDeformableTests;
	using namespace ChaosDeformableTests::Private;

	FDeformableSolverTestScene Scene;
	Chaos::Softs::FUnifiedDeformableSolver& Solver = Scene.GetSolver();
	const FScopedCVar EdgeEdge(TEXT("p.Chaos.Deformable.UseOffsetGeometricContactEdgeEdge"), TEXT("0"));

	SECTION("RemoveKeepsRemainingConsistent")
	{
		Chaos::FDeformableSimulationCloth* const ClothA = AddSolverDeformablesCloth(Scene, FVector3f::ZeroVector);
		Chaos::FDeformableSimulationCloth* const ClothB = AddSolverDeformablesCloth(Scene, FVector3f(1000.f, 0.f, 0.f));
		Chaos::FDeformableSimulationCloth* const ClothC = AddSolverDeformablesCloth(Scene, FVector3f(2000.f, 0.f, 0.f));
		const TArray<int32> ClothBParticleRangeIds = ClothB->GetParticleRangeIds();
		const TArray<int32> ClothCParticleRangeIds = ClothC->GetParticleRangeIds();

		Solver.RemoveDeformable(ClothA);
		REQUIRE(Solver.GetDeformables().Num() == 2);
		// The remaining deformables keep their order and their soft bodies
		CHECK(Solver.GetDeformables()[0] == ClothB);
		CHECK(Solver.GetDeformables()[1] == ClothC);
		CHECK(ClothB->GetParticleRangeIds() == ClothBParticleRangeIds);
		CHECK(ClothC->GetParticleRangeIds() == ClothCParticleRangeIds);
		CHECK(ClothA->GetSolver() == nullptr);
		for (const Chaos::FDeformableSimulationCloth* const Cloth : { ClothB, ClothC })
		{
			CHECK(Cloth->GetSolver() == &Solver);
			CHECK(Cloth->GetLODIndex() == 0);
			CHECK(Solver.GetDeformable(GetCurrentParticleRangeId(*Cloth)) == Cloth);
			CHECK(Scene.GetEvolution().IsSoftBodyActive(Cloth->GetParticleRangeIds()[0]));
			CHECK_FALSE(Scene.GetEvolution().IsSoftBodyActive(Cloth->GetParticleRangeIds()[1]));
		}
		// The removed deformable's soft bodies are free for recycling
		CHECK(Scene.GetEvolution().GetNumSoftBody() == 6);
	}

	SECTION("LODSwitchAfterRemoveUpdatesRemaining")
	{
		Chaos::FDeformableSimulationCloth* const ClothA = AddSolverDeformablesCloth(Scene, FVector3f::ZeroVector);
		Chaos::FDeformableSimulationCloth* const ClothB = AddSolverDeformablesCloth(Scene, FVector3f(1000.f, 0.f, 0.f));
		Scene.Simulate(2);
		Solver.RemoveDeformable(ClothA);

		// Zero delta time: the update and LOD switch detection run but no step does (see UnifiedDeformableSolverSimulateAfterReset)
		Scene.GetMesh(ClothB).SetLODIndex(1);
		Scene.Update(0.f);
		const TArray<int32> ParticleRangeIds = ClothB->GetParticleRangeIds();
		CHECK(ClothB->GetLODIndex() == 1);
		CHECK(GetCurrentParticleRangeId(*ClothB) == ParticleRangeIds[1]);
		CHECK_FALSE(Scene.GetEvolution().IsSoftBodyActive(ParticleRangeIds[0]));
		CHECK(Scene.GetEvolution().IsSoftBodyActive(ParticleRangeIds[1]));
		CHECK(AreAllFinite(ClothB->GetParticlePositions()));
		CHECK(Solver.GetDeformable(ParticleRangeIds[1]) == ClothB);
	}

	SECTION("LODSwitchWithCrossAssetConstraints")
	{
		const FScopedCVar OffsetContact(TEXT("p.Chaos.Deformable.UseOffsetGeometricContact"), TEXT("1"));
		Chaos::FDeformableSimulationCloth* const ClothA = AddSolverDeformablesCloth(Scene, FVector3f::ZeroVector);
		Chaos::FDeformableSimulationCloth* const ClothB = AddSolverDeformablesCloth(Scene, FVector3f(1000.f, 0.f, 0.f));
		InitializeSolverDeformablesCrossAssets(Scene);

		Scene.Simulate(2);
		Scene.GetMesh(ClothB).SetLODIndex(1);
		Scene.Simulate(2);
		Scene.GetMesh(ClothA).SetLODIndex(1);
		Scene.GetMesh(ClothB).SetLODIndex(0);
		Scene.Simulate(2);

		CHECK(ClothA->GetLODIndex() == 1);
		CHECK(ClothB->GetLODIndex() == 0);
		CHECK(AreAllFinite(ClothA->GetParticlePositions()));
		CHECK(AreAllFinite(ClothB->GetParticlePositions()));
		// Far apart cloths fall identically whatever LOD they are on
		const float FallA = GetAveragePosition(ClothA->GetParticlePositions()).Z;
		const float FallB = GetAveragePosition(ClothB->GetParticlePositions()).Z;
		INFO("Average Z: A = " << FallA << ", B = " << FallB);
		CHECK_THAT(FallA, Catch::Matchers::WithinAbs(FallB, 1.e-2f));
		CHECK(FallA < -5.f);
	}
}

// Test: Simulating after the solver evolution was reset by RemoveDeformable, RefreshDeformables or SetDeformables
// Setup: Two LOD grid cloths, one removal or refresh, then a regular time step
// Verify: The remaining deformables keep simulating with finite positions, kinematic particles follow the animation
// Regression: FDeformableEvolution::Reset used to clear the kinematic update functions set once in the solver constructor, and the cross asset
// contact creator kept the old soft body layout after a remove/refresh (SoftBodyParticles.Num() == TriangleMeshCollisions.Num() asserted)
TEST_CASE("UnifiedDeformableSolverSimulateAfterReset", "[ChaosDeformable][Solver][unit]")
{
	using namespace ChaosDeformableTests;
	using namespace ChaosDeformableTests::Private;

	FDeformableSolverTestScene Scene;
	Chaos::Softs::FUnifiedDeformableSolver& Solver = Scene.GetSolver();
	Chaos::FDeformableSimulationCloth* const ClothA = AddSolverDeformablesCloth(Scene, FVector3f::ZeroVector);
	Chaos::FDeformableSimulationCloth* const ClothB = AddSolverDeformablesCloth(Scene, FVector3f(1000.f, 0.f, 0.f));

	SECTION("RemoveDeformableThenSimulate")
	{
		Solver.RemoveDeformable(ClothA);
		Scene.Simulate(2);
		CHECK(AreAllFinite(ClothB->GetParticlePositions()));
		CHECK(GetAveragePosition(ClothB->GetParticlePositions()).Z < -1.f);
	}

	SECTION("RefreshDeformablesThenSimulate")
	{
		Solver.RefreshDeformables();
		Scene.Simulate(2);
		CHECK(AreAllFinite(ClothA->GetParticlePositions()));
	}

	SECTION("SetDeformablesThenSimulate")
	{
		TArray<Chaos::FDeformableSimulationBase*> NewDeformables = { ClothB };
		Solver.SetDeformables(MoveTemp(NewDeformables));
		Scene.Simulate(2);
		CHECK(AreAllFinite(ClothB->GetParticlePositions()));
	}

	SECTION("RemoveThenSwitchLODWithCrossAssetConstraints")
	{
		const FScopedCVar OffsetContact(TEXT("p.Chaos.Deformable.UseOffsetGeometricContact"), TEXT("1"));
		InitializeSolverDeformablesCrossAssets(Scene);
		Scene.Simulate(2);

		Solver.RemoveDeformable(ClothA);
		Scene.GetMesh(ClothB).SetLODIndex(1);
		Scene.Simulate(2);
		CHECK(ClothB->GetLODIndex() == 1);
		CHECK(AreAllFinite(ClothB->GetParticlePositions()));
	}
}
