// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "CoreMinimal.h"
#include "Chaos/PBDRigidsEvolutionGBF.h"
#include "Chaos/PBDSuspensionConstraints.h"
#include "ChaosTestHarness.h"

namespace Chaos
{
	// Destroying a suspension's ground particle must clear the constraint's reference to it.
	// Otherwise the island graph update on the next tick dereferences the destroyed particle handle.
	TEST_CASE("SuspensionConstraints - Destroyed ground particle is cleared", "[Chaos][Suspension][unit]")
	{
		FParticleUniqueIndicesMultithreaded UniqueIndices;
		FPBDRigidsSOAs Particles(UniqueIndices);
		THandleArray<FChaosPhysicsMaterial> PhysicalMaterials;
		FPBDRigidsEvolutionGBF Evolution(Particles, PhysicalMaterials);
		Evolution.GetGravityForces().SetAcceleration(FVec3(0), 0);

		FPBDRigidParticleHandle* VehicleParticle = Evolution.CreateDynamicParticles(1)[0];
		VehicleParticle->SetX(FVec3(0, 0, 10));
		FGeometryParticleHandle* GroundParticle = Evolution.CreateStaticParticles(1)[0];

		FPBDSuspensionSettings SuspensionSettings;
		SuspensionSettings.Enabled = true;
		SuspensionSettings.Target = FVec3(0, 0, 0);
		SuspensionSettings.Axis = FVec3(0, 0, 1);
		SuspensionSettings.Normal = FVec3(0, 0, 1);

		FPBDSuspensionConstraints SuspensionConstraints;
		FPBDSuspensionConstraintHandle* Constraint = SuspensionConstraints.AddConstraint(VehicleParticle, FVec3(0), SuspensionSettings);
		SuspensionConstraints.SetGroundParticle(0, GroundParticle);

		Evolution.AddConstraintContainer(SuspensionConstraints);
		Evolution.EnableParticle(VehicleParticle);

		Evolution.AdvanceOneTimeStep(0.1);
		Evolution.EndFrame(0.1);
		CHECK(Constraint->IsInConstraintGraph());

		Evolution.DestroyParticle(GroundParticle);

		// Stop here on failure: stepping with a dangling ground particle is a use-after-free
		REQUIRE(Constraint->GetGroundParticle() == nullptr);

		Evolution.AdvanceOneTimeStep(0.1);
		Evolution.EndFrame(0.1);
		CHECK(Constraint->IsInConstraintGraph());
		CHECK(Constraint->GetVehicleParticle() == VehicleParticle);
	}

	// Same as above, but with several removed particles at once (the set lookup path).
	TEST_CASE("SuspensionConstraints - Ground particle is cleared when several particles are removed", "[Chaos][Suspension][unit]")
	{
		FParticleUniqueIndicesMultithreaded UniqueIndices;
		FPBDRigidsSOAs Particles(UniqueIndices);
		THandleArray<FChaosPhysicsMaterial> PhysicalMaterials;
		FPBDRigidsEvolutionGBF Evolution(Particles, PhysicalMaterials);

		FPBDRigidParticleHandle* VehicleParticle = Evolution.CreateDynamicParticles(1)[0];
		TArray<FGeometryParticleHandle*> StaticParticles = Evolution.CreateStaticParticles(3);
		FGeometryParticleHandle* RemovedGroundParticle = StaticParticles[0];
		FGeometryParticleHandle* KeptGroundParticle = StaticParticles[1];
		FGeometryParticleHandle* OtherRemovedParticle = StaticParticles[2];

		FPBDSuspensionSettings SuspensionSettings;
		SuspensionSettings.Enabled = true;

		FPBDSuspensionConstraints SuspensionConstraints;
		FPBDSuspensionConstraintHandle* RemovedGroundConstraint = SuspensionConstraints.AddConstraint(VehicleParticle, FVec3(0), SuspensionSettings);
		FPBDSuspensionConstraintHandle* KeptGroundConstraint = SuspensionConstraints.AddConstraint(VehicleParticle, FVec3(0), SuspensionSettings);
		SuspensionConstraints.SetGroundParticle(RemovedGroundConstraint->GetConstraintIndex(), RemovedGroundParticle);
		SuspensionConstraints.SetGroundParticle(KeptGroundConstraint->GetConstraintIndex(), KeptGroundParticle);

		SuspensionConstraints.DisconnectConstraints(TSet<FGeometryParticleHandle*>({ RemovedGroundParticle, OtherRemovedParticle }));

		CHECK(RemovedGroundConstraint->GetGroundParticle() == nullptr);
		CHECK(KeptGroundConstraint->GetGroundParticle() == KeptGroundParticle);
		CHECK(RemovedGroundConstraint->GetVehicleParticle() == VehicleParticle);
		CHECK(KeptGroundConstraint->GetVehicleParticle() == VehicleParticle);
	}
}
