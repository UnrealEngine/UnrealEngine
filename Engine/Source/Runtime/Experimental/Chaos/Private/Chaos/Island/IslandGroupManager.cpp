// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "Chaos/Island/IslandGroupManager.h"

#include "Chaos/ConstraintHandle.h"
#include "Chaos/Island/IslandManager.h"
#include "Chaos/PBDConstraintContainer.h"
#include "ChaosStats.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "ProfilingDebugging/CsvProfiler.h"
#include "ProfilingDebugging/ScopedTimers.h"

DEFINE_STAT(STAT_SolveConstraints);
DEFINE_STAT(STAT_Evolution_Gather);
DEFINE_STAT(STAT_Evolution_Scatter);
DEFINE_STAT(STAT_Evolution_ApplyConstraints);
DEFINE_STAT(STAT_Evolution_ApplyConstraintsPhase1);
DEFINE_STAT(STAT_Evolution_ApplyConstraintsPhase2);
DEFINE_STAT(STAT_Evolution_ApplyConstraintsPhase3);
DEFINE_STAT(STAT_Evolution_Gather_Prepare);
DEFINE_STAT(STAT_Evolution_Gather_Bodies);
DEFINE_STAT(STAT_Evolution_Gather_Constraints);
DEFINE_STAT(STAT_Evolution_Scatter_Bodies);
DEFINE_STAT(STAT_Evolution_Scatter_Constraints);

namespace Chaos
{

	namespace Private
	{

		FPBDIslandGroupManager::FPBDIslandGroupManager(FPBDIslandManager& InIslandManager)
			: IslandManager(InIslandManager)
			, IslandGroups()
			, NumActiveGroups(0)
			, NumWorkerThreads(0)
			, TargetNumBodiesPerTask(0)
			, TargetNumConstraintsPerTask(0)
			, Iterations(0, 0, 0)
		{
			NumWorkerThreads = FConstraintGroupSolveParallelism::ComputeNumWorkerThreads();
			const int32 NumIslandGroups = FConstraintGroupSolveParallelism::ComputeNumSolveGroups(NumWorkerThreads);

			IslandGroups.Reserve(NumIslandGroups);
			for (int32 GroupIndex = 0; GroupIndex < NumIslandGroups; ++GroupIndex)
			{
				IslandGroups.Emplace(MakeUnique<FPBDIslandConstraintGroupSolver>(IslandManager));
			}
		}

		FPBDIslandGroupManager::~FPBDIslandGroupManager()
		{

		}

		void FPBDIslandGroupManager::AddConstraintContainer(FPBDConstraintContainer& ConstraintContainer, const int32 Priority)
		{
			const int32 ContainerId = ConstraintContainer.GetContainerId();

			for (int32 GroupIndex = 0; GroupIndex < IslandGroups.Num(); ++GroupIndex)
			{
				IslandGroups[GroupIndex]->SetConstraintSolver(ContainerId, ConstraintContainer.CreateGroupSolver(Priority));
			}
		}

		void FPBDIslandGroupManager::RemoveConstraintContainer(FPBDConstraintContainer& ConstraintContainer)
		{
			const int32 ContainerId = ConstraintContainer.GetContainerId();
			for (int32 GroupIndex = 0; GroupIndex < IslandGroups.Num(); ++GroupIndex)
			{
				IslandGroups[GroupIndex]->SetConstraintSolver(ContainerId, nullptr);
			}
		}

		void FPBDIslandGroupManager::SetConstraintContainerPriority(const int32 ContainerId, const int32 Priority)
		{
			for (int32 GroupIndex = 0; GroupIndex < IslandGroups.Num(); ++GroupIndex)
			{
				IslandGroups[GroupIndex]->SetConstraintSolverPriority(ContainerId, Priority);
			}
		}

		int32 FPBDIslandGroupManager::BuildGroups(const bool bIsResimming)
		{
			// The set of islands with some work to do
			// NOTE: We do not add islands with no constraints even if they have particles. There is no need since the Particles'
			// predicted positions/rotations will not be changed by the solver. (Zero-constraint islands may contain one isolated Particle).
			TArray<FPBDIsland*> Islands;
			for (int32 IslandIndex = 0; IslandIndex < IslandManager.GetNumIslands(); ++IslandIndex)
			{
				FPBDIsland* Island = IslandManager.GetIsland(IslandIndex); 

#if !(UE_BUILD_SHIPPING || UE_BUILD_TEST)
				if (Chaos::FPhysicsSolverBase::IsNetworkPhysicsPredictionEnabled() && Chaos::FPhysicsSolverBase::CanDebugNetworkPhysicsPrediction())
				{
					if(bIsResimming)
					{ 
						UE_LOGF(LogChaos, Log, "Chaos Island[%d] needs resim = %d", IslandIndex, Island->NeedsResim());
					}
				}
#endif
				if (!Island->IsSleeping() && (Island->GetNumConstraints() > 0) && (!bIsResimming || (bIsResimming && Island->NeedsResim())))
				{
					Islands.Add(Island);
				}
			}

			// Sort islands by constraint count - largest first
			// @todo(chaos): Do we need this?
			if (Islands.Num() > 1)
			{
				Algo::Sort(Islands, 
					[](const FPBDIsland* L, const FPBDIsland* R) -> bool
					{
						return L->GetNumConstraints() > R->GetNumConstraints();
					});
			}

			// Figure out how many bodies and constraints we'd like per group for gather, scatter and solve
			int32 NumAllBodies = 0;
			int32 NumAllConstraints = 0;
			for (FPBDIsland* Island : Islands)
			{
				NumAllBodies += Island->GetNumParticles();
				NumAllConstraints += Island->GetNumConstraints();
			}
			const FConstraintGroupSolveTaskTargets TaskTargets = FConstraintGroupSolveParallelism::ComputeTaskTargets(NumAllBodies, NumAllConstraints, IslandGroups.Num());
			TargetNumBodiesPerTask = TaskTargets.NumBodiesPerTask;
			TargetNumConstraintsPerTask = TaskTargets.NumConstraintsPerTask;

			// Reset all the groups
			for (TUniquePtr<FPBDIslandConstraintGroupSolver>& IslandGroup : IslandGroups)
			{
				IslandGroup->Reset();
			}
			NumActiveGroups = 0;

			// Add each Island to the first group with enough space, or the group with the fewest constraint if none have enough space
			// @todo(chaos): optimize - when a group is full we should move it to the back so we don't keep visiting it
			for (FPBDIsland* Island : Islands)
			{
				const int32 NumIslandConstraints = Island->GetNumConstraints();

				int32 InsertGroupIndex = INDEX_NONE;
				int32 SmallestGroupSize = TNumericLimits<int32>::Max();
				for (int32 GroupIndex = 0; GroupIndex < IslandGroups.Num(); ++GroupIndex)
				{
					const int32 NumGroupConstraints = IslandGroups[GroupIndex]->GetNumConstraints();

					if (NumGroupConstraints < SmallestGroupSize)
					{
						InsertGroupIndex = GroupIndex;
						SmallestGroupSize = NumGroupConstraints;
					}

					if (NumGroupConstraints + NumIslandConstraints < TargetNumConstraintsPerTask)
					{
						InsertGroupIndex = GroupIndex;
						break;
					}
				}

				check(InsertGroupIndex != INDEX_NONE);
				IslandGroups[InsertGroupIndex]->AddIsland(Island);

				NumActiveGroups = FMath::Max(NumActiveGroups, InsertGroupIndex + 1);
			}

			// Allow each island group to determine how many iterations to run
			for (TUniquePtr<FPBDIslandConstraintGroupSolver>& IslandGroup : IslandGroups)
			{
				IslandGroup->SetIterationSettings(Iterations);
			}

			return NumActiveGroups;
		}

		void FPBDIslandGroupManager::BuildGatherBatches(TArray<FIslandGroupRange>& BodyRanges, TArray<FIslandGroupRange>& ConstraintRanges)
		{
			BodyRanges.Reset();
			BodyRanges.Reserve(IslandGroups.Num());
			ConstraintRanges.Reset();
			ConstraintRanges.Reserve(IslandGroups.Num());

			// If a group has a lot of constraints in it (compared to the target number per task) split the gather into multiple tasks
			// The goal is to end up with the same number of tasks as we have task threads (see comments in SolveParallelTasks for more info)
			for (int32 GroupIndex = 0; GroupIndex < NumActiveGroups; ++GroupIndex)
			{
				FPBDIslandConstraintGroupSolver* IslandGroup = GetGroup(GroupIndex);

				const int32 NumConstraints = IslandGroup->GetNumSolverConstraints();
				const int32 NumConstraintGatherTasks = FMath::Max(1, FMath::DivideAndRoundNearest(NumConstraints, TargetNumConstraintsPerTask));
				const int32 NumConstraintsPerTask = FMath::DivideAndRoundUp(NumConstraints, NumConstraintGatherTasks);

				for (int32 BeginIndex = 0; BeginIndex < NumConstraints; BeginIndex += NumConstraintsPerTask)
				{
					const int32 EndIndex = FMath::Min(BeginIndex + NumConstraintsPerTask, NumConstraints);

					ConstraintRanges.Emplace(IslandGroup, BeginIndex, EndIndex);
				}

				const int32 NumBodies = IslandGroup->GetNumSolverBodies();
				const int32 NumBodyGatherTasks = FMath::Max(1, FMath::DivideAndRoundNearest(NumBodies, TargetNumBodiesPerTask));
				const int32 NumBodiesPerTask = FMath::DivideAndRoundUp(NumBodies, NumBodyGatherTasks);

				for (int32 BeginIndex = 0; BeginIndex < NumBodies; BeginIndex += NumBodiesPerTask)
				{
					const int32 EndIndex = FMath::Min(BeginIndex + NumBodiesPerTask, NumBodies);

					BodyRanges.Emplace(IslandGroup, BeginIndex, EndIndex);
				}
			}
		}

		void FPBDIslandGroupManager::SolveSerial(const FReal Dt)
		{
			SCOPE_CYCLE_COUNTER(STAT_SolveConstraints);

			for (int32 GroupIndex = 0; GroupIndex < NumActiveGroups; ++GroupIndex)
			{
				SolveConstraintGroupSerial(*GetGroup(GroupIndex), Dt);
			}
		}

		void FPBDIslandGroupManager::SolveParallelFor(const FReal Dt)
		{
			SCOPE_CYCLE_COUNTER(STAT_SolveConstraints);

			TArray<FIslandGroupRange> BodyRanges;
			TArray<FIslandGroupRange> ConstraintRanges;

			{
				SCOPE_CYCLE_COUNTER(STAT_Evolution_Gather);
				CSV_SCOPED_TIMING_STAT(PhysicsVerbose, PerIslandSolve_Gather);

				// Add all the bodies and constraints to the groups in the required order
				PhysicsParallelFor(NumActiveGroups,
					[this](const int32 GroupIndex)
					{
						SCOPE_CYCLE_COUNTER(STAT_Evolution_Gather_Prepare);
						CSV_SCOPED_TIMING_STAT(PhysicsVerbose, Gather_Prepare);

						FPBDIslandConstraintGroupSolver* IslandGroup = GetGroup(GroupIndex);
						IslandGroup->AddConstraintsAndBodies();
					});

				// Generate body and constraint ranges for parallel gather
				// NOTE: Must be after AddConstraintsAndBodies for all groups
				BuildGatherBatches(BodyRanges, ConstraintRanges);

				{
					SCOPE_CYCLE_COUNTER(STAT_Evolution_Gather_Bodies);
					CSV_SCOPED_TIMING_STAT(PhysicsVerbose, Gather_Bodies);

					// Gather all body data using all worker threads
					PhysicsParallelFor(BodyRanges.Num(),
						[this, &BodyRanges, Dt](const int32 RangeIndex)
						{
							FIslandGroupRange& Range = BodyRanges[RangeIndex];
							Range.IslandGroup->GatherBodies(Dt, Range.BeginIndex, Range.EndIndex);
						});
				}

				{
					SCOPE_CYCLE_COUNTER(STAT_Evolution_Gather_Constraints);
					CSV_SCOPED_TIMING_STAT(PhysicsVerbose, Gather_Constraints);

					// Gather all constraint data
					PhysicsParallelFor(ConstraintRanges.Num(),
						[this, &ConstraintRanges, Dt](const int32 RangeIndex)
						{
							FIslandGroupRange& Range = ConstraintRanges[RangeIndex];
							Range.IslandGroup->GatherConstraints(Dt, Range.BeginIndex, Range.EndIndex);
						});
				}
			}
		
			{
				SCOPE_CYCLE_COUNTER(STAT_Evolution_ApplyConstraints);
				CSV_SCOPED_TIMING_STAT(PhysicsVerbose, PerIslandSolve_ApplyConstraints);

				// Solve all the constraints, each group in parallel
				PhysicsParallelFor(NumActiveGroups,
					[this, Dt](const int32 GroupIndex)
					{
						SolveGroupConstraints(*GetGroup(GroupIndex), Dt);
					});
			}

			{
				SCOPE_CYCLE_COUNTER(STAT_Evolution_Scatter);
				CSV_SCOPED_TIMING_STAT(PhysicsVerbose, PerIslandSolve_Scatter);

				{
					SCOPE_CYCLE_COUNTER(STAT_Evolution_Scatter_Constraints);
					CSV_SCOPED_TIMING_STAT(PhysicsVerbose, Scatter_Constraints);

					// Scatter constraints using all worker threads
					PhysicsParallelFor(ConstraintRanges.Num(),
						[this, &ConstraintRanges, Dt](const int32 RangeIndex)
						{
							FIslandGroupRange& Range = ConstraintRanges[RangeIndex];
							Range.IslandGroup->ScatterConstraints(Dt, Range.BeginIndex, Range.EndIndex);
						});
				}

				{
					SCOPE_CYCLE_COUNTER(STAT_Evolution_Scatter_Bodies);
					CSV_SCOPED_TIMING_STAT(PhysicsVerbose, Scatter_Bodies);

					// Scatter bodies using all worker threads
					PhysicsParallelFor(BodyRanges.Num(),
						[this, &BodyRanges, Dt](const int32 RangeIndex)
						{
							FIslandGroupRange& Range = BodyRanges[RangeIndex];
							Range.IslandGroup->ScatterBodies(Dt, Range.BeginIndex, Range.EndIndex);
						});
				}
			}
		}

		void FPBDIslandGroupManager::SolveParallelTasks(const FReal Dt)
		{
			SCOPE_CYCLE_COUNTER(STAT_SolveConstraints);

			TArray<UE::Tasks::FTask> GroupSolveTasks;
			GroupSolveTasks.Reserve(NumActiveGroups);

			PhaseTimings.Begin(NumActiveGroups);

			// Each IslandGroup is independent of the others so they can all be solved in parallel.
			// In addition, the Gather and Scatter work within each group is highly parallelizable.
			//
			// In order to utilize all workers when we have a small number of groups or some are much
			// larger than others, we allow each group to generate multiple gather/scatter tasks.
			// The number of tasks each group generates depends on how many constraints it has and
			// TargetNumConstraintsPerTask, which was calculated in BuildGroups such that we end
			// up with the right number of gather tasks.
			//
			FConstraintGroupSolveTaskTargets TaskTargets;
			TaskTargets.NumBodiesPerTask = TargetNumBodiesPerTask;
			TaskTargets.NumConstraintsPerTask = TargetNumConstraintsPerTask;

			for (int32 GroupIndex = 0; GroupIndex < NumActiveGroups; ++GroupIndex)
			{
				// NOTE: This task spawns other child tasks. AddConstraintsAndBodies must run before the number of
				// Gather and Scatter tasks is known.
				GroupSolveTasks.Add(UE::Tasks::Launch(UE_SOURCE_LOCATION,
					[this, GroupIndex, Dt, TaskTargets, OnPhase = PhaseTimings.MakeCallback(GroupIndex)]()
					{
						SolveConstraintGroupCalledFromTask(*GetGroup(GroupIndex), Dt, TaskTargets, OnPhase);
					},
					LowLevelTasks::ETaskPriority::High));
			}

			// Wait for all tasks to complete.
			UE::Tasks::Wait(GroupSolveTasks);

			PhaseTimings.RecordStats(FConstraintGroupSolveParallelism::StatsUseMaxOverGroups());
		}

		void FPBDIslandGroupManager::SetIterationSettings(const FIterationSettings& InIterations)
		{
			Iterations = InIterations;
		}

		void FPBDIslandGroupManager::Solve(const FReal Dt)
		{
			// @todo(chaos): Remove SolveParallelFor when SolveParallelTasks has been thoroughly tested
			const int32 ParallelMode = FConstraintGroupSolveParallelism::GetParallelMode(IslandGroups.Num());
			switch (ParallelMode)
			{
			case 0:
				SolveSerial(Dt);
				break;
			case 1:
				SolveParallelFor(Dt);
				break;
			case 2:
				SolveParallelTasks(Dt);
				break;
			}
		}
	}	// namespace Private
}	// namespace Chaos
