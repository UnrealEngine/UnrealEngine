// Copyright Epic Games, Inc. All Rights Reserved.
#include "TestHarness.h"
#include "CoreMinimal.h"
//#include "Chaos/Framework/ChaosUserDataPT.h"
#include "PBDRigidsSolver.h"
#include "ChaosSolversModule.h"
#include "PhysicsSpatialReadinessSimCallback.h"


TEST_CASE("Sim Callback", "[physics spatial readiness]")
{
	const float DeltaTime = 1.f/30.f;

	// Create a solver in the solvers module
	FChaosSolversModule* Module = FChaosSolversModule::GetModule();
	Chaos::FPBDRigidsSolver* Solver = Module->CreateSolver(nullptr, /*AsyncDt=*/DeltaTime, Chaos::EThreadingMode::TaskGraph);

	// Create a test PhysicsSpatialReadinessSimCallback
	FPhysicsSpatialReadinessSimCallback* SimCallback = Solver->CreateAndRegisterSimCallbackObject_External<FPhysicsSpatialReadinessSimCallback>();

	SECTION("Create unready volume")
	{
		// TODO: Everything
	}
}