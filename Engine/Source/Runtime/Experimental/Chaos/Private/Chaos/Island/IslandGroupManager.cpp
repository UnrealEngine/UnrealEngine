// Copyright Epic Games, Inc. All Rights Reserved.
#include "Chaos/Island/IslandGroupManager.h"

#include "Chaos/ConstraintHandle.h"
#include "Chaos/Island/IslandManager.h"
#include "Chaos/PBDConstraintContainer.h"
#include "ChaosStats.h"
#include "HAL/PlatformAtomics.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "ProfilingDebugging/CsvProfiler.h"
#include "ProfilingDebugging/ScopedTimers.h"

DECLARE_CYCLE_STAT(TEXT("FPBDRigidsEvolutionGBF::ParallelSolve"), STAT_SolveConstraints, STATGROUP_ChaosConstraintSolver);

DECLARE_CYCLE_STAT(TEXT("FPBDRigidsEvolutionGBF::Gather"), STAT_Evolution_Gather, STATGROUP_ChaosConstraintSolver);
DECLARE_CYCLE_STAT(TEXT("FPBDRigidsEvolutionGBF::Scatter"), STAT_Evolution_Scatter, STATGROUP_ChaosConstraintSolver);
DECLARE_CYCLE_STAT(TEXT("FPBDRigidsEvolutionGBF::ApplyConstraints"), STAT_Evolution_ApplyConstraints, STATGROUP_ChaosConstraintSolver);
DECLARE_CYCLE_STAT(TEXT("FPBDRigidsEvolutionGBF::ApplyConstraints::Phase1"), STAT_Evolution_ApplyConstraintsPhase1, STATGROUP_ChaosConstraintSolver);
DECLARE_CYCLE_STAT(TEXT("FPBDRigidsEvolutionGBF::ApplyConstraints::Phase2"), STAT_Evolution_ApplyConstraintsPhase2, STATGROUP_ChaosConstraintSolver);
DECLARE_CYCLE_STAT(TEXT("FPBDRigidsEvolutionGBF::ApplyConstraints::Phase3"), STAT_Evolution_ApplyConstraintsPhase3, STATGROUP_ChaosConstraintSolver);

DECLARE_CYCLE_STAT(TEXT("FPBDRigidsEvolutionGBF::Gather::Prepare"), STAT_Evolution_Gather_Prepare, STATGROUP_ChaosConstraintDetails);
DECLARE_CYCLE_STAT(TEXT("FPBDRigidsEvolutionGBF::Gather::Bodies"), STAT_Evolution_Gather_Bodies, STATGROUP_ChaosConstraintDetails);
DECLARE_CYCLE_STAT(TEXT("FPBDRigidsEvolutionGBF::Gather::Constraints"), STAT_Evolution_Gather_Constraints, STATGROUP_ChaosConstraintDetails);
DECLARE_CYCLE_STAT(TEXT("FPBDRigidsEvolutionGBF::Scatter::Bodies"), STAT_Evolution_Scatter_Bodies, STATGROUP_ChaosConstraintDetails);
DECLARE_CYCLE_STAT(TEXT("FPBDRigidsEvolutionGBF::Scatter::Constraints"), STAT_Evolution_Scatter_Constraints, STATGROUP_ChaosConstraintDetails);

// Trace-only scope with the stat description as the Insights timer name, for the tasks of the parallel solve. The stat
// values of these phases come from RecordPhaseStats, so a scoped counter here would count them twice. Builds without
// stats may not declare the stat struct at all, so they use the stat id.
#if STATS
#define CHAOS_TRACE_STAT_SCOPE(Stat) TRACE_CPUPROFILER_EVENT_SCOPE_STR(FStat_##Stat::GetDescription())
#else
#define CHAOS_TRACE_STAT_SCOPE(Stat) TRACE_CPUPROFILER_EVENT_SCOPE_STR(#Stat)
#endif

namespace Chaos
{

	namespace CVars
	{
		// Different parallelism modes:
		//   0: Single-Threaded
		//   1: Parallel-For
		//   2: Tasks
		int32 GIslandGroupsParallelMode = 2;
		FAutoConsoleVariableRef GCVarIslandGroupsParallelMode(TEXT("p.Chaos.Solver.IslandGroups.ParallelMode"), GIslandGroupsParallelMode, TEXT("0: Single-Threaded; 1: Parallel-For; 2: Tasks"));

		// Cvar to control the number of island groups used in the solver. The total number will be NumThreads * GIslandGroupsWorkerMultiplier
		FRealSingle GIslandGroupsWorkerMultiplier = 1;
		FAutoConsoleVariableRef GCVarIslandGroupsWorkerThreadMultiplier(TEXT("p.Chaos.Solver.IslandGroups.WorkerMultiplier"), GIslandGroupsWorkerMultiplier, TEXT("Total number of island groups in the solver will be NumWorkerThreads * WorkerThreadMultiplier. [def:1]"));

		// Do not use more worker threads than this for the main solve (0 for unlimited)
		int32 GIslandGroupsMaxWorkers = 0;
		FAutoConsoleVariableRef GCVarIslandGroupsMaxWorkers(TEXT("p.Chaos.Solver.IslandGroups.MaxWorkers"), GIslandGroupsMaxWorkers, TEXT("The maximum number of worker threads to use (0 means unlimited)"));

		// We want a minimum number of constraints to gather/solve/scatter on each thread. This prevents us running too many tiny tasks on a many-core machine
		int32 GIslandGroupsMinConstraintsPerWorker = 50;
		FAutoConsoleVariableRef GCVarIslandGroupsMinConstraintsPerWorker(TEXT("p.Chaos.Solver.IslandGroups.MinConstraintsPerWorker"), GIslandGroupsMinConstraintsPerWorker, TEXT("The minimum number of constraints we want per worker thread"));

		// We want a minimum number of bodies to gather on each thread. This prevents us running too many tiny tasks on a many-core machine
		int32 GIslandGroupsMinBodiesPerWorker = 50;
		FAutoConsoleVariableRef GCVarIslandGroupsMinBodiesPerWorker(TEXT("p.Chaos.Solver.IslandGroups.MinBodiesPerWorker"), GIslandGroupsMinBodiesPerWorker, TEXT("The minimum number of bodies we want per worker thread"));

		// How the phase stats of the task-parallel solve combine the island groups of a step.
		bool GIslandGroupsStatsUseMaxOverGroups = true;
		FAutoConsoleVariableRef GCVarIslandGroupsStatsUseMaxOverGroups(TEXT("p.Chaos.Solver.IslandGroups.StatsUseMaxOverGroups"), GIslandGroupsStatsUseMaxOverGroups, TEXT("Gather, ApplyConstraints, and Scatter stats of the parallel solve. false: sum of the island group wall times. true: longest island group wall time."));
	}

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
			// Check for use of the "-onethread" command line arg, and physics threading disabled (GetNumWorkerThreads() is not affected by these)
			// @todo(chaos): is the number of worker threads a good indicator of how many threads we get in the solver loop? (Currently uses ParallelFor)
			NumWorkerThreads = (FApp::ShouldUseThreadingForPerformance() && !bSingleWorkerPhysics) ? FMath::Min(FTaskGraphInterface::Get().GetNumWorkerThreads(), Chaos::MaxNumWorkers) : 0;
			const int32 MaxIslandGroups = (CVars::GIslandGroupsMaxWorkers > 0) ? CVars::GIslandGroupsMaxWorkers : TNumericLimits<int32>::Max();
			const int32 NumIslandGroups = FMath::Clamp(FMath::CeilToInt32(FReal(NumWorkerThreads) * CVars::GIslandGroupsWorkerMultiplier), 1, MaxIslandGroups);

			IslandGroups.Reserve(NumIslandGroups);
			for (int32 GroupIndex = 0; GroupIndex < NumIslandGroups; ++GroupIndex)
			{
				IslandGroups.Emplace(MakeUnique<FPBDIslandConstraintGroupSolver>(IslandManager));
			}
		}

		FPBDIslandGroupManager::~FPBDIslandGroupManager()
		{

		}

		int32 FPBDIslandGroupManager::GetMaxSerialConstraintBatches(const int32 ContainerId) const
		{
			int32 MaxBatches = 0;
			for (int32 GroupIndex = 0; GroupIndex < NumActiveGroups; ++GroupIndex)
			{
				MaxBatches = FMath::Max(MaxBatches, IslandGroups[GroupIndex]->GetNumSerialConstraintBatches(ContainerId));
			}
			return MaxBatches;
		}

		TConstArrayView<TArray<int32>> FPBDIslandGroupManager::GetConstraintsBatchIndices(const int32 GroupIndex, const int32 ContainerId) const
		{
			if (GroupIndex >= 0 && GroupIndex < NumActiveGroups)
			{
				return IslandGroups[GroupIndex]->GetConstraintsBatchIndices(ContainerId);
			}
			return TConstArrayView<TArray<int32>>();
		}

		void FPBDIslandGroupManager::GetAllConstrainedParticles(const int32 GroupIndex, const int32 ContainerId, TArray<const FGeometryParticleHandle*>& OutParticles) const
		{
			OutParticles.Reset();
			if (GroupIndex >= 0 && GroupIndex < NumActiveGroups)
			{
				IslandGroups[GroupIndex]->GetAllConstrainedParticles(ContainerId, OutParticles);
			}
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
			const int32 MaxGroups = IslandGroups.Num();
			int32 NumAllBodies = 0;
			int32 NumAllConstraints = 0;
			for (FPBDIsland* Island : Islands)
			{
				NumAllBodies += Island->GetNumParticles();
				NumAllConstraints += Island->GetNumConstraints();
			}
			TargetNumConstraintsPerTask = NumAllConstraints / MaxGroups + 1;
			TargetNumBodiesPerTask = NumAllBodies / MaxGroups + 1;

			// We want to gather or solve a minimum number of bodies and constraints per task if possible.
			// There's not point creating 100 tasks if each task only processes one constraint - the task overhead
			// would outweight the benefits of going wide.
			// @todo(chaos): we may want to consider separating the gather task count from the number of island groups by adding a second multiplier.
			TargetNumConstraintsPerTask = FMath::Max(TargetNumConstraintsPerTask, CVars::GIslandGroupsMinConstraintsPerWorker);
			TargetNumBodiesPerTask = FMath::Max(TargetNumConstraintsPerTask, CVars::GIslandGroupsMinBodiesPerWorker);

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

#if STATS || CSV_PROFILER_STATS
		// Stores the latest of two time stamps. The tasks of a phase finish in any order and on any thread.
		static void StoreLatestCycles(int64& Target, const int64 Cycles)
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

		void FPBDIslandGroupManager::BeginPhaseTimings()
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
			bRecordPhaseTimings = bStatsActive || bCsvActive;
			GroupTimings.Reset();
			if (bRecordPhaseTimings)
			{
				GroupTimings.AddDefaulted(NumActiveGroups);
			}
		}

		void FPBDIslandGroupManager::RecordPhaseTime(const int32 GroupIndex, const EPhaseTime Phase)
		{
			if (bRecordPhaseTimings && GroupTimings.IsValidIndex(GroupIndex))
			{
				StoreLatestCycles(GroupTimings[GroupIndex][Phase], FPlatformTime::Cycles64());
			}
		}
#endif

		void FPBDIslandGroupManager::SolveGroupConstraintsSerial(int32 GroupIndex, const FReal Dt)
		{
			CSV_SCOPED_TIMING_STAT(Chaos, ApplyConstraints);

			FPBDIslandConstraintGroupSolver* IslandGroup = GetGroup(GroupIndex);

			{
				SCOPE_CYCLE_COUNTER(STAT_Evolution_ApplyConstraintsPhase1); 
				CSV_SCOPED_TIMING_STAT(PhysicsVerbose, ApplyConstraints_ApplyConstraintsPhase1);

				IslandGroup->PreApplyPositionConstraints(Dt);
				IslandGroup->ApplyPositionConstraints(Dt);
			}
			{
				SCOPE_CYCLE_COUNTER(STAT_Evolution_ApplyConstraintsPhase2);
				CSV_SCOPED_TIMING_STAT(PhysicsVerbose, ApplyConstraints_ApplyConstraintsPhase2);

				IslandGroup->PreApplyVelocityConstraints(Dt);
				IslandGroup->ApplyVelocityConstraints(Dt);
			}
			{
				SCOPE_CYCLE_COUNTER(STAT_Evolution_ApplyConstraintsPhase3);
				CSV_SCOPED_TIMING_STAT(PhysicsVerbose, ApplyConstraints_ApplyConstraintsPhase3);

				IslandGroup->PreApplyProjectionConstraints(Dt);
				IslandGroup->ApplyProjectionConstraints(Dt);
			}
		}

		void FPBDIslandGroupManager::SolveGroupConstraintsParallelCalledFromTask(int32 GroupIndex, const FReal Dt)
		{
			FPBDIslandConstraintGroupSolver* IslandGroup = GetGroup(GroupIndex);

			const TArray<UE::Tasks::FTask>& FinalTasks = IslandGroup->ApplyConstraintsParallelTasks(Dt);

			if (IsRecordingPhaseTimings())
			{
				// Runs after the last solver task of this group and records the end of the solve.
				UE::Tasks::FTask SolveDoneTask = UE::Tasks::Launch(UE_SOURCE_LOCATION,
					[this, GroupIndex]()
					{
						RecordPhaseTime(GroupIndex, EPhaseTime::SolveEnd);
					},
					FinalTasks, LowLevelTasks::ETaskPriority::High);

				// AddNested() will prevent the calling task from terminating until the solve done task, and so every solver task, has finished.
				UE::Tasks::AddNested(SolveDoneTask);
				return;
			}

			// AddNested() will prevent the calling task from terminating until every solver task has finished.
			for (const UE::Tasks::FTask& FinalTask : FinalTasks)
			{
				UE::Tasks::AddNested(FinalTask);
			}
		}

		void FPBDIslandGroupManager::SolveGroupConstraintsParallelNotCalledFromTask(int32 GroupIndex, const FReal Dt)
		{
			FPBDIslandConstraintGroupSolver* IslandGroup = GetGroup(GroupIndex);
			const TArray<UE::Tasks::FTask>& FinalTasks = IslandGroup->ApplyConstraintsParallelTasks(Dt);

			// Global Wait() needed if not called from within another task.
			UE::Tasks::Wait(FinalTasks);
		}

		void FPBDIslandGroupManager::SolveGroupConstraintsCalledFromTask(int32 GroupIndex, const FReal Dt)
		{
			CSV_SCOPED_TIMING_STAT(Chaos, ApplyConstraints);

			FPBDIslandConstraintGroupSolver* IslandGroup = GetGroup(GroupIndex);

			if (IslandGroup->SolveInParallel())
			{
				SolveGroupConstraintsParallelCalledFromTask(GroupIndex, Dt);
			}
			else
			{
				SolveGroupConstraintsSerial(GroupIndex, Dt);
				RecordPhaseTime(GroupIndex, EPhaseTime::SolveEnd);
			}
		}

		void FPBDIslandGroupManager::SolveGroupConstraintsNotCalledFromTask(int32 GroupIndex, const FReal Dt)
		{
			CSV_SCOPED_TIMING_STAT(Chaos, ApplyConstraints);

			FPBDIslandConstraintGroupSolver* IslandGroup = GetGroup(GroupIndex);

			if (IslandGroup->SolveInParallel())
			{
				SolveGroupConstraintsParallelNotCalledFromTask(GroupIndex, Dt);
			}
			else
			{
				SolveGroupConstraintsSerial(GroupIndex, Dt);
			}
		}

		void FPBDIslandGroupManager::SolveSerial(const FReal Dt)
		{
			SCOPE_CYCLE_COUNTER(STAT_SolveConstraints);

			for (int32 GroupIndex = 0; GroupIndex < NumActiveGroups; ++GroupIndex)
			{
				FPBDIslandConstraintGroupSolver* IslandGroup = GetGroup(GroupIndex);

				{
					SCOPE_CYCLE_COUNTER(STAT_Evolution_Gather);
					CSV_SCOPED_TIMING_STAT(PhysicsVerbose, PerIslandSolve_Gather);
					{
						SCOPE_CYCLE_COUNTER(STAT_Evolution_Gather_Prepare);
						CSV_SCOPED_TIMING_STAT(PhysicsVerbose, Gather_Prepare);
						IslandGroup->AddConstraintsAndBodies();
					}

					{
						SCOPE_CYCLE_COUNTER(STAT_Evolution_Gather_Bodies);
						CSV_SCOPED_TIMING_STAT(PhysicsVerbose, Gather_Bodies);
						IslandGroup->GatherBodies(Dt, 0, IslandGroup->GetNumSolverBodies());
					}

					{
						SCOPE_CYCLE_COUNTER(STAT_Evolution_Gather_Constraints);
						CSV_SCOPED_TIMING_STAT(PhysicsVerbose, Gather_Constraints);
						IslandGroup->GatherConstraints(Dt, 0, IslandGroup->GetNumSolverConstraints());
					}
				}

				{
					SCOPE_CYCLE_COUNTER(STAT_Evolution_ApplyConstraints);
					CSV_SCOPED_TIMING_STAT(PhysicsVerbose, PerIslandSolve_ApplyConstraints);
					SolveGroupConstraintsNotCalledFromTask(GroupIndex, Dt);
				}

				{
					SCOPE_CYCLE_COUNTER(STAT_Evolution_Scatter);
					CSV_SCOPED_TIMING_STAT(PhysicsVerbose, PerIslandSolve_Scatter);
					{
						SCOPE_CYCLE_COUNTER(STAT_Evolution_Scatter_Constraints);
						CSV_SCOPED_TIMING_STAT(PhysicsVerbose, Scatter_Constraints);
						IslandGroup->ScatterConstraints(Dt);
					}

					{
						SCOPE_CYCLE_COUNTER(STAT_Evolution_Scatter_Bodies);
						CSV_SCOPED_TIMING_STAT(PhysicsVerbose, Scatter_Bodies);
						IslandGroup->ScatterBodies(Dt);
					}
				}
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
						FPBDIslandConstraintGroupSolver* IslandGroup = GetGroup(GroupIndex);
						SolveGroupConstraintsNotCalledFromTask(GroupIndex, Dt);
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

		template<typename Lambda>
		TArray<UE::Tasks::FTask> FPBDIslandGroupManager::DispatchBatchedTasks(
			Lambda BatchedTask, 
			const int32 NumTasks, 
			const int32 NumItemsPerTask,
			const int32 NumItems,
			const FReal Dt,
			const TArray<UE::Tasks::FTask>& Prereqs
			)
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
			return MoveTemp(BatchedTasks);
		}

		void FPBDIslandGroupManager::SolveParallelTasks(const FReal Dt)
		{
			SCOPE_CYCLE_COUNTER(STAT_SolveConstraints);

			TArray<UE::Tasks::FTask> GroupSolveTasks;
			GroupSolveTasks.Reserve(NumActiveGroups);

			BeginPhaseTimings();

			// Each IslandGroup is independent of the others so they can all be solved in parallel.
			// In addition, the Gather and Scatter work within each group is highly parallelizable.
			//
			// In order to utilize all workers when we have a small number of groups or some are much
			// larger than others, we allow each group to generate multiple gather/scatter tasks.
			// The number of tasks each group generates depends on how many constraints it has and
			// TargetNumConstraintsPerTask, which was calculated in BuildGroups such that we end
			// up with the right number of gather tasks below.
			//
			for (int32 GroupIndex = 0; GroupIndex < NumActiveGroups; ++GroupIndex)
			{
				// NOTE: This task spawns other child tasks. We must run AddConstraintsAndBodies before we know how many
				// Gather and Scatter tasks we want to create.
				UE::Tasks::FTask GroupSolveTask = UE::Tasks::Launch(UE_SOURCE_LOCATION,
					[this, GroupIndex, Dt]()
					{
						FPBDIslandConstraintGroupSolver* IslandGroup = GetGroup(GroupIndex);

						// Add bodies and constraints to the solvers but do no real work. Cannot be further parallelized.
						{
							CHAOS_TRACE_STAT_SCOPE(STAT_Evolution_Gather_Prepare);
							RecordPhaseTime(GroupIndex, EPhaseTime::GatherPrepareStart);
							IslandGroup->AddConstraintsAndBodies();
							RecordPhaseTime(GroupIndex, EPhaseTime::GatherPrepareEnd);
						}

						// How many gather tasks should we be creating for this group?
						// NOTE: TargetNumBodiesPerTask and TargetNumConstraintsPerTask were calculated in BuildGroups
						// so that we end up with a reasonable number of Gather/Scatter tasks for the system's worker threads.
						const int32 NumBodies = IslandGroup->GetNumSolverBodies();
						const int32 NumBodyGatherTasks = FMath::Max(1, FMath::DivideAndRoundNearest(NumBodies, TargetNumBodiesPerTask));
						const int32 NumBodiesPerTask = FMath::DivideAndRoundUp(NumBodies, NumBodyGatherTasks);
						const int32 NumConstraints = IslandGroup->GetNumSolverConstraints();
						const int32 NumConstraintGatherTasks = FMath::Max(1, FMath::DivideAndRoundNearest(NumConstraints, TargetNumConstraintsPerTask));
						const int32 NumConstraintsPerTask = FMath::DivideAndRoundUp(NumConstraints, NumConstraintGatherTasks);

						// Gather Bodies. Can run as wide as we like.
						TArray<UE::Tasks::FTask> GatherBodyTasks = DispatchBatchedTasks(
							[this, IslandGroup, GroupIndex](const FReal Dt, const int32 BeginIndex, const int32 EndIndex)
							{
								CHAOS_TRACE_STAT_SCOPE(STAT_Evolution_Gather_Bodies);
								IslandGroup->GatherBodies(Dt, BeginIndex, EndIndex);
								RecordPhaseTime(GroupIndex, EPhaseTime::GatherBodiesEnd);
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
						// Passing GatherBodyTasks directly as prerequisites replaces the FNullGraphTask fan-in.
						TArray<UE::Tasks::FTask> GatherConstraintTasks = DispatchBatchedTasks(
							[this, IslandGroup, GroupIndex](const FReal Dt, const int32 BeginIndex, const int32 EndIndex)
							{
								CHAOS_TRACE_STAT_SCOPE(STAT_Evolution_Gather_Constraints);
								IslandGroup->GatherConstraints(Dt, BeginIndex, EndIndex);
								RecordPhaseTime(GroupIndex, EPhaseTime::GatherConstraintsEnd);
							},
							NumConstraintGatherTasks,
							NumConstraintsPerTask,
							NumConstraints,
							Dt,
							GatherBodyTasks
						);

						// Solve Constraints after gathering is complete. 
						// Can be further parallelized with SolveTask if IslandGroup->SolveInParallel().
						UE::Tasks::FTask SolveTask = UE::Tasks::Launch(UE_SOURCE_LOCATION,
							[this, GroupIndex, Dt]()
							{
								// The ApplyConstraints stats are recorded inside SolveGroupConstraintsCalledFromTask: a scope here
								// would only measure the dispatch of the solver tasks.
								SolveGroupConstraintsCalledFromTask(GroupIndex, Dt);
							},
							GatherConstraintTasks, LowLevelTasks::ETaskPriority::High);

						// Scatter Constraints after the solve completes.
						TArray<UE::Tasks::FTask> ScatterConstraintTasks = DispatchBatchedTasks(
							[this, IslandGroup, GroupIndex](const FReal Dt, const int32 BeginIndex, const int32 EndIndex)
							{
								CHAOS_TRACE_STAT_SCOPE(STAT_Evolution_Scatter_Constraints);
								IslandGroup->ScatterConstraints(Dt, BeginIndex, EndIndex);
								RecordPhaseTime(GroupIndex, EPhaseTime::ScatterConstraintsEnd);
							},
							NumConstraintGatherTasks,
							NumConstraintsPerTask,
							NumConstraints,
							Dt,
							{ 
								SolveTask 
							}
						);

						// Scatter Bodies.
						//
						// Note: Executed after ScatterConstraints to avoid race condition given that ScatterConstraints
						// reads FSolverBody P/Q and ScatterBodies writes to them.
						TArray<UE::Tasks::FTask> ScatterBodyTasks = DispatchBatchedTasks(
							[this, IslandGroup, GroupIndex](const FReal Dt, const int32 BeginIndex, const int32 EndIndex)
							{
								CHAOS_TRACE_STAT_SCOPE(STAT_Evolution_Scatter_Bodies);
								IslandGroup->ScatterBodies(Dt, BeginIndex, EndIndex);
								RecordPhaseTime(GroupIndex, EPhaseTime::ScatterBodiesEnd);
							},
							NumBodyGatherTasks,
							NumBodiesPerTask,
							NumBodies,
							Dt,
							ScatterConstraintTasks
						);

						// Add nested task dependency so that GroupSolveTask can only finish when all internally called tasks have finished.
						if (ScatterBodyTasks.IsEmpty())
						{
							// NOTE: If no solver bodies present, ScatterBodyTasks will be empty, link to ScatterConstraintTasks instead.
							for (UE::Tasks::FTask& ScatterConstraintTask : ScatterConstraintTasks)
							{
								UE::Tasks::AddNested(ScatterConstraintTask);
							}
						}
						else
						{
							for (UE::Tasks::FTask& ScatterBodyTask : ScatterBodyTasks)
							{
								UE::Tasks::AddNested(ScatterBodyTask);
							}
						}
					},
					LowLevelTasks::ETaskPriority::High);

				GroupSolveTasks.Add(GroupSolveTask);
			}

			// Wait for all tasks to complete.
			UE::Tasks::Wait(GroupSolveTasks);

			RecordPhaseStats();
		}

#if STATS || CSV_PROFILER_STATS
		void FPBDIslandGroupManager::RecordPhaseStats()
		{
			if (!bRecordPhaseTimings)
			{
				return;
			}

			// The tasks of a phase outlive the task that launched them, so no scope on a worker can time a phase. The
			// phases of a group follow each other, so the wall time of a phase is the difference of two end times.
			// The stats combine these wall times over the island groups, as a sum or as the longest one. They never
			// sum the task times of a group.
			const bool bUseMaxOverGroups = CVars::GIslandGroupsStatsUseMaxOverGroups;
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
				const int64 GatherPrepareStart = Timings[EPhaseTime::GatherPrepareStart];
				const int64 GatherPrepareEnd = FMath::Max(Timings[EPhaseTime::GatherPrepareEnd], GatherPrepareStart);
				const int64 GatherBodiesEnd = FMath::Max(Timings[EPhaseTime::GatherBodiesEnd], GatherPrepareEnd);
				const int64 GatherConstraintsEnd = FMath::Max(Timings[EPhaseTime::GatherConstraintsEnd], GatherBodiesEnd);
				const int64 SolveEnd = FMath::Max(Timings[EPhaseTime::SolveEnd], GatherConstraintsEnd);
				const int64 ScatterConstraintsEnd = FMath::Max(Timings[EPhaseTime::ScatterConstraintsEnd], SolveEnd);
				const int64 ScatterBodiesEnd = FMath::Max(Timings[EPhaseTime::ScatterBodiesEnd], ScatterConstraintsEnd);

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
#endif

		void FPBDIslandGroupManager::SetIterationSettings(const FIterationSettings& InIterations)
		{
			Iterations = InIterations;
		}

		void FPBDIslandGroupManager::Solve(const FReal Dt)
		{
			// @todo(chaos): Remove SolveParallelFor when SolveParallelTasks has been thoroughly tested
			const bool bSingleThreaded = bSingleWorkerPhysics || (IslandGroups.Num() == 1);
			const int32 ParallelMode = bSingleThreaded ? 0 : CVars::GIslandGroupsParallelMode;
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
