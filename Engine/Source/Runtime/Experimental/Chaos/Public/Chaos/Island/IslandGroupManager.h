// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Chaos/Island/IslandGroup.h"
#include "Containers/ArrayView.h"
#include "ProfilingDebugging/CsvProfilerConfig.h"

namespace Chaos
{
	class FPBDConstraintContainer;

	namespace Private
	{

		/**
		 * Assigns Islands to IslandGroups, attempting to have a roughly equal number of constraints per IslandGroup.
		 * Each Island Group may be solved in parallel with the others and contains its own set of ConstraintContainerSolvers
		 * (one for each type of constraint) so that solver data access may be cache efficient during the solver phases.
		*/
		class FPBDIslandGroupManager
		{
		public:
			UE_NONCOPYABLE(FPBDIslandGroupManager)

			CHAOS_API FPBDIslandGroupManager(FPBDIslandManager& InIslandManager);
			CHAOS_API ~FPBDIslandGroupManager();

			/**
			 * Register a constraint type with the manager. This will create a ConstraintContainerSolver for the ConstraintsContainer.
			 * Constraints are solved in Priority order with lower priorities first, so higher priorities "win".
			*/
			CHAOS_API void AddConstraintContainer(FPBDConstraintContainer& ConstraintContainer, const int32 Priority = 0);

			/**
			 * Remove a previously-added container. Generall this is only needed for debuggin as cleanup is automatic on destruction.
			 */
			CHAOS_API void RemoveConstraintContainer(FPBDConstraintContainer& ConstraintContainer);

			/**
			 * Set the priority for the specified container (that must have been pre-registered with AddConstraintContainer).
			*/
			CHAOS_API void SetConstraintContainerPriority(const int32 ContainerId, const int32 Priority);

			/**
			 * The number of groups with at least one constraint in them
			*/
			inline int32 GetNumActiveGroups() const { return NumActiveGroups; }

			/**
			 * Get the specified group
			*/
			inline FPBDIslandConstraintGroupSolver* GetGroup(const int32 GroupIndex) { return IslandGroups[GroupIndex].Get(); }

			/**
			 * Returns the max number of serial constraint batches for the given ContainerId across all active island groups.
			 * Returns 0 if partitioning is disabled or no group has batches for the given container.
			*/
			UE_INTERNAL int32 GetMaxSerialConstraintBatches(const int32 ContainerId) const;

			/**
			 * Returns the constraint batch start indices of the given ContainerId in the given active island group (see FSolverPartitionManager::GetConstraintsBatchIndices).
			 * Returns an empty view if the group is not active or has no partitions for the container.
			*/
			UE_INTERNAL TConstArrayView<TArray<int32>> GetConstraintsBatchIndices(const int32 GroupIndex, const int32 ContainerId) const;

			/**
			 * Returns the particles constrained by all constraints of the given ContainerId in the given active island group, 2 per constraint, in constraint order.
			 * OutParticles may reference the same particle more than once since a particle can be connected to several constraints.
			 * Returns an empty array if the group is not active or has no constraints of the container.
			*/
			UE_INTERNAL void GetAllConstrainedParticles(const int32 GroupIndex, const int32 ContainerId, TArray<const FGeometryParticleHandle*>& OutParticles) const;

			/**
			 * Pull all the active islands from the IslandManager and assign to groups.
			 * @return 
			*/
			CHAOS_API int32 BuildGroups(const bool bIsResimming);

			/**
			 * Set the default number of iterations to perform in the Solve step (can be increased on a per-island basis by any dynamic body).
			*/
			CHAOS_API void SetIterationSettings(const FIterationSettings& InIterations);
			void SetNumPositionIterations(const int32 InNumIterations) { Iterations.SetNumPositionIterations(InNumIterations); }
			void SetNumVelocityIterations(const int32 InNumIterations) { Iterations.SetNumVelocityIterations(InNumIterations); }
			void SetNumProjectionIterations(const int32 InNumIterations) { Iterations.SetNumProjectionIterations(InNumIterations); }

			FIterationSettings GetIslandGroupIterations(const int32 GroupIndex) const { return IslandGroups[GroupIndex]->GetIterationSettings(); }

			/**
			 * Get the default iteration settings. These are the minimum number of iterations that will be run. An island may run more
			 * depending on the settings on the dynamic bodies in that island.
			*/
			const FIterationSettings& GetIterationSettings() const { return Iterations; }

			/**
			 * Solve all constraints.
			*/
			CHAOS_API void Solve(const FReal Dt);


		private:
			// Used to specify a range of bodies or constraints in an island group for more even parallelization of Gather and Scatter
			struct FIslandGroupRange
			{
				FIslandGroupRange(FPBDIslandConstraintGroupSolver* InIslandGroup, const int32 InBeginIndex, const int32 InEndIndex)
					: BeginIndex(InBeginIndex)
					, EndIndex(InEndIndex)
					, IslandGroup(InIslandGroup)
				{
				}

				// Ranges are sorted by range size
				friend bool operator<(const FIslandGroupRange& L, const FIslandGroupRange& R)
				{
					return (L.EndIndex - L.BeginIndex) > (R.EndIndex - R.BeginIndex);
				}

				int32 BeginIndex;
				int32 EndIndex;
				FPBDIslandConstraintGroupSolver* IslandGroup;
			};

			CHAOS_API void SolveSerial(const FReal Dt);
			CHAOS_API void SolveParallelFor(const FReal Dt);
			CHAOS_API void SolveParallelTasks(const FReal Dt);

			CHAOS_API void BuildGatherBatches(TArray<FIslandGroupRange>& BodyRanges, TArray<FIslandGroupRange>& ConstraintRanges);

			CHAOS_API void SolveGroupConstraintsSerial(const int32 GroupIndex, const FReal Dt);
			CHAOS_API void SolveGroupConstraintsParallelCalledFromTask(const int32 GroupIndex, const FReal Dt);
			CHAOS_API void SolveGroupConstraintsParallelNotCalledFromTask(const int32 GroupIndex, const FReal Dt);

			CHAOS_API void SolveGroupConstraintsCalledFromTask(const int32 GroupIndex, const FReal Dt);
			CHAOS_API void SolveGroupConstraintsNotCalledFromTask(const int32 GroupIndex, const FReal Dt);

			template<typename Lambda>
			TArray<UE::Tasks::FTask> DispatchBatchedTasks(
				Lambda BatchedTask,
				const int32 NumTasks,
				const int32 NumItemsPerTask,
				const int32 NumItems,
				const FReal Dt,
				const TArray<UE::Tasks::FTask>& Prereqs
			);

			FPBDIslandManager& IslandManager;
			TArray<TUniquePtr<FPBDIslandConstraintGroupSolver>> IslandGroups;
			int32 NumActiveGroups;
			int32 NumWorkerThreads;
			int32 TargetNumBodiesPerTask;
			int32 TargetNumConstraintsPerTask;
			FIterationSettings Iterations;

			// The time stamps of one island group in the task path, in the order the phases run.
			enum class EPhaseTime : uint8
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

#if STATS || CSV_PROFILER_STATS
			// Time stamps of one island group in the task path, in cycles. A phase with several tasks stores the end of
			// its last task with an atomic max. Read after the wait in SolveParallelTasks.
			struct FGroupTimings
			{
				int64 operator[](const EPhaseTime Phase) const
				{
					return Cycles[uint8(Phase)];
				}

				int64& operator[](const EPhaseTime Phase)
				{
					return Cycles[uint8(Phase)];
				}

				int64 Cycles[uint8(EPhaseTime::Count)] = {};
			};
			TArray<FGroupTimings> GroupTimings;

			// True while a stats or CSV consumer of the phase stats is active. Set once per step in BeginPhaseTimings.
			bool bRecordPhaseTimings = false;

			// Decides once per step whether a stats or CSV consumer of the phase stats is active, and sizes GroupTimings.
			void BeginPhaseTimings();

			bool IsRecordingPhaseTimings() const
			{
				return bRecordPhaseTimings;
			}

			// Stores the current time as the latest time stamp of the phase, when the step records phase timings.
			// The tasks of a phase finish in any order and on any thread.
			void RecordPhaseTime(const int32 GroupIndex, const EPhaseTime Phase);

			// Records the Gather, ApplyConstraints, and Scatter stats of the task path from GroupTimings, after all group tasks have finished.
			void RecordPhaseStats();
#else
			void BeginPhaseTimings()
			{
			}

			bool IsRecordingPhaseTimings() const
			{
				return false;
			}

			void RecordPhaseTime(const int32 GroupIndex, const EPhaseTime Phase)
			{
			}

			void RecordPhaseStats()
			{
			}
#endif
		};

	}	// namespace Private


	using FPBDIslandGroupManager UE_DEPRECATED(5.2, "Internal class moved to Private namespace") = Private::FPBDIslandGroupManager;

}	// namespace Chaos
