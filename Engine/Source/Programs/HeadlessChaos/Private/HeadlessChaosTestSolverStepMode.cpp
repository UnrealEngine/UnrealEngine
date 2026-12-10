// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Tests for how each EPhysicsSolverStepMode turns a game-thread delta into solver steps.

#include "HeadlessChaosTestUtility.h"
#include "Chaos/PBDRigidsEvolutionGBF.h"
#include "Chaos/SimCallbackObject.h"
#include "ChaosSolversModule.h"
#include "PBDRigidsSolver.h"

namespace ChaosTest
{
	namespace SolverStepModeTest
	{
		using namespace Chaos;

		constexpr FReal FixedDt = 1;

		/** Records the dt of every step the solver runs; single-threaded solvers only, so no locking. */
		struct FStepRecorderCallback : public TSimCallbackObject<>
		{
			TArray<FReal> StepDts;

			virtual void OnPreSimulate_Internal() override
			{
				StepDts.Add(GetDeltaTime_Internal());
			}
		};

		/** Restores the step-mode CVars so a failing test cannot leak them into the rest of the run. */
		struct FStepModeCVarScope
		{
			int32 SavedUseAsyncInterpolation;
			int32 SavedForceDisableAsyncPhysics;

			FStepModeCVarScope(int32 InUseAsyncInterpolation, int32 InForceDisableAsyncPhysics)
				: SavedUseAsyncInterpolation(Chaos::UseAsyncInterpolation)
				, SavedForceDisableAsyncPhysics(Chaos::ForceDisableAsyncPhysics)
			{
				Chaos::UseAsyncInterpolation = InUseAsyncInterpolation;
				Chaos::ForceDisableAsyncPhysics = InForceDisableAsyncPhysics;
			}

			~FStepModeCVarScope()
			{
				Chaos::UseAsyncInterpolation = SavedUseAsyncInterpolation;
				Chaos::ForceDisableAsyncPhysics = SavedForceDisableAsyncPhysics;
			}
		};

		FPBDRigidsSolver* CreateSteppingSolver()
		{
			FChaosSolversModule* Module = FChaosSolversModule::GetModule();
			FPBDRigidsSolver* Solver = Module->CreateSolver(nullptr, /*AsyncDt=*/-1);
			InitSolverSettings(Solver);
			Solver->SetThreadingMode_External(EThreadingModeTemp::SingleThread);
			return Solver;
		}

		void DestroySteppingSolver(FPBDRigidsSolver* Solver)
		{
			FChaosSolversModule::GetModule()->DestroySolver(Solver);
		}

		/** What one game-thread tick ran: every pushed step, and the dt of those the callbacks saw (callbacks skip zero-dt steps). */
		struct FTickSteps
		{
			int32 NumSteps = 0;
			TArray<FReal> CallbackStepDts;
		};

		FTickSteps TickAndRecordSteps(FPBDRigidsSolver* Solver, FStepRecorderCallback* Recorder, FReal Dt)
		{
			Recorder->StepDts.Reset();
			const int32 StepBefore = Solver->GetMarshallingManager().GetInternalStep_External();
			Solver->AdvanceAndDispatch_External(Dt);
			Solver->UpdateGameThreadStructures();

			FTickSteps Result;
			Result.NumSteps = Solver->GetMarshallingManager().GetInternalStep_External() - StepBefore;
			Result.CallbackStepDts = Recorder->StepDts;
			return Result;
		}

		/** Solver in InStepMode with a recorder, warmed up by one whole step so the recorder is registered. */
		FPBDRigidsSolver* CreateRecordingSolver(EPhysicsSolverStepMode InStepMode, FStepRecorderCallback*& OutRecorder, FReal InFixedDt = FixedDt)
		{
			FPBDRigidsSolver* Solver = CreateSteppingSolver();
			Solver->SetStepMode(InStepMode, InStepMode == EPhysicsSolverStepMode::VariableSync ? FReal(-1) : InFixedDt);
			OutRecorder = Solver->CreateAndRegisterSimCallbackObject_External<FStepRecorderCallback>();
			TickAndRecordSteps(Solver, OutRecorder, static_cast<FRealSingle>(InFixedDt));
			return Solver;
		}

		/** Ticks at a game-thread rate delivered as a float delta, as the engine does, and returns the steps each tick ran. */
		TArray<int32> TickAtRate(FPBDRigidsSolver* Solver, FStepRecorderCallback* Recorder, int32 GameThreadHz, int32 NumTicks)
		{
			const FReal GameThreadDt = static_cast<FRealSingle>(1.0 / GameThreadHz);
			TArray<int32> StepsPerTick;
			StepsPerTick.Reserve(NumTicks);
			for (int32 Tick = 0; Tick < NumTicks; ++Tick)
			{
				StepsPerTick.Add(TickAndRecordSteps(Solver, Recorder, GameThreadDt).NumSteps);
			}
			return StepsPerTick;
		}

		/** Every tick must run the step count of the repeating pattern, so no drift can build up over the run. */
		void ExpectRepeatingStepPattern(const TArray<int32>& StepsPerTick, const TArray<int32>& Pattern)
		{
			int32 FirstMismatch = INDEX_NONE;
			for (int32 Tick = 0; Tick < StepsPerTick.Num() && FirstMismatch == INDEX_NONE; ++Tick)
			{
				if (StepsPerTick[Tick] != Pattern[Tick % Pattern.Num()])
				{
					FirstMismatch = Tick;
				}
			}
			EXPECT_EQ(FirstMismatch, INDEX_NONE);
		}

		/** ExpectedDts lists every step the tick should run, zero-dt ones included. */
		void ExpectSteps(const FTickSteps& Steps, const TArray<FReal>& ExpectedDts)
		{
			EXPECT_EQ(Steps.NumSteps, ExpectedDts.Num());

			TArray<FReal> ExpectedCallbackDts;
			for (FReal ExpectedDt : ExpectedDts)
			{
				if (ExpectedDt > 0)
				{
					ExpectedCallbackDts.Add(ExpectedDt);
				}
			}

			ASSERT_EQ(Steps.CallbackStepDts.Num(), ExpectedCallbackDts.Num());
			for (int32 Idx = 0; Idx < ExpectedCallbackDts.Num(); ++Idx)
			{
				EXPECT_NEAR(Steps.CallbackStepDts[Idx], ExpectedCallbackDts[Idx], UE_KINDA_SMALL_NUMBER);
			}
		}

		GTEST_TEST(AllTraits, SolverStepMode_VariableSync)
		{
			FStepModeCVarScope CVarScope(/*UseAsyncInterpolation=*/1, /*ForceDisableAsyncPhysics=*/0);
			FStepRecorderCallback* Recorder = nullptr;
			FPBDRigidsSolver* Solver = CreateRecordingSolver(EPhysicsSolverStepMode::VariableSync, Recorder);

			EXPECT_EQ(Solver->GetStepMode(), EPhysicsSolverStepMode::VariableSync);
			EXPECT_FALSE(Solver->IsUsingFixedDt());
			EXPECT_FALSE(Solver->IsUsingAsyncResults());

			/** One step of the game-thread delta, whatever its size, including the zero-dt flush. */
			ExpectSteps(TickAndRecordSteps(Solver, Recorder, 2), { 2 });
			ExpectSteps(TickAndRecordSteps(Solver, Recorder, 0.5), { 0.5 });
			ExpectSteps(TickAndRecordSteps(Solver, Recorder, 0), { 0 });

			DestroySteppingSolver(Solver);
		}

		GTEST_TEST(AllTraits, SolverStepMode_FixedSync)
		{
			FStepModeCVarScope CVarScope(/*UseAsyncInterpolation=*/1, /*ForceDisableAsyncPhysics=*/0);
			FStepRecorderCallback* Recorder = nullptr;
			FPBDRigidsSolver* Solver = CreateRecordingSolver(EPhysicsSolverStepMode::FixedSync, Recorder);

			EXPECT_EQ(Solver->GetStepMode(), EPhysicsSolverStepMode::FixedSync);
			EXPECT_EQ(Solver->GetFixedDeltaTime(), FixedDt);
			EXPECT_TRUE(Solver->IsUsingFixedDt());
			EXPECT_FALSE(Solver->IsUsingAsyncResults());

			ExpectSteps(TickAndRecordSteps(Solver, Recorder, FixedDt), { FixedDt });
			ExpectSteps(TickAndRecordSteps(Solver, Recorder, 2 * FixedDt), { FixedDt, FixedDt });

			/** A fractional delta is banked until it covers a whole step. */
			ExpectSteps(TickAndRecordSteps(Solver, Recorder, 1.4 * FixedDt), { FixedDt });
			ExpectSteps(TickAndRecordSteps(Solver, Recorder, 0.4 * FixedDt), {});
			ExpectSteps(TickAndRecordSteps(Solver, Recorder, 0.4 * FixedDt), { FixedDt });

			/** Stock flush: a zero delta runs the banked remainder as one step. */
			ExpectSteps(TickAndRecordSteps(Solver, Recorder, 0), { 0.2 * FixedDt });

			/** Paused banks nothing and runs no step. */
			Solver->SetIsPaused_External(true);
			ExpectSteps(TickAndRecordSteps(Solver, Recorder, FixedDt), {});
			Solver->SetIsPaused_External(false);
			ExpectSteps(TickAndRecordSteps(Solver, Recorder, FixedDt), { FixedDt });

			DestroySteppingSolver(Solver);
		}

		GTEST_TEST(AllTraits, SolverStepMode_FixedSyncMatchingRate)
		{
			FStepModeCVarScope CVarScope(/*UseAsyncInterpolation=*/1, /*ForceDisableAsyncPhysics=*/0);

			/** A game thread at the fixed rate runs exactly one step per tick */
			for (int32 Hz : { 30, 45, 50, 60, 120 })
			{
				FStepRecorderCallback* Recorder = nullptr;
				FPBDRigidsSolver* Solver = CreateRecordingSolver(EPhysicsSolverStepMode::FixedSync, Recorder, 1.0 / Hz);
				ExpectRepeatingStepPattern(TickAtRate(Solver, Recorder, Hz, Hz * 120), { 1 });
				DestroySteppingSolver(Solver);
			}
		}

		GTEST_TEST(AllTraits, SolverStepMode_FixedSyncVariableRate)
		{
			FStepModeCVarScope CVarScope(/*UseAsyncInterpolation=*/1, /*ForceDisableAsyncPhysics=*/0);

			struct FRateCase
			{
				int32 FixedHz;
				int32 GameThreadHz;
			};

			/** Which tick a step boundary lands on is float rounding, so only the step size, the per-tick bounds and the drift over a minute are pinned. */
			const TArray<FRateCase> Cases = { { 60, 30 }, { 60, 45 }, { 60, 90 }, { 60, 144 }, { 45, 60 } };

			for (const FRateCase& Case : Cases)
			{
				const FReal CaseFixedDt = 1.0 / Case.FixedHz;
				const FReal StepsPerTick = static_cast<FReal>(Case.FixedHz) / Case.GameThreadHz;
				const int32 MinStepsPerTick = FMath::FloorToInt32(StepsPerTick);
				const int32 MaxStepsPerTick = FMath::CeilToInt32(StepsPerTick);
				const int32 NumTicks = Case.GameThreadHz * 60;
				const FReal GameThreadDt = static_cast<FRealSingle>(1.0 / Case.GameThreadHz);

				FStepRecorderCallback* Recorder = nullptr;
				FPBDRigidsSolver* Solver = CreateRecordingSolver(EPhysicsSolverStepMode::FixedSync, Recorder, CaseFixedDt);

				int32 TotalSteps = 0;
				int32 NumTicksOutOfBounds = 0;
				int32 NumPartialSteps = 0;
				for (int32 Tick = 0; Tick < NumTicks; ++Tick)
				{
					const FTickSteps Steps = TickAndRecordSteps(Solver, Recorder, GameThreadDt);
					TotalSteps += Steps.NumSteps;
					NumTicksOutOfBounds += (Steps.NumSteps < MinStepsPerTick || Steps.NumSteps > MaxStepsPerTick) ? 1 : 0;
					for (FReal StepDt : Steps.CallbackStepDts)
					{
						NumPartialSteps += FMath::IsNearlyEqual(StepDt, CaseFixedDt, UE_KINDA_SMALL_NUMBER) ? 0 : 1;
					}
				}

				EXPECT_EQ(NumTicksOutOfBounds, 0);
				EXPECT_EQ(NumPartialSteps, 0);
				EXPECT_NEAR(TotalSteps, Case.FixedHz * 60, 1);
				EXPECT_GE(Solver->GetAccumulatedTime(), 0);
				EXPECT_LT(Solver->GetAccumulatedTime(), CaseFixedDt);
				DestroySteppingSolver(Solver);
			}
		}

		GTEST_TEST(AllTraits, SolverStepMode_FixedAsyncInterpolated)
		{
			FStepModeCVarScope CVarScope(/*UseAsyncInterpolation=*/1, /*ForceDisableAsyncPhysics=*/0);
			FStepRecorderCallback* Recorder = nullptr;
			FPBDRigidsSolver* Solver = CreateRecordingSolver(EPhysicsSolverStepMode::FixedAsync, Recorder);

			EXPECT_EQ(Solver->GetStepMode(), EPhysicsSolverStepMode::FixedAsync);
			EXPECT_TRUE(Solver->IsUsingFixedDt());
			EXPECT_TRUE(Solver->IsUsingAsyncResults());

			ExpectSteps(TickAndRecordSteps(Solver, Recorder, 2 * FixedDt), { FixedDt, FixedDt });

			/** Stock accumulator: a fractional delta is banked until it covers a whole step. */
			ExpectSteps(TickAndRecordSteps(Solver, Recorder, 0.5 * FixedDt), {});
			ExpectSteps(TickAndRecordSteps(Solver, Recorder, 0.5 * FixedDt), { FixedDt });

			/** Stock flush: a zero delta runs the banked remainder as one step. */
			ExpectSteps(TickAndRecordSteps(Solver, Recorder, 0.25 * FixedDt), {});
			ExpectSteps(TickAndRecordSteps(Solver, Recorder, 0), { 0.25 * FixedDt });

			DestroySteppingSolver(Solver);
		}

		GTEST_TEST(AllTraits, SolverStepMode_FixedAsyncNotInterpolated)
		{
			FStepModeCVarScope CVarScope(/*UseAsyncInterpolation=*/0, /*ForceDisableAsyncPhysics=*/0);
			FStepRecorderCallback* Recorder = nullptr;
			FPBDRigidsSolver* Solver = CreateRecordingSolver(EPhysicsSolverStepMode::FixedAsync, Recorder);

			/** p.UseAsyncInterpolation 0 keeps async results but steps at the game-thread delta. */
			EXPECT_FALSE(Solver->IsUsingFixedDt());
			EXPECT_TRUE(Solver->IsUsingAsyncResults());

			ExpectSteps(TickAndRecordSteps(Solver, Recorder, 2 * FixedDt), { 2 * FixedDt });
			ExpectSteps(TickAndRecordSteps(Solver, Recorder, 0.5 * FixedDt), { 0.5 * FixedDt });
			ExpectSteps(TickAndRecordSteps(Solver, Recorder, 0), { 0 });

			DestroySteppingSolver(Solver);
		}

		GTEST_TEST(AllTraits, SolverStepMode_ForceDisableAsyncPhysics)
		{
			FStepModeCVarScope CVarScope(/*UseAsyncInterpolation=*/1, /*ForceDisableAsyncPhysics=*/1);

			/** Every configured mode falls back to one variable step of the game-thread delta. */
			for (EPhysicsSolverStepMode StepMode : { EPhysicsSolverStepMode::FixedSync, EPhysicsSolverStepMode::FixedAsync })
			{
				FStepRecorderCallback* Recorder = nullptr;
				FPBDRigidsSolver* Solver = CreateRecordingSolver(StepMode, Recorder);

				EXPECT_EQ(Solver->GetStepMode(), StepMode);
				EXPECT_FALSE(Solver->IsUsingFixedDt());
				EXPECT_FALSE(Solver->IsUsingAsyncResults());

				ExpectSteps(TickAndRecordSteps(Solver, Recorder, 2 * FixedDt), { 2 * FixedDt });
				ExpectSteps(TickAndRecordSteps(Solver, Recorder, 0.5 * FixedDt), { 0.5 * FixedDt });

				DestroySteppingSolver(Solver);
			}
		}

		GTEST_TEST(AllTraits, SolverStepMode_LegacyApiMapping)
		{
			FStepModeCVarScope CVarScope(/*UseAsyncInterpolation=*/1, /*ForceDisableAsyncPhysics=*/0);

			/** The constructor maps a non-negative async dt to FixedAsync and a negative one to VariableSync. */
			FChaosSolversModule* Module = FChaosSolversModule::GetModule();
			FPBDRigidsSolver* AsyncSolver = Module->CreateSolver(nullptr, /*AsyncDt=*/0.5);
			EXPECT_EQ(AsyncSolver->GetStepMode(), EPhysicsSolverStepMode::FixedAsync);
			EXPECT_EQ(AsyncSolver->GetFixedDeltaTime(), FReal(0.5));
			Module->DestroySolver(AsyncSolver);

			FPBDRigidsSolver* Solver = CreateSteppingSolver();
			EXPECT_EQ(Solver->GetStepMode(), EPhysicsSolverStepMode::VariableSync);

			Solver->EnableAsyncMode(0.5);
			EXPECT_EQ(Solver->GetStepMode(), EPhysicsSolverStepMode::FixedAsync);
			EXPECT_EQ(Solver->GetAsyncDeltaTime(), FReal(0.5));

			Solver->DisableAsyncMode();
			EXPECT_EQ(Solver->GetStepMode(), EPhysicsSolverStepMode::VariableSync);
			EXPECT_LT(Solver->GetFixedDeltaTime(), FReal(0));

			PRAGMA_DISABLE_DEPRECATION_WARNINGS
			Solver->SetAsyncDeltaTime(0.25);
			EXPECT_EQ(Solver->GetStepMode(), EPhysicsSolverStepMode::FixedAsync);
			EXPECT_EQ(Solver->GetFixedDeltaTime(), FReal(0.25));

			Solver->SetAsyncDeltaTime(-1);
			EXPECT_EQ(Solver->GetStepMode(), EPhysicsSolverStepMode::VariableSync);
			PRAGMA_ENABLE_DEPRECATION_WARNINGS

			/** SetFixedDeltaTime changes the step and leaves the mode alone. */
			Solver->SetStepMode(EPhysicsSolverStepMode::FixedSync, FixedDt);
			Solver->SetFixedDeltaTime(0.5);
			EXPECT_EQ(Solver->GetStepMode(), EPhysicsSolverStepMode::FixedSync);
			EXPECT_EQ(Solver->GetFixedDeltaTime(), FReal(0.5));

			DestroySteppingSolver(Solver);
		}
	}
}
