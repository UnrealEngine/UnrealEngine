// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Common/ChaosDeformableTestHarness.h"
#include "Common/ChaosDeformableSolverTestFixture.h"
#include "Chaos/Deformable/GaussSeidelMainConstraint.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableClothConstraints.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableConstraintsBase.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableFleshConstraints.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableSoftBodyConstraints.h"

namespace ChaosDeformableTests::Private
{
	TSharedPtr<const FManagedArrayCollection> MakeSoftBodyConstraintsGSCollection()
	{
		TSharedPtr<FManagedArrayCollection> Collection = MakeShared<FManagedArrayCollection>();
		Chaos::Softs::FCollectionPropertyMutableFacade Properties(Collection);
		Properties.DefineSchema();
		Properties.AddValue(Chaos::Softs::FGaussSeidelMainConstraints::UseGaussSeidelConstraintsName, true);
		return Collection;
	}
}

// Test: FDeformableConstraintsBase::Cast and the solver's typed constraint lookups
// Setup: Raw particle ranges added to the solver as cloth, flesh and untyped bodies, plus a full cloth deformable
// Verify: Only the matching type casts; untyped and unknown ranges have no constraints; the cloth deformable creates its always-on constraints
TEST_CASE("DeformableSoftBodyConstraints", "[ChaosDeformable][Constraints][unit]")
{
	using namespace ChaosDeformableTests;
	using namespace ChaosDeformableTests::Private;
	using Chaos::FDeformableClothConstraints;
	using Chaos::FDeformableFleshConstraints;
	using Chaos::FDeformableSoftBodyConstraints;
	using Chaos::Softs::EDeformableType;

	FDeformableSolverTestScene Scene;
	Chaos::Softs::FUnifiedDeformableSolver& Solver = Scene.GetSolver();

	SECTION("ClothRangeCastsToClothOnly")
	{
		const int32 RangeId = Solver.AddParticles(4, 0, EDeformableType::Cloth);
		FDeformableSoftBodyConstraints* const Constraints = Solver.FindSoftBodyDeformableConstraints(RangeId);
		REQUIRE(Constraints != nullptr);
		CHECK(Constraints->GetDeformableType() == EDeformableType::Cloth);
		CHECK(Constraints->Cast<FDeformableClothConstraints>() != nullptr);
		CHECK(Constraints->Cast<FDeformableFleshConstraints>() == nullptr);
		CHECK(Solver.GetSoftBodyTypedDeformableConstraints<FDeformableClothConstraints>(RangeId) == Constraints->Cast<FDeformableClothConstraints>());
		CHECK(Solver.GetSoftBodyTypedDeformableConstraints<FDeformableFleshConstraints>(RangeId) == nullptr);
		// Cloth ranges start disabled until their LOD is selected
		CHECK_FALSE(Scene.GetEvolution().IsSoftBodyActive(RangeId));
	}

	SECTION("FleshRangeCastsToFleshOnly")
	{
		const int32 RangeId = Solver.AddParticles(4, 0, EDeformableType::Flesh);
		const FDeformableSoftBodyConstraints* const Constraints = Solver.FindSoftBodyDeformableConstraints(RangeId);
		REQUIRE(Constraints != nullptr);
		CHECK(Constraints->GetDeformableType() == EDeformableType::Flesh);
		CHECK(Constraints->Cast<FDeformableFleshConstraints>() != nullptr);
		CHECK(Constraints->Cast<FDeformableClothConstraints>() == nullptr);
		CHECK(Solver.GetSoftBodyTypedDeformableConstraints<FDeformableClothConstraints>(RangeId) == nullptr);
		CHECK(Scene.GetEvolution().IsSoftBodyActive(RangeId));
	}

	SECTION("ConstLookups")
	{
		const int32 ClothRangeId = Solver.AddParticles(3, 0, EDeformableType::Cloth);
		const int32 FleshRangeId = Solver.AddParticles(3, 0, EDeformableType::Flesh);
		const Chaos::Softs::FUnifiedDeformableSolver& ConstSolver = Solver;
		CHECK(ConstSolver.GetSoftBodyTypedDeformableConstraints<FDeformableClothConstraints>(ClothRangeId) != nullptr);
		CHECK(ConstSolver.GetSoftBodyTypedDeformableConstraints<FDeformableFleshConstraints>(FleshRangeId) != nullptr);
		CHECK(ConstSolver.GetSoftBodyTypedDeformableConstraints<FDeformableFleshConstraints>(ClothRangeId) == nullptr);
		CHECK(ConstSolver.GetSoftBodyTypedDeformableConstraints<FDeformableClothConstraints>(FleshRangeId) == nullptr);
		CHECK(ConstSolver.FindSoftBodyDeformableConstraints(FleshRangeId)->Cast<FDeformableFleshConstraints>() != nullptr);
	}

	SECTION("UntypedRangeHasNoConstraints")
	{
		const int32 RangeId = Solver.AddParticles(4, 0, EDeformableType::None);
		REQUIRE(RangeId != INDEX_NONE);
		CHECK(Solver.FindSoftBodyDeformableConstraints(RangeId) == nullptr);
		CHECK(Solver.GetSoftBodyTypedDeformableConstraints<FDeformableClothConstraints>(RangeId) == nullptr);
		CHECK(Solver.GetSoftBodyTypedDeformableConstraints<FDeformableFleshConstraints>(RangeId) == nullptr);
	}

	SECTION("UnknownRangeHasNoConstraints")
	{
		CHECK(Solver.FindSoftBodyDeformableConstraints(INDEX_NONE) == nullptr);
		CHECK(Solver.FindSoftBodyDeformableConstraints(42) == nullptr);
		CHECK(Solver.GetSoftBodyTypedDeformableConstraints<FDeformableClothConstraints>(INDEX_NONE) == nullptr);
	}

	SECTION("FreshConstraintsHaveNoRules")
	{
		const int32 RangeId = Solver.AddParticles(4, 0, EDeformableType::Cloth);
		FDeformableSoftBodyConstraints* const Constraints = Solver.FindSoftBodyDeformableConstraints(RangeId);
		REQUIRE(Constraints != nullptr);
		CHECK_FALSE(Constraints->GetExternalForces().IsValid());
		CHECK_FALSE(Constraints->GetCollisionConstraint().IsValid());
		CHECK_FALSE(Constraints->GetGSMainConstraint().IsValid());
	}

	SECTION("ClothDeformableCreatesAlwaysOnConstraints")
	{
		Chaos::FDeformableSimulationCloth* const Cloth = Scene.AddCloth(MakeGridLOD(3, 3, 10.f), MakeClothPropertyCollection());
		FDeformableSoftBodyConstraints* const Constraints = Solver.FindSoftBodyDeformableConstraints(GetCurrentParticleRangeId(*Cloth));
		REQUIRE(Constraints != nullptr);
		CHECK(Constraints->GetExternalForces().IsValid());
		CHECK(Constraints->GetCollisionConstraint().IsValid());
		// PBD rules by default, no Gauss-Seidel main constraint
		CHECK_FALSE(Constraints->GetGSMainConstraint().IsValid());
		const FDeformableClothConstraints* const ClothConstraints = Constraints->Cast<FDeformableClothConstraints>();
		REQUIRE(ClothConstraints != nullptr);
		CHECK(ClothConstraints->GetVelocityAndPressureField().IsValid());
		CHECK(ClothConstraints->GetSkinnedTriangleCollisionsConstraint().IsValid());
	}

	SECTION("EveryClothLODHasClothConstraints")
	{
		TArray<FFakeMeshLOD> LODs;
		LODs.Add(MakeGridLOD(3, 3, 10.f));
		LODs.Add(MakeGridLOD(2, 2, 20.f));
		Chaos::FDeformableSimulationCloth* const Cloth = Scene.AddCloth(MoveTemp(LODs), { MakeClothPropertyCollection(), MakeClothPropertyCollection() });
		for (const int32 RangeId : Cloth->GetParticleRangeIds())
		{
			const FDeformableClothConstraints* const ClothConstraints = Solver.GetSoftBodyTypedDeformableConstraints<FDeformableClothConstraints>(RangeId);
			REQUIRE(ClothConstraints != nullptr);
			CHECK(ClothConstraints->GetExternalForces().IsValid());
		}
	}

	SECTION("GaussSeidelRulesCreateMainConstraint")
	{
		Solver.SetLODInvariantCollection(MakeSoftBodyConstraintsGSCollection());
		CHECK(Solver.GetDeformableCollectionProperties().GetValue<bool>(Chaos::Softs::FGaussSeidelMainConstraints::UseGaussSeidelConstraintsName, false));
		Chaos::FDeformableSimulationCloth* const Cloth = Scene.AddCloth(MakeGridLOD(3, 3, 10.f), MakeClothPropertyCollection());
		FDeformableSoftBodyConstraints* const Constraints = Solver.FindSoftBodyDeformableConstraints(GetCurrentParticleRangeId(*Cloth));
		REQUIRE(Constraints != nullptr);
		CHECK(Constraints->GetGSMainConstraint().IsValid());
	}

	SECTION("ResetClearsConstraints")
	{
		const int32 RangeId = Solver.AddParticles(4, 0, EDeformableType::Cloth);
		REQUIRE(Solver.FindSoftBodyDeformableConstraints(RangeId) != nullptr);
		Scene.PhysicsThreadAccess().Reset(Chaos::Softs::FDeformableSolverProperties());
		CHECK(Solver.GetSoftBodyConstraintsMap().IsEmpty());
		CHECK(Solver.FindSoftBodyDeformableConstraints(RangeId) == nullptr);
	}
}
