// Copyright Epic Games, Inc. All Rights Reserved.
#include "TestHarness.h"
#include "CoreMinimal.h"
#include "PBDRigidsSolver.h"
#include "ChaosSolversModule.h"
#include "PhysicsSpatialReadinessSimCallback.h"

namespace
{
	void AdvanceAndWait(Chaos::FPBDRigidsSolver* InSolver, float DeltaTime = 1)
	{
		if (InSolver)
		{
			InSolver->AdvanceAndDispatch_External(DeltaTime);
			InSolver->WaitOnPendingTasks_External();
		}
	}
}

TEST_CASE("Sim Callback", "[physics spatial readiness]")
{
	// Create a solver in the solvers module
	FChaosSolversModule* Module = FChaosSolversModule::GetModule();
	Chaos::FPBDRigidsSolver* Solver = Module->CreateSolver(nullptr, /*AsyncDt=*/1, Chaos::EThreadingMode::TaskGraph);

	SECTION("Create unready volume, and let the readiness system go out of scope")
	{
		// Create a test PhysicsSpatialReadinessSimCallback
		FPhysicsSpatialReadinessSimCallback* SimCallback = Solver->CreateAndRegisterSimCallbackObject_External<FPhysicsSpatialReadinessSimCallback>();
		AdvanceAndWait(Solver);

		// Make a volume
		const FBox Box(FVector(-1), FVector(1));
		FSpatialReadinessHandle Handle = SimCallback->AddReadinessVolume(Box, TEXT("Test Volume"));
		AdvanceAndWait(Solver);

		// The volume handle should be "valid"
		REQUIRE(Handle.IsValid());

		// Destroy the sim callback
		Solver->UnregisterAndFreeSimCallbackObject_External(SimCallback);
		AdvanceAndWait(Solver);

		// The volume handle should now be "invalid"
		REQUIRE(!Handle.IsValid());
	}
}