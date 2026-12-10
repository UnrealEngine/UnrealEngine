// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "Chaos/Evolution/ConstraintGroupSolverTasks.h"

#include "Async/TaskGraphInterfaces.h"
#include "Chaos/Evolution/ConstraintGroupSolver.h"
#include "Chaos/Framework/Parallel.h"
#include "ChaosLog.h"
#include "ChaosStats.h"
#include "Containers/Array.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformAtomics.h"
#include "HAL/PlatformTime.h"
#include "Misc/App.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "ProfilingDebugging/CsvProfiler.h"
#include "Tasks/Task.h"

namespace Chaos::CVars
{
	// Different parallelism modes:
	//   0: Single-Threaded
	//   1: Parallel-For
	//   2: Tasks
	int32 GConstraintGroupsParallelMode = 2;
	FAutoConsoleVariableRef GCVarConstraintGroupsParallelMode(TEXT("p.Chaos.Solver.ConstraintGroups.ParallelMode"), GConstraintGroupsParallelMode, TEXT("0: Single-Threaded; 1: Parallel-For (p.Chaos.Solver.DisableIslandManager 0 only); 2: Tasks. [def:2]"));

	// Cvar to control the number of constraint groups used in the solver. The total number will be NumThreads * GConstraintGroupsWorkerMultiplier
	FRealSingle GConstraintGroupsWorkerMultiplier = 1;
	FAutoConsoleVariableRef GCVarConstraintGroupsWorkerThreadMultiplier(TEXT("p.Chaos.Solver.ConstraintGroups.WorkerMultiplier"), GConstraintGroupsWorkerMultiplier, TEXT("Total number of constraint groups in the solver will be NumWorkerThreads * WorkerThreadMultiplier. [def:1]"));

	// Do not use more worker threads than this for the main solve (0 for unlimited)
	int32 GConstraintGroupsMaxWorkers = 0;
	FAutoConsoleVariableRef GCVarConstraintGroupsMaxWorkers(TEXT("p.Chaos.Solver.ConstraintGroups.MaxWorkers"), GConstraintGroupsMaxWorkers, TEXT("The maximum number of worker threads to use (0 means unlimited)"));

	// We want a minimum number of constraints to gather/solve/scatter on each thread. This prevents us running too many tiny tasks on a many-core machine
	int32 GConstraintGroupsMinConstraintsPerWorker = 50;
	FAutoConsoleVariableRef GCVarConstraintGroupsMinConstraintsPerWorker(TEXT("p.Chaos.Solver.ConstraintGroups.MinConstraintsPerWorker"), GConstraintGroupsMinConstraintsPerWorker, TEXT("The minimum number of constraints we want per worker thread"));

	// We want a minimum number of bodies to gather on each thread. This prevents us running too many tiny tasks on a many-core machine
	int32 GConstraintGroupsMinBodiesPerWorker = 50;
	FAutoConsoleVariableRef GCVarConstraintGroupsMinBodiesPerWorker(TEXT("p.Chaos.Solver.ConstraintGroups.MinBodiesPerWorker"), GConstraintGroupsMinBodiesPerWorker, TEXT("The minimum number of bodies we want per worker thread"));

	// How the phase stats of the task-parallel solve combine the constraint groups of a step.
	bool GConstraintGroupsStatsUseMaxOverGroups = true;
	FAutoConsoleVariableRef GCVarConstraintGroupsStatsUseMaxOverGroups(TEXT("p.Chaos.Solver.ConstraintGroups.StatsUseMaxOverGroups"), GConstraintGroupsStatsUseMaxOverGroups, TEXT("Gather, ApplyConstraints, and Scatter stats of the parallel solve. false: sum of the constraint group wall times. true: longest constraint group wall time."));

	// The old names, from before the island groups and the scene-wide solve shared these settings
	FAutoConsoleVariableDeprecated GCVarIslandGroupsParallelModeDeprecated(TEXT("p.Chaos.Solver.IslandGroups.ParallelMode"), TEXT("p.Chaos.Solver.ConstraintGroups.ParallelMode"), TEXT("6.0"), EShadowCVarBehavior::Warn);
	FAutoConsoleVariableDeprecated GCVarIslandGroupsWorkerMultiplierDeprecated(TEXT("p.Chaos.Solver.IslandGroups.WorkerMultiplier"), TEXT("p.Chaos.Solver.ConstraintGroups.WorkerMultiplier"), TEXT("6.0"), EShadowCVarBehavior::Warn);
	FAutoConsoleVariableDeprecated GCVarIslandGroupsMaxWorkersDeprecated(TEXT("p.Chaos.Solver.IslandGroups.MaxWorkers"), TEXT("p.Chaos.Solver.ConstraintGroups.MaxWorkers"), TEXT("6.0"), EShadowCVarBehavior::Warn);
	FAutoConsoleVariableDeprecated GCVarIslandGroupsMinConstraintsPerWorkerDeprecated(TEXT("p.Chaos.Solver.IslandGroups.MinConstraintsPerWorker"), TEXT("p.Chaos.Solver.ConstraintGroups.MinConstraintsPerWorker"), TEXT("6.0"), EShadowCVarBehavior::Warn);
	FAutoConsoleVariableDeprecated GCVarIslandGroupsMinBodiesPerWorkerDeprecated(TEXT("p.Chaos.Solver.IslandGroups.MinBodiesPerWorker"), TEXT("p.Chaos.Solver.ConstraintGroups.MinBodiesPerWorker"), TEXT("6.0"), EShadowCVarBehavior::Warn);
	FAutoConsoleVariableDeprecated GCVarIslandGroupsStatsUseMaxOverGroupsDeprecated(TEXT("p.Chaos.Solver.IslandGroups.StatsUseMaxOverGroups"), TEXT("p.Chaos.Solver.ConstraintGroups.StatsUseMaxOverGroups"), TEXT("6.0"), EShadowCVarBehavior::Warn);
}

namespace Chaos::Private
{
	int32 FConstraintGroupSolveParallelism::ComputeNumWorkerThreads()
	{
		// Check for use of the "-onethread" command line arg, and physics threading disabled (GetNumWorkerThreads() is not affected by these)
		// @todo(chaos): is the number of worker threads a good indicator of how many threads we get in the solver loop? (Currently uses ParallelFor)
		return (FApp::ShouldUseThreadingForPerformance() && !bSingleWorkerPhysics) ? FMath::Min(FTaskGraphInterface::Get().GetNumWorkerThreads(), Chaos::MaxNumWorkers) : 0;
	}

	int32 FConstraintGroupSolveParallelism::ComputeNumSolveGroups(const int32 NumWorkerThreads)
	{
		const int32 MaxSolveGroups = (CVars::GConstraintGroupsMaxWorkers > 0) ? CVars::GConstraintGroupsMaxWorkers : TNumericLimits<int32>::Max();
		return FMath::Clamp(FMath::CeilToInt32(FReal(NumWorkerThreads) * CVars::GConstraintGroupsWorkerMultiplier), 1, MaxSolveGroups);
	}

	int32 FConstraintGroupSolveParallelism::GetParallelMode(const int32 NumSolveGroups)
	{
		const bool bSingleThreaded = bSingleWorkerPhysics || (NumSolveGroups == 1);
		return bSingleThreaded ? 0 : CVars::GConstraintGroupsParallelMode;
	}

	bool FConstraintGroupSolveParallelism::UseTaskSolve(const int32 NumSolveGroups)
	{
		return GetParallelMode(NumSolveGroups) == 2;
	}

	FConstraintGroupSolveTaskTargets FConstraintGroupSolveParallelism::ComputeTaskTargets(const int32 NumBodies, const int32 NumConstraints, const int32 NumGroups)
	{
		FConstraintGroupSolveTaskTargets TaskTargets;
		TaskTargets.NumConstraintsPerTask = NumConstraints / FMath::Max(1, NumGroups) + 1;
		TaskTargets.NumBodiesPerTask = NumBodies / FMath::Max(1, NumGroups) + 1;

		// We want to gather or solve a minimum number of bodies and constraints per task if possible.
		// There's no point creating 100 tasks if each task only processes one constraint - the task overhead would outweigh the benefits of going wide.
		// @todo(chaos): we may want to consider separating the gather task count from the number of island groups by adding a second multiplier.
		TaskTargets.NumConstraintsPerTask = FMath::Max(TaskTargets.NumConstraintsPerTask, CVars::GConstraintGroupsMinConstraintsPerWorker);
		TaskTargets.NumBodiesPerTask = FMath::Max(TaskTargets.NumBodiesPerTask, CVars::GConstraintGroupsMinBodiesPerWorker);
		return TaskTargets;
	}

	bool FConstraintGroupSolveParallelism::StatsUseMaxOverGroups()
	{
		return CVars::GConstraintGroupsStatsUseMaxOverGroups;
	}

#if STATS || CSV_PROFILER_STATS
	namespace
	{
		// Stores the latest of two time stamps. The tasks of a phase finish in any order and on any thread.
		void StoreLatestCycles(int64& Target, const int64 Cycles)
		{
			int64 Current = FPlatformAtomics::AtomicRead(&Target);
			while (Cycles > Current)
			{
				const int64 Previous = FPlatformAtomics::InterlockedCompareExchange(&Target, Cycles, Current);
				if (Previous == Current)
				{
					break;
				}
				Current = Previous;
			}
		}
	}

	void FConstraintGroupSolvePhaseTimings::Begin(const int32 NumGroups)
	{
		// The phase timings cost an extra task per group and an atomic store per task, so they run only while a
		// stats or CSV consumer is active. Tested once per step, the tasks read the result. The CSV capture state
		// is game thread only, so the physics thread tests the category flag. The CSV stats check the capture themselves.
#if STATS
		const bool bStatsActive = FThreadStats::IsCollectingData();
#else
		const bool bStatsActive = false;
#endif
#if CSV_PROFILER_STATS
		const bool bCsvActive = FCsvProfiler::Get()->IsCategoryEnabled(CSV_CATEGORY_INDEX(PhysicsVerbose));
#else
		const bool bCsvActive = false;
#endif
		bRecording = bStatsActive || bCsvActive;
		GroupTimings.Reset();
		if (bRecording)
		{
			GroupTimings.AddDefaulted(NumGroups);
		}
	}

	FConstraintGroupSolvePhaseCallback FConstraintGroupSolvePhaseTimings::MakeCallback(const int32 GroupIndex)
	{
		if (!bRecording)
		{
			return FConstraintGroupSolvePhaseCallback();
		}

		return [this, GroupIndex](const EConstraintGroupSolvePhase Phase)
		{
			RecordPhaseTime(GroupIndex, Phase);
		};
	}

	void FConstraintGroupSolvePhaseTimings::RecordPhaseTime(const int32 GroupIndex, const EConstraintGroupSolvePhase Phase)
	{
		if (bRecording && GroupTimings.IsValidIndex(GroupIndex))
		{
			StoreLatestCycles(GroupTimings[GroupIndex][Phase], FPlatformTime::Cycles64());
		}
	}

	void FConstraintGroupSolvePhaseTimings::RecordStats(const bool bUseMaxOverGroups)
	{
		if (!bRecording)
		{
			return;
		}

		// The phases of a group follow each other, so the wall time of a phase is the difference of two end times.
		// The stats combine these wall times over the groups, as a sum or as the longest one. They never sum the
		// task times of a group.
		const auto Combine = [bUseMaxOverGroups](int64& Total, const int64 Cycles)
		{
			Total = bUseMaxOverGroups ? FMath::Max(Total, Cycles) : (Total + Cycles);
		};

		int64 GatherPrepareCycles = 0;
		int64 GatherBodiesCycles = 0;
		int64 GatherConstraintsCycles = 0;
		int64 ApplyConstraintsCycles = 0;
		int64 ScatterConstraintsCycles = 0;
		int64 ScatterBodiesCycles = 0;
		for (const FGroupTimings& Timings : GroupTimings)
		{
			// A phase without tasks keeps an end time of 0. It then takes the end time of the phase before it.
			const int64 GatherPrepareStart = Timings[EConstraintGroupSolvePhase::GatherPrepareStart];
			const int64 GatherPrepareEnd = FMath::Max(Timings[EConstraintGroupSolvePhase::GatherPrepareEnd], GatherPrepareStart);
			const int64 GatherBodiesEnd = FMath::Max(Timings[EConstraintGroupSolvePhase::GatherBodiesEnd], GatherPrepareEnd);
			const int64 GatherConstraintsEnd = FMath::Max(Timings[EConstraintGroupSolvePhase::GatherConstraintsEnd], GatherBodiesEnd);
			const int64 SolveEnd = FMath::Max(Timings[EConstraintGroupSolvePhase::SolveEnd], GatherConstraintsEnd);
			const int64 ScatterConstraintsEnd = FMath::Max(Timings[EConstraintGroupSolvePhase::ScatterConstraintsEnd], SolveEnd);
			const int64 ScatterBodiesEnd = FMath::Max(Timings[EConstraintGroupSolvePhase::ScatterBodiesEnd], ScatterConstraintsEnd);

			Combine(GatherPrepareCycles, GatherPrepareEnd - GatherPrepareStart);
			Combine(GatherBodiesCycles, GatherBodiesEnd - GatherPrepareEnd);
			Combine(GatherConstraintsCycles, GatherConstraintsEnd - GatherBodiesEnd);
			Combine(ApplyConstraintsCycles, SolveEnd - GatherConstraintsEnd);
			Combine(ScatterConstraintsCycles, ScatterConstraintsEnd - SolveEnd);
			Combine(ScatterBodiesCycles, ScatterBodiesEnd - ScatterConstraintsEnd);
		}

		// Gather and Scatter are the sum of their phases in both modes, so their exclusive time stays zero.
		const int64 GatherCycles = GatherPrepareCycles + GatherBodiesCycles + GatherConstraintsCycles;
		const int64 ScatterCycles = ScatterConstraintsCycles + ScatterBodiesCycles;

#if CSV_PROFILER_STATS
		CSV_CUSTOM_STAT(PhysicsVerbose, PerIslandSolve_Gather, float(FPlatformTime::ToMilliseconds64(GatherCycles)), ECsvCustomStatOp::Accumulate);
		CSV_CUSTOM_STAT(PhysicsVerbose, Gather_Prepare, float(FPlatformTime::ToMilliseconds64(GatherPrepareCycles)), ECsvCustomStatOp::Accumulate);
		CSV_CUSTOM_STAT(PhysicsVerbose, Gather_Bodies, float(FPlatformTime::ToMilliseconds64(GatherBodiesCycles)), ECsvCustomStatOp::Accumulate);
		CSV_CUSTOM_STAT(PhysicsVerbose, Gather_Constraints, float(FPlatformTime::ToMilliseconds64(GatherConstraintsCycles)), ECsvCustomStatOp::Accumulate);
		CSV_CUSTOM_STAT(PhysicsVerbose, PerIslandSolve_ApplyConstraints, float(FPlatformTime::ToMilliseconds64(ApplyConstraintsCycles)), ECsvCustomStatOp::Accumulate);
		CSV_CUSTOM_STAT(PhysicsVerbose, PerIslandSolve_Scatter, float(FPlatformTime::ToMilliseconds64(ScatterCycles)), ECsvCustomStatOp::Accumulate);
		CSV_CUSTOM_STAT(PhysicsVerbose, Scatter_Constraints, float(FPlatformTime::ToMilliseconds64(ScatterConstraintsCycles)), ECsvCustomStatOp::Accumulate);
		CSV_CUSTOM_STAT(PhysicsVerbose, Scatter_Bodies, float(FPlatformTime::ToMilliseconds64(ScatterBodiesCycles)), ECsvCustomStatOp::Accumulate);
#endif

#if STATS
		// The cycle counter table only lists scopes. Each phase is reported as one scope on this thread with the start
		// message set back by the summed duration, so the stats thread pairs it like a normal scope. The messages
		// stay in the packet of the open SolveConstraints scope. The detail scopes are nested in Gather and Scatter.
		if (FThreadStats::IsCollectingData())
		{
			// The stats thread pairs scopes in FPlatformTime::Cycles() units.
			// The phase durations are Cycles64() differences.
			// Convert between units on platform where necessary.
			const double CyclesPerCycle64 = FPlatformTime::GetSecondsPerCycle64() / FPlatformTime::GetSecondsPerCycle();
			const uint32 EndCycles = FPlatformTime::Cycles();
			const auto BeginScope = [EndCycles, CyclesPerCycle64](const FName StatName, const int64 Cycles64)
			{
				const uint32 DurationCycles = uint32(double(Cycles64) * CyclesPerCycle64);
				FThreadStats::AddMessage(StatName, EStatOperation::CycleScopeStart, int64(EndCycles - DurationCycles), true);
			};
			const auto EndScope = [EndCycles](const FName StatName)
			{
				FThreadStats::AddMessage(StatName, EStatOperation::CycleScopeEnd, int64(EndCycles), true);
			};

			BeginScope(GET_STATFNAME(STAT_Evolution_Gather), GatherCycles);
			BeginScope(GET_STATFNAME(STAT_Evolution_Gather_Prepare), GatherPrepareCycles);
			EndScope(GET_STATFNAME(STAT_Evolution_Gather_Prepare));
			BeginScope(GET_STATFNAME(STAT_Evolution_Gather_Bodies), GatherBodiesCycles);
			EndScope(GET_STATFNAME(STAT_Evolution_Gather_Bodies));
			BeginScope(GET_STATFNAME(STAT_Evolution_Gather_Constraints), GatherConstraintsCycles);
			EndScope(GET_STATFNAME(STAT_Evolution_Gather_Constraints));
			EndScope(GET_STATFNAME(STAT_Evolution_Gather));

			BeginScope(GET_STATFNAME(STAT_Evolution_ApplyConstraints), ApplyConstraintsCycles);
			EndScope(GET_STATFNAME(STAT_Evolution_ApplyConstraints));

			BeginScope(GET_STATFNAME(STAT_Evolution_Scatter), ScatterCycles);
			BeginScope(GET_STATFNAME(STAT_Evolution_Scatter_Constraints), ScatterConstraintsCycles);
			EndScope(GET_STATFNAME(STAT_Evolution_Scatter_Constraints));
			BeginScope(GET_STATFNAME(STAT_Evolution_Scatter_Bodies), ScatterBodiesCycles);
			EndScope(GET_STATFNAME(STAT_Evolution_Scatter_Bodies));
			EndScope(GET_STATFNAME(STAT_Evolution_Scatter));
		}
#endif
	}
#else
	void FConstraintGroupSolvePhaseTimings::Begin(const int32 NumGroups)
	{
	}

	FConstraintGroupSolvePhaseCallback FConstraintGroupSolvePhaseTimings::MakeCallback(const int32 GroupIndex)
	{
		return FConstraintGroupSolvePhaseCallback();
	}

	void FConstraintGroupSolvePhaseTimings::RecordStats(const bool bUseMaxOverGroups)
	{
	}
#endif

	namespace
	{
		template<typename TLambda>
		TArray<UE::Tasks::FTask> DispatchBatchedTasks(
			TLambda BatchedTask,
			const int32 NumTasks,
			const int32 NumItemsPerTask,
			const int32 NumItems,
			const FReal Dt,
			const TArray<UE::Tasks::FTask>& Prereqs)
		{
			TArray<UE::Tasks::FTask> BatchedTasks;
			BatchedTasks.Reserve(NumTasks);
			for (int32 BeginIndex = 0; BeginIndex < NumItems; BeginIndex += NumItemsPerTask)
			{
				const int32 EndIndex = FMath::Min(BeginIndex + NumItemsPerTask, NumItems);
				BatchedTasks.Add(UE::Tasks::Launch(UE_SOURCE_LOCATION,
					[BatchedTask, BeginIndex, EndIndex, Dt]()
					{
						BatchedTask(Dt, BeginIndex, EndIndex);
					},
					Prereqs, LowLevelTasks::ETaskPriority::High));
			}
			return BatchedTasks;
		}

		// The solve step of the task pipeline. Nests the parallel solver tasks into the calling task.
		void SolveGroupConstraintsCalledFromTask(FPBDConstraintGroupSolver& Solver, const FReal Dt, const FConstraintGroupSolvePhaseCallback& OnPhase)
		{
			CSV_SCOPED_TIMING_STAT(Chaos, ApplyConstraints);

			if (Solver.SolveInParallel())
			{
				const TArray<UE::Tasks::FTask>& FinalTasks = Solver.ApplyConstraintsParallelTasks(Dt);

				if (OnPhase)
				{
					// The solver tasks outlive this task, so only a task that depends on all of them can stamp the end of the solve
					UE::Tasks::FTask SolveDoneTask = UE::Tasks::Launch(UE_SOURCE_LOCATION,
						[OnPhase]()
						{
							OnPhase(EConstraintGroupSolvePhase::SolveEnd);
						},
						FinalTasks, LowLevelTasks::ETaskPriority::High);

					UE::Tasks::AddNested(SolveDoneTask);
					return;
				}

				for (const UE::Tasks::FTask& FinalTask : FinalTasks)
				{
					UE::Tasks::AddNested(FinalTask);
				}
			}
			else
			{
				SolveGroupConstraintsSerial(Solver, Dt);
				if (OnPhase)
				{
					OnPhase(EConstraintGroupSolvePhase::SolveEnd);
				}
			}
		}
	}

	void SolveGroupConstraintsSerial(FPBDConstraintGroupSolver& Solver, const FReal Dt)
	{
		CSV_SCOPED_TIMING_STAT(Chaos, ApplyConstraints);

		{
			SCOPE_CYCLE_COUNTER(STAT_Evolution_ApplyConstraintsPhase1);
			CSV_SCOPED_TIMING_STAT(PhysicsVerbose, ApplyConstraints_ApplyConstraintsPhase1);

			Solver.PreApplyPositionConstraints(Dt);
			Solver.ApplyPositionConstraints(Dt);
		}
		{
			SCOPE_CYCLE_COUNTER(STAT_Evolution_ApplyConstraintsPhase2);
			CSV_SCOPED_TIMING_STAT(PhysicsVerbose, ApplyConstraints_ApplyConstraintsPhase2);

			Solver.PreApplyVelocityConstraints(Dt);
			Solver.ApplyVelocityConstraints(Dt);
		}
		{
			SCOPE_CYCLE_COUNTER(STAT_Evolution_ApplyConstraintsPhase3);
			CSV_SCOPED_TIMING_STAT(PhysicsVerbose, ApplyConstraints_ApplyConstraintsPhase3);

			Solver.PreApplyProjectionConstraints(Dt);
			Solver.ApplyProjectionConstraints(Dt);
		}
	}

	void SolveGroupConstraints(FPBDConstraintGroupSolver& Solver, const FReal Dt)
	{
		CSV_SCOPED_TIMING_STAT(Chaos, ApplyConstraints);

		if (Solver.SolveInParallel())
		{
			UE::Tasks::Wait(Solver.ApplyConstraintsParallelTasks(Dt));
		}
		else
		{
			SolveGroupConstraintsSerial(Solver, Dt);
		}
	}

	void SolveConstraintGroupSerial(FPBDConstraintGroupSolver& Solver, const FReal Dt)
	{
		{
			SCOPE_CYCLE_COUNTER(STAT_Evolution_Gather);
			CSV_SCOPED_TIMING_STAT(PhysicsVerbose, PerIslandSolve_Gather);
			{
				SCOPE_CYCLE_COUNTER(STAT_Evolution_Gather_Prepare);
				CSV_SCOPED_TIMING_STAT(PhysicsVerbose, Gather_Prepare);
				Solver.AddConstraintsAndBodies();
			}

			{
				SCOPE_CYCLE_COUNTER(STAT_Evolution_Gather_Bodies);
				CSV_SCOPED_TIMING_STAT(PhysicsVerbose, Gather_Bodies);
				Solver.GatherBodies(Dt, 0, Solver.GetNumSolverBodies());
			}

			{
				SCOPE_CYCLE_COUNTER(STAT_Evolution_Gather_Constraints);
				CSV_SCOPED_TIMING_STAT(PhysicsVerbose, Gather_Constraints);
				Solver.GatherConstraints(Dt, 0, Solver.GetNumSolverConstraints());
			}
		}

		{
			SCOPE_CYCLE_COUNTER(STAT_Evolution_ApplyConstraints);
			CSV_SCOPED_TIMING_STAT(PhysicsVerbose, PerIslandSolve_ApplyConstraints);
			SolveGroupConstraints(Solver, Dt);
		}

		{
			SCOPE_CYCLE_COUNTER(STAT_Evolution_Scatter);
			CSV_SCOPED_TIMING_STAT(PhysicsVerbose, PerIslandSolve_Scatter);
			{
				SCOPE_CYCLE_COUNTER(STAT_Evolution_Scatter_Constraints);
				CSV_SCOPED_TIMING_STAT(PhysicsVerbose, Scatter_Constraints);
				Solver.ScatterConstraints(Dt);
			}

			{
				SCOPE_CYCLE_COUNTER(STAT_Evolution_Scatter_Bodies);
				CSV_SCOPED_TIMING_STAT(PhysicsVerbose, Scatter_Bodies);
				Solver.ScatterBodies(Dt);
			}
		}
	}

	TArray<UE::Tasks::FTask> LaunchConstraintGroupSolveTasks(FPBDConstraintGroupSolver& Solver, const FReal Dt, const FConstraintGroupSolveTaskTargets& Targets, FConstraintGroupSolvePhaseCallback OnPhase)
	{
		FPBDConstraintGroupSolver* SolverPtr = &Solver;

		// Add bodies and constraints to the solvers but do no real work. Cannot be further parallelized.
		{
			CHAOS_TRACE_STAT_SCOPE(STAT_Evolution_Gather_Prepare);
			if (OnPhase)
			{
				OnPhase(EConstraintGroupSolvePhase::GatherPrepareStart);
			}
			Solver.AddConstraintsAndBodies();
			if (OnPhase)
			{
				OnPhase(EConstraintGroupSolvePhase::GatherPrepareEnd);
			}
		}

		const int32 NumBodies = Solver.GetNumSolverBodies();
		const int32 NumBodyGatherTasks = FMath::Max(1, FMath::DivideAndRoundNearest(NumBodies, FMath::Max(1, Targets.NumBodiesPerTask)));
		const int32 NumBodiesPerTask = FMath::DivideAndRoundUp(NumBodies, NumBodyGatherTasks);
		const int32 NumConstraints = Solver.GetNumSolverConstraints();
		const int32 NumConstraintGatherTasks = FMath::Max(1, FMath::DivideAndRoundNearest(NumConstraints, FMath::Max(1, Targets.NumConstraintsPerTask)));
		const int32 NumConstraintsPerTask = FMath::DivideAndRoundUp(NumConstraints, NumConstraintGatherTasks);

		// Gather Bodies. Can run as wide as we like.
		TArray<UE::Tasks::FTask> GatherBodyTasks = DispatchBatchedTasks(
			[SolverPtr, OnPhase](const FReal Dt, const int32 BeginIndex, const int32 EndIndex)
			{
				CHAOS_TRACE_STAT_SCOPE(STAT_Evolution_Gather_Bodies);
				SolverPtr->GatherBodies(Dt, BeginIndex, EndIndex);
				if (OnPhase)
				{
					OnPhase(EConstraintGroupSolvePhase::GatherBodiesEnd);
				}
			},
			NumBodyGatherTasks,
			NumBodiesPerTask,
			NumBodies,
			Dt,
			{
				UE::Tasks::FTask()
			}
		);

		// Gather Constraints after body gather is complete. Can run as wide as we like.
		TArray<UE::Tasks::FTask> GatherConstraintTasks = DispatchBatchedTasks(
			[SolverPtr, OnPhase](const FReal Dt, const int32 BeginIndex, const int32 EndIndex)
			{
				CHAOS_TRACE_STAT_SCOPE(STAT_Evolution_Gather_Constraints);
				SolverPtr->GatherConstraints(Dt, BeginIndex, EndIndex);
				if (OnPhase)
				{
					OnPhase(EConstraintGroupSolvePhase::GatherConstraintsEnd);
				}
			},
			NumConstraintGatherTasks,
			NumConstraintsPerTask,
			NumConstraints,
			Dt,
			GatherBodyTasks
		);

		// Solve Constraints after gathering is complete. The ApplyConstraints stats are recorded by the solve step
		// itself: a scope here would only measure the dispatch of the solver tasks.
		UE::Tasks::FTask SolveTask = UE::Tasks::Launch(UE_SOURCE_LOCATION,
			[SolverPtr, Dt, OnPhase]()
			{
				SolveGroupConstraintsCalledFromTask(*SolverPtr, Dt, OnPhase);
			},
			GatherConstraintTasks, LowLevelTasks::ETaskPriority::High);

		// Scatter Constraints after the solve completes.
		TArray<UE::Tasks::FTask> ScatterConstraintTasks = DispatchBatchedTasks(
			[SolverPtr, OnPhase](const FReal Dt, const int32 BeginIndex, const int32 EndIndex)
			{
				CHAOS_TRACE_STAT_SCOPE(STAT_Evolution_Scatter_Constraints);
				SolverPtr->ScatterConstraints(Dt, BeginIndex, EndIndex);
				if (OnPhase)
				{
					OnPhase(EConstraintGroupSolvePhase::ScatterConstraintsEnd);
				}
			},
			NumConstraintGatherTasks,
			NumConstraintsPerTask,
			NumConstraints,
			Dt,
			{
				SolveTask
			}
		);

		// Scatter Bodies after ScatterConstraints: ScatterConstraints reads FSolverBody P/Q and ScatterBodies writes to them.
		TArray<UE::Tasks::FTask> ScatterBodyTasks = DispatchBatchedTasks(
			[SolverPtr, OnPhase](const FReal Dt, const int32 BeginIndex, const int32 EndIndex)
			{
				CHAOS_TRACE_STAT_SCOPE(STAT_Evolution_Scatter_Bodies);
				SolverPtr->ScatterBodies(Dt, BeginIndex, EndIndex);
				if (OnPhase)
				{
					OnPhase(EConstraintGroupSolvePhase::ScatterBodiesEnd);
				}
			},
			NumBodyGatherTasks,
			NumBodiesPerTask,
			NumBodies,
			Dt,
			ScatterConstraintTasks
		);

		// The last tasks of the chain. Without bodies there are no scatter body tasks, and without constraints there are
		// no scatter constraint tasks either, so fall back along the chain.
		if (!ScatterBodyTasks.IsEmpty())
		{
			return ScatterBodyTasks;
		}
		if (!ScatterConstraintTasks.IsEmpty())
		{
			return ScatterConstraintTasks;
		}
		return { SolveTask };
	}

	void SolveConstraintGroupCalledFromTask(FPBDConstraintGroupSolver& Solver, const FReal Dt, const FConstraintGroupSolveTaskTargets& Targets, FConstraintGroupSolvePhaseCallback OnPhase)
	{
		for (const UE::Tasks::FTask& FinalTask : LaunchConstraintGroupSolveTasks(Solver, Dt, Targets, MoveTemp(OnPhase)))
		{
			UE::Tasks::AddNested(FinalTask);
		}
	}

	void SolveConstraintGroupWithTasks(FPBDConstraintGroupSolver& Solver, const FReal Dt, const FConstraintGroupSolveTaskTargets& Targets)
	{
		FConstraintGroupSolvePhaseTimings PhaseTimings;
		PhaseTimings.Begin(1);

		UE::Tasks::Wait(LaunchConstraintGroupSolveTasks(Solver, Dt, Targets, PhaseTimings.MakeCallback(0)));

		// One group: the longest and the sum of the group wall times are the same
		PhaseTimings.RecordStats(true);
	}
}
