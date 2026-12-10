// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Chaos/Core.h"
#include "Containers/Array.h"
#include "CoreTypes.h"
#include "Misc/Build.h"
#include "ProfilingDebugging/CsvProfilerConfig.h"
#include "Tasks/Task.h"
#include "Templates/Function.h"

namespace Chaos::Private
{
	class FPBDConstraintGroupSolver;

	/**
	 * The phases of the task-based solve of one constraint group, in the order they run.
	 */
	enum class EConstraintGroupSolvePhase : uint8
	{
		GatherPrepareStart,
		GatherPrepareEnd,
		GatherBodiesEnd,
		GatherConstraintsEnd,
		SolveEnd,
		ScatterConstraintsEnd,
		ScatterBodiesEnd,
		Count
	};

	/**
	 * Called from the worker tasks of the solve when a phase ends. Runs on any thread, in any order, once per task of the phase.
	 */
	using FConstraintGroupSolvePhaseCallback = TFunction<void(EConstraintGroupSolvePhase)>;

	/**
	 * How the gather and scatter work of one constraint group is split into tasks.
	 */
	struct FConstraintGroupSolveTaskTargets
	{
		int32 NumBodiesPerTask = 1;
		int32 NumConstraintsPerTask = 1;
	};

	/**
	 * The parallelism policy of the constraint group solve (p.Chaos.Solver.ConstraintGroups.* cvars), shared by the island
	 * groups and the scene-wide solve of FPBDRigidsEvolutionGBF.
	 */
	struct FConstraintGroupSolveParallelism
	{
		/** Worker threads available to the solve. Zero with single-worker physics or when threading is off. */
		static CHAOS_API int32 ComputeNumWorkerThreads();

		/** Solve groups for NumWorkerThreads: the worker count times WorkerMultiplier, clamped to [1, MaxWorkers]. */
		static CHAOS_API int32 ComputeNumSolveGroups(const int32 NumWorkerThreads);

		/** p.Chaos.Solver.ConstraintGroups.ParallelMode, or 0 when the solve is single-threaded (one group or single-worker physics). */
		static CHAOS_API int32 GetParallelMode(const int32 NumSolveGroups);

		/** Whether the task pipeline runs: parallel mode 2 with more than one group. */
		static CHAOS_API bool UseTaskSolve(const int32 NumSolveGroups);

		/**
		 * Bodies and constraints per gather or scatter task, for NumGroups groups sharing NumBodies and NumConstraints,
		 * with the Min*PerWorker lower bounds.
		 */
		static CHAOS_API FConstraintGroupSolveTaskTargets ComputeTaskTargets(const int32 NumBodies, const int32 NumConstraints, const int32 NumGroups);

		/** How the phase stats combine the groups of a step: the longest group wall time, or their sum. */
		static CHAOS_API bool StatsUseMaxOverGroups();
	};

	/**
	 * The phase time stamps of the task-based solve of one or more constraint groups, and the Gather, ApplyConstraints and
	 * Scatter stats, CSV timers and trace scopes computed from them. The tasks of a phase outlive the task that launched
	 * them, so no scope on a worker can time a phase; the wall time of a phase is the difference of two end times instead.
	 * Per step: Begin(NumGroups), pass MakeCallback(GroupIndex) to SolveConstraintGroupCalledFromTask for each group,
	 * wait for the tasks, then RecordStats(). Must outlive the solve tasks.
	 */
	class FConstraintGroupSolvePhaseTimings
	{
	public:
		/**
		 * Decides once per step whether a stats or CSV consumer is active, and sizes the storage for NumGroups groups.
		 */
		CHAOS_API void Begin(const int32 NumGroups);

		/**
		 * The phase callback of one group. Unset when nothing records this step, so the solve tasks pay nothing.
		 */
		CHAOS_API FConstraintGroupSolvePhaseCallback MakeCallback(const int32 GroupIndex);

		/**
		 * Emits the stats after all solve tasks have finished. The phase times of the groups combine as the longest
		 * group wall time (bUseMaxOverGroups) or as their sum.
		 */
		CHAOS_API void RecordStats(const bool bUseMaxOverGroups);

	private:
#if STATS || CSV_PROFILER_STATS
		// Time stamps of one group, in cycles. A phase with several tasks stores the end of its last task with an atomic max.
		struct FGroupTimings
		{
			int64 operator[](const EConstraintGroupSolvePhase Phase) const
			{
				return Cycles[uint8(Phase)];
			}

			int64& operator[](const EConstraintGroupSolvePhase Phase)
			{
				return Cycles[uint8(Phase)];
			}

			int64 Cycles[uint8(EConstraintGroupSolvePhase::Count)] = {};
		};

		// Stores the current time as the latest time stamp of the phase. The tasks of a phase finish in any order and on any thread.
		void RecordPhaseTime(const int32 GroupIndex, const EConstraintGroupSolvePhase Phase);

		TArray<FGroupTimings> GroupTimings;

		// True while a stats or CSV consumer of the phase stats is active. Set once per step in Begin.
		bool bRecording = false;
#endif
	};

	/**
	 * Run the position, velocity and projection solver phases of a constraint group on the calling thread.
	 */
	CHAOS_API void SolveGroupConstraintsSerial(FPBDConstraintGroupSolver& Solver, const FReal Dt);

	/**
	 * Run the solver phases of a constraint group, using the group's parallel solve when it is enabled, and wait for them.
	 * Call from outside the task system (e.g., from a ParallelFor or the physics thread).
	 */
	CHAOS_API void SolveGroupConstraints(FPBDConstraintGroupSolver& Solver, const FReal Dt);

	/**
	 * Gather, solve and scatter one constraint group on the calling thread, with the Gather, ApplyConstraints and
	 * Scatter stats of the island groups. The solve uses the group's parallel solve when it is enabled.
	 * Call from outside the task system (e.g., from the physics thread).
	 */
	CHAOS_API void SolveConstraintGroupSerial(FPBDConstraintGroupSolver& Solver, const FReal Dt);

	/**
	 * Add the constraints and bodies to the group on the calling thread, then launch the batched gather, solve and
	 * scatter tasks. Returns the tasks that complete last: the caller waits on them, or nests them into its own task.
	 * OnPhase may be unset.
	 */
	CHAOS_API TArray<UE::Tasks::FTask> LaunchConstraintGroupSolveTasks(FPBDConstraintGroupSolver& Solver, const FReal Dt, const FConstraintGroupSolveTaskTargets& Targets, FConstraintGroupSolvePhaseCallback OnPhase);

	/**
	 * LaunchConstraintGroupSolveTasks with the final tasks nested into the calling task, so the calling task completes
	 * only when the solve has. Must be called from inside a task.
	 */
	CHAOS_API void SolveConstraintGroupCalledFromTask(FPBDConstraintGroupSolver& Solver, const FReal Dt, const FConstraintGroupSolveTaskTargets& Targets, FConstraintGroupSolvePhaseCallback OnPhase);

	/**
	 * Run the batched gather, solve and scatter task pipeline for one constraint group on the calling thread and wait
	 * for it, with the phase stats of the island groups. Call from outside the task system (e.g., from the physics thread).
	 */
	CHAOS_API void SolveConstraintGroupWithTasks(FPBDConstraintGroupSolver& Solver, const FReal Dt, const FConstraintGroupSolveTaskTargets& Targets);
}
