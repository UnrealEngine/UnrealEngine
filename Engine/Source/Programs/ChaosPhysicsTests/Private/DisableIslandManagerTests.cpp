// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "CoreMinimal.h"
#include "Chaos/Evolution/ConstraintGroupSolver.h"
#include "Chaos/Island/IslandManager.h"
#include "Chaos/ParticleHandle.h"
#include "Chaos/PBDNullConstraints.h"
#include "Chaos/PBDRigidsEvolutionGBF.h"
#include "ChaosTestHarness.h"
#include "Misc/ScopedCVar.h"

namespace Chaos
{
	namespace
	{
		const TCHAR* DisableIslandManagerCVarName = TEXT("p.Chaos.Solver.DisableIslandManager");

		// The cvars shared by all the tests below. The partial island sleep settings use the unit test defaults of the
		// HeadlessChaos graph evolution tests. The island manager starts enabled, whatever the incoming value.
		struct FDisableIslandManagerTestCVars
		{
			FDisableIslandManagerTestCVars(const bool bPartialSleeping, const int32 ParallelMode)
				: PartialSleep(TEXT("p.Chaos.Solver.Sleep.PartialIslandSleep"), bPartialSleeping)
				, PostStepWake(TEXT("p.Chaos.Solver.Sleep.PartialIslandSleep.PostStepWakeThreshold"), 0.0f)
				, MomentumPropagation(TEXT("p.Chaos.Solver.Sleep.PartialIslandSleep.MomentumPropagation"), 0.0f)
				, CollisionConstraintsOnly(TEXT("p.Chaos.Solver.Sleep.PartialIslandSleep.CollisionConstraintsOnly"), 0)
				, PartialWakePreIntegration(TEXT("p.Chaos.Solver.Sleep.PartialIslandSleep.PartialWakePreIntegration"), false)
				, MinimumMotionlessRatio(TEXT("p.Chaos.Solver.Sleep.PartialIslandSleep.MinimumMotionlessRatio"), 0.0f)
				, LinearWakeThresholdMultiplier(TEXT("p.Chaos.Solver.Sleep.PartialIslandSleep.LinearWakeThresholdMultiplier"), 1.0f)
				, AngularWakeThresholdMultiplier(TEXT("p.Chaos.Solver.Sleep.PartialIslandSleep.AngularWakeThresholdMultiplier"), 1.0f)
				, ValidateConstraintSleepState(TEXT("p.Chaos.Solver.Sleep.PartialIslandSleep.ValidateConstraintSleepState"), true)
				, ConstraintGroupsParallelMode(TEXT("p.Chaos.Solver.ConstraintGroups.ParallelMode"), ParallelMode)
				, DisableIslandManager(DisableIslandManagerCVarName, false)
			{
			}

			FScopedCVar<bool> PartialSleep;
			FScopedCVar<float> PostStepWake;
			FScopedCVar<float> MomentumPropagation;
			FScopedCVar<int32> CollisionConstraintsOnly;
			FScopedCVar<bool> PartialWakePreIntegration;
			FScopedCVar<float> MinimumMotionlessRatio;
			FScopedCVar<float> LinearWakeThresholdMultiplier;
			FScopedCVar<float> AngularWakeThresholdMultiplier;
			FScopedCVar<bool> ValidateConstraintSleepState;
			FScopedCVar<int32> ConstraintGroupsParallelMode;
			FScopedCVar<bool> DisableIslandManager;
		};

		// Sets p.Chaos.Solver.DisableIslandManager inside a test, on top of the start value of FDisableIslandManagerTestCVars
		class FScopedDisableIslandManager : public FScopedCVar<bool>
		{
		public:
			explicit FScopedDisableIslandManager(const bool bDisableIslandManager)
				: FScopedCVar<bool>(DisableIslandManagerCVarName, bDisableIslandManager, TEXT("FScopedDisableIslandManager"))
			{
			}
		};

		// An evolution with dynamic particles, no gravity, and null constraints (which have no solver) to build a graph
		class FDisableIslandManagerTestEvolution
		{
		public:
			explicit FDisableIslandManagerTestEvolution(const int32 NumParticles)
				: UniqueIndices()
				, Particles(UniqueIndices)
				, PhysicalMaterials()
				, Evolution(Particles, PhysicalMaterials)
				, Constraints()
				, TickCount(0)
			{
				IslandManager = &Evolution.GetIslandManager();

				// Bind the constraints to the evolution
				Evolution.AddConstraintContainer(Constraints);

				Evolution.GetGravityForces().SetAcceleration(FVec3(0), 0);

				ParticleHandles = Evolution.CreateDynamicParticles(NumParticles);
				for (FGeometryParticleHandle* ParticleHandle : ParticleHandles)
				{
					Evolution.EnableParticle(ParticleHandle);
				}
			}

			// Connect all the particles in a chain: 0-1-2-3-...-N
			void MakeChain()
			{
				for (int32 ParticleIndex = 0; ParticleIndex < ParticleHandles.Num() - 1; ++ParticleIndex)
				{
					ConstraintHandles.Add(Constraints.AddConstraint({ ParticleHandles[ParticleIndex], ParticleHandles[ParticleIndex + 1] }));
				}
			}

			// Treat particle0 like a kinematic floor with all the other particles sat on it
			void MakeFloor()
			{
				Evolution.SetParticleObjectState(ParticleHandles[0], EObjectStateType::Kinematic);

				for (int32 ParticleIndex = 0; ParticleIndex < ParticleHandles.Num() - 1; ++ParticleIndex)
				{
					ConstraintHandles.Add(Constraints.AddConstraint({ ParticleHandles[0], ParticleHandles[ParticleIndex + 1] }));
				}
			}

			void Advance()
			{
				Evolution.AdvanceOneTimeStep(FReal(1.0 / 60.0));
				++TickCount;
			}

			void AdvanceUntilSleeping()
			{
				const int32 MaxIterations = 50;
				const int32 MaxTickCount = TickCount + MaxIterations;
				bool bIsSleeping = false;
				while (!bIsSleeping && (TickCount < MaxTickCount))
				{
					Advance();

					bIsSleeping = true;
					for (FPBDRigidParticleHandle* ParticleHandle : ParticleHandles)
					{
						if (ParticleHandle->IsDynamic() && !ParticleHandle->IsSleeping())
						{
							bIsSleeping = false;
						}
					}
				}

				CHECK(bIsSleeping);
				CHECK(TickCount < MaxTickCount);
			}

			FParticleUniqueIndicesMultithreaded UniqueIndices;
			FPBDRigidsSOAs Particles;
			THandleArray<FChaosPhysicsMaterial> PhysicalMaterials;
			FPBDRigidsEvolutionGBF Evolution;

			FPBDNullConstraints Constraints;
			TArray<FPBDRigidParticleHandle*> ParticleHandles;
			TArray<FPBDNullConstraintHandle*> ConstraintHandles;
			Private::FPBDIslandManager* IslandManager;

			int32 TickCount;
		};
	}

	// Every test runs with partial island sleep off and on, and with p.Chaos.Solver.ConstraintGroups.ParallelMode 0 (serial)
	// and 2 (tasks). The scene-wide solve of the disabled island manager follows this mode, so this covers the
	// whole-container gather on the physics thread and the batched task pipeline. Mode 2 runs serially with one worker
	// thread, which is fine: the tests check the simulation result, not the path taken.

	// With the island manager disabled the chain is solved without a constraint graph and never sleeps.
	// Re-enabling the island manager rebuilds the graph on the next step and the chain sleeps as usual.
	//
	//		Ad - Bd - Cd - Dd  =>  (no graph, awake)  =>  As - Bs - Cs - Ds
	//
	TEST_CASE("DisableIslandManager - NoGraphNoSleep", "[Chaos][Island][DisableIslandManager][unit]")
	{
		const bool bPartialSleeping = GENERATE(false, true);
		const int32 ParallelMode = GENERATE(0, 2);
		FDisableIslandManagerTestCVars CVars(bPartialSleeping, ParallelMode);

		FDisableIslandManagerTestEvolution Test(4);
		Test.MakeChain();

		Test.Advance();
		CHECK(Test.IslandManager->GetNumIslands() == 1);
		CHECK(Test.Evolution.GetNumActiveConstraintGroups() == 1);
		CHECK(Test.Evolution.GetActiveConstraintGroup(0)->GetNumSolverConstraints() == 3);

		{
			FScopedDisableIslandManager DisableIslandManager(true);

			// Many more steps than the sleep counter threshold
			for (int32 StepIndex = 0; StepIndex < 100; ++StepIndex)
			{
				Test.Advance();
			}

			CHECK(Test.IslandManager->GetNumIslands() == 0);

			// Stats and debug draw read the scene-wide solve
			CHECK(Test.Evolution.GetNumActiveConstraintGroups() == 1);
			CHECK(Test.Evolution.GetActiveConstraintGroup(0)->GetNumSolverConstraints() == 3);
			for (FPBDRigidParticleHandle* ParticleHandle : Test.ParticleHandles)
			{
				CHECK_FALSE(ParticleHandle->IsSleeping());
			}
			for (FPBDNullConstraintHandle* ConstraintHandle : Test.ConstraintHandles)
			{
				CHECK_FALSE(ConstraintHandle->IsInConstraintGraph());
			}
		}

		Test.Advance();
		CHECK(Test.IslandManager->GetNumIslands() == 1);
		for (FPBDNullConstraintHandle* ConstraintHandle : Test.ConstraintHandles)
		{
			CHECK(ConstraintHandle->IsInConstraintGraph());
		}

		Test.AdvanceUntilSleeping();
		Test.Advance();
		CHECK(Test.Evolution.GetNumActiveConstraintGroups() == 0);
	}

	// Disabling the island manager wakes every sleeping particle, because nothing can wake them while it is off.
	// Re-enabling the island manager lets the chain sleep again.
	//
	//		As - Bs - Cs - Ds  =>  (no graph) Ad Bd Cd Dd  =>  As - Bs - Cs - Ds
	//
	TEST_CASE("DisableIslandManager - WakesSleepingParticles", "[Chaos][Island][DisableIslandManager][unit]")
	{
		const bool bPartialSleeping = GENERATE(false, true);
		const int32 ParallelMode = GENERATE(0, 2);
		FDisableIslandManagerTestCVars CVars(bPartialSleeping, ParallelMode);

		FDisableIslandManagerTestEvolution Test(4);
		Test.MakeChain();

		Test.AdvanceUntilSleeping();
		for (FPBDRigidParticleHandle* ParticleHandle : Test.ParticleHandles)
		{
			CHECK(ParticleHandle->IsSleeping());
		}

		{
			FScopedDisableIslandManager DisableIslandManager(true);

			Test.Advance();
			CHECK(Test.IslandManager->GetNumIslands() == 0);
			for (FPBDRigidParticleHandle* ParticleHandle : Test.ParticleHandles)
			{
				CHECK_FALSE(ParticleHandle->IsSleeping());
			}
		}

		Test.Advance();
		CHECK(Test.IslandManager->GetNumIslands() == 1);

		Test.AdvanceUntilSleeping();
	}

	// With the island manager disabled the scene-wide solve applies the graph's selection itself: disabled,
	// self-referencing and kinematic-only constraints are skipped. The null constraints have no solver, so this checks
	// that the selection and the solve pipeline run on such a container and the particles keep simulating without a graph.
	//
	//		Ak - Bd, Ak - Cd, Ak - Dd, Ak - Ed (floor), plus Ak - Ak, Bd - Bd, and Ak - Bd disabled
	//
	TEST_CASE("DisableIslandManager - SceneSolveConstraintSelection", "[Chaos][Island][DisableIslandManager][unit]")
	{
		const bool bPartialSleeping = GENERATE(false, true);
		const int32 ParallelMode = GENERATE(0, 2);
		FDisableIslandManagerTestCVars CVars(bPartialSleeping, ParallelMode);

		FDisableIslandManagerTestEvolution Test(5);
		Test.MakeFloor();

		Test.ConstraintHandles.Add(Test.Constraints.AddConstraint({ Test.ParticleHandles[0], Test.ParticleHandles[0] }));
		Test.ConstraintHandles.Add(Test.Constraints.AddConstraint({ Test.ParticleHandles[1], Test.ParticleHandles[1] }));
		Test.ConstraintHandles[0]->SetEnabled(false);

		FScopedDisableIslandManager DisableIslandManager(true);

		for (int32 StepIndex = 0; StepIndex < 10; ++StepIndex)
		{
			Test.Advance();
		}

		CHECK(Test.IslandManager->GetNumIslands() == 0);
		for (int32 ParticleIndex = 1; ParticleIndex < Test.ParticleHandles.Num(); ++ParticleIndex)
		{
			CHECK_FALSE(Test.ParticleHandles[ParticleIndex]->IsSleeping());
		}

		// No re-enable here: the island manager ensures on self-referencing constraints when it builds the graph
	}

	// With the island manager disabled and no constraints, the scene-wide solve has nothing to do and is skipped, as the
	// island groups are. The particles must still integrate exactly as with the island manager. Adding constraints later
	// brings the solve back on the next step.
	//
	//		Ad  Bd  Cd  Dd (moving, no constraints)  =>  Ad - Bd - Cd - Dd
	//
	TEST_CASE("DisableIslandManager - SceneSolveWithoutConstraints", "[Chaos][Island][DisableIslandManager][unit]")
	{
		const bool bPartialSleeping = GENERATE(false, true);
		const int32 ParallelMode = GENERATE(0, 2);
		FDisableIslandManagerTestCVars CVars(bPartialSleeping, ParallelMode);

		FDisableIslandManagerTestEvolution IslandTest(4);
		FDisableIslandManagerTestEvolution SceneSolveTest(4);
		for (int32 ParticleIndex = 0; ParticleIndex < SceneSolveTest.ParticleHandles.Num(); ++ParticleIndex)
		{
			const FVec3 Velocity(FReal(10 * (ParticleIndex + 1)), FReal(0), FReal(-5));
			IslandTest.ParticleHandles[ParticleIndex]->SetV(Velocity);
			SceneSolveTest.ParticleHandles[ParticleIndex]->SetV(Velocity);
		}

		const int32 NumSteps = 10;
		for (int32 StepIndex = 0; StepIndex < NumSteps; ++StepIndex)
		{
			IslandTest.Advance();
		}

		FScopedDisableIslandManager DisableIslandManager(true);
		for (int32 StepIndex = 0; StepIndex < NumSteps; ++StepIndex)
		{
			SceneSolveTest.Advance();
		}

		CHECK(SceneSolveTest.Evolution.GetNumActiveConstraintGroups() == 0);
		for (int32 ParticleIndex = 0; ParticleIndex < SceneSolveTest.ParticleHandles.Num(); ++ParticleIndex)
		{
			CHECK_FALSE(SceneSolveTest.ParticleHandles[ParticleIndex]->IsSleeping());
			CHECK(SceneSolveTest.ParticleHandles[ParticleIndex]->GetX() == IslandTest.ParticleHandles[ParticleIndex]->GetX());
			CHECK(SceneSolveTest.ParticleHandles[ParticleIndex]->GetV() == IslandTest.ParticleHandles[ParticleIndex]->GetV());
		}

		SceneSolveTest.MakeChain();
		SceneSolveTest.Advance();
		CHECK(SceneSolveTest.Evolution.GetNumActiveConstraintGroups() == 1);
		CHECK(SceneSolveTest.Evolution.GetActiveConstraintGroup(0)->GetNumSolverConstraints() == 3);
	}

	// Toggling the island manager while the particles move must not lose any state. The cvar goes on (scene-wide solve),
	// off (graph rebuilt from the containers), and on again (graph reset again). A reference evolution that always uses
	// the island manager moves the same chain. The null constraints have no solver, so both must match exactly in every step.
	//
	//		Ad - Bd - Cd - Dd (moving)  =>  on (no graph)  =>  off (1 island)  =>  on (no graph)
	//
	TEST_CASE("DisableIslandManager - ToggleOnOffOn", "[Chaos][Island][DisableIslandManager][unit]")
	{
		const bool bPartialSleeping = GENERATE(false, true);
		const int32 ParallelMode = GENERATE(0, 2);
		FDisableIslandManagerTestCVars CVars(bPartialSleeping, ParallelMode);

		FDisableIslandManagerTestEvolution ReferenceTest(4);
		FDisableIslandManagerTestEvolution ToggleTest(4);
		ReferenceTest.MakeChain();
		ToggleTest.MakeChain();

		// Fast enough that the island manager never puts the chain to sleep
		const FVec3 Velocity(FReal(10), FReal(0), FReal(-5));
		for (int32 ParticleIndex = 0; ParticleIndex < ToggleTest.ParticleHandles.Num(); ++ParticleIndex)
		{
			ReferenceTest.ParticleHandles[ParticleIndex]->SetV(Velocity);
			ToggleTest.ParticleHandles[ParticleIndex]->SetV(Velocity);
		}

		// The cvar is global: each evolution reads it in its own step. The reference uses the start value (island manager enabled).
		const auto AdvanceBoth = [&ReferenceTest, &ToggleTest](const bool bDisableIslandManager, const int32 NumSteps)
		{
			for (int32 StepIndex = 0; StepIndex < NumSteps; ++StepIndex)
			{
				ReferenceTest.Advance();

				FScopedDisableIslandManager DisableIslandManager(bDisableIslandManager);
				ToggleTest.Advance();
			}
		};

		const auto CheckSameMotion = [&ReferenceTest, &ToggleTest]()
		{
			for (int32 ParticleIndex = 0; ParticleIndex < ToggleTest.ParticleHandles.Num(); ++ParticleIndex)
			{
				CHECK_FALSE(ReferenceTest.ParticleHandles[ParticleIndex]->IsSleeping());
				CHECK_FALSE(ToggleTest.ParticleHandles[ParticleIndex]->IsSleeping());
				CHECK(ToggleTest.ParticleHandles[ParticleIndex]->GetX() == ReferenceTest.ParticleHandles[ParticleIndex]->GetX());
				CHECK(ToggleTest.ParticleHandles[ParticleIndex]->GetV() == ReferenceTest.ParticleHandles[ParticleIndex]->GetV());
			}
		};

		const auto CheckSceneWideSolve = [&ToggleTest]()
		{
			CHECK(ToggleTest.IslandManager->GetNumIslands() == 0);
			CHECK(ToggleTest.Evolution.GetNumActiveConstraintGroups() == 1);
			CHECK(ToggleTest.Evolution.GetActiveConstraintGroup(0)->GetNumSolverConstraints() == 3);
			for (FPBDNullConstraintHandle* ConstraintHandle : ToggleTest.ConstraintHandles)
			{
				CHECK_FALSE(ConstraintHandle->IsInConstraintGraph());
			}
		};

		const auto CheckIslandSolve = [&ToggleTest]()
		{
			CHECK(ToggleTest.IslandManager->GetNumIslands() == 1);
			CHECK(ToggleTest.Evolution.GetNumActiveConstraintGroups() == 1);
			CHECK(ToggleTest.Evolution.GetActiveConstraintGroup(0)->GetNumSolverConstraints() == 3);
			for (FPBDNullConstraintHandle* ConstraintHandle : ToggleTest.ConstraintHandles)
			{
				CHECK(ConstraintHandle->IsInConstraintGraph());
			}
		};

		// On
		AdvanceBoth(true, 10);
		CheckSceneWideSolve();
		CheckSameMotion();

		// Off: the graph is rebuilt in the first step
		AdvanceBoth(false, 1);
		CheckIslandSolve();
		CheckSameMotion();
		AdvanceBoth(false, 10);
		CheckIslandSolve();
		CheckSameMotion();

		// On again: the graph is reset in the first step
		AdvanceBoth(true, 1);
		CheckSceneWideSolve();
		CheckSameMotion();
		AdvanceBoth(true, 10);
		CheckSceneWideSolve();
		CheckSameMotion();
	}

	// The p.Chaos.Solver.IslandGroups.* cvars were renamed to p.Chaos.Solver.ConstraintGroups.*. The old names are
	// deprecated shadows: setting one must set the new cvar.
	TEST_CASE("ConstraintGroups - Deprecated IslandGroups cvar names forward to the new names", "[Chaos][Island][DisableIslandManager][unit]")
	{
		FCVarDisableDeprecationWarningScope DisableDeprecationWarnings;

		IConsoleVariable* NewCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("p.Chaos.Solver.ConstraintGroups.MaxWorkers"));
		IConsoleVariable* OldCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("p.Chaos.Solver.IslandGroups.MaxWorkers"));
		REQUIRE(NewCVar != nullptr);
		REQUIRE(OldCVar != nullptr);
		CHECK(OldCVar->IsDeprecated());

		const int32 DefaultMaxWorkers = NewCVar->GetInt();
		{
			FScopedCVar<int32> MaxWorkers(TEXT("p.Chaos.Solver.IslandGroups.MaxWorkers"), DefaultMaxWorkers + 3);
			CHECK(NewCVar->GetInt() == DefaultMaxWorkers + 3);
			CHECK(OldCVar->GetInt() == DefaultMaxWorkers + 3);
		}
		CHECK(NewCVar->GetInt() == DefaultMaxWorkers);
	}
}
