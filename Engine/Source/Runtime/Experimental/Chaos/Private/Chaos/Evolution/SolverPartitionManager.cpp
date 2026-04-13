// Copyright Epic Games, Inc. All Rights Reserved.
#include "Chaos/Evolution/SolverPartitionManager.h"
#include "Chaos/Evolution/SolverConstraintContainer.h"
#include "Chaos/ConstraintHandle.h"
#include "Chaos/ParticleHandle.h"

#include "GenericPlatform/GenericPlatformMath.h"

namespace Chaos
{
	namespace CVars
	{
		int32 Chaos_SolverPartitionManager_Partitioning = 0;
		FAutoConsoleVariableRef CVarChaosSolverPartitionManagerPartitioning(TEXT("p.Chaos.Solver.PartitionManager.Partitioning"), Chaos_SolverPartitionManager_Partitioning, TEXT("Create partitions for the constraint solver, 0: off, 1: greedy graph coloring."));

		int32 Chaos_SolverPartitionManager_ParallelSolve = -1;
		FAutoConsoleVariableRef CVarChaosSolverPartitionManagerParallelMode(TEXT("p.Chaos.Solver.PartitionManager.ParallelSolve"), Chaos_SolverPartitionManager_ParallelSolve, TEXT("Execute the constraint solver in parallel, -1: default (i.e. off without partitioning, on with partitioning), 0: off, 1: on (task-graph parallel)."), ECVF_Cheat);

		int32 Chaos_SolverPartitionManager_BatchSize = 200;
		FAutoConsoleVariableRef CVarChaosSolverPartitionManagerBatchSize(TEXT("p.Chaos.Solver.PartitionManager.BatchSize"), Chaos_SolverPartitionManager_BatchSize, TEXT("Number of constraints per solver batch."));

		int32 Chaos_SolverPartitionManager_MinConstraintsForColoring = 1000;
		FAutoConsoleVariableRef CVarChaosSolverPartitionManagerMinConstraintsForColoring(TEXT("p.Chaos.Solver.PartitionManager.MinConstraintsForColoring"), Chaos_SolverPartitionManager_MinConstraintsForColoring, TEXT("Minimum number of constraints per constraint type needed to activate coloring."));
	}

	namespace Private
	{
		FSolverPartitionManager::FSolverPartitionManager(Chaos::FConstraintContainerSolver& ContainerIn, FPasskey Passkey)
			: Container(ContainerIn)
		{
		}

		FSolverPartitionManager::~FSolverPartitionManager()
		{
		}

		const TArray<TArray<int32>>& FSolverPartitionManager::GetConstraintsBatchIndices() const
		{
			return ConstraintsBatchIndices;
		}

		int32 FGreedyConstraintColoring::PreparePartitions()
		{
			TArray<int32> ColorStartIndices = ColorConstraints();
			AssignParallelBatchIndices(ColorStartIndices);
			return ColorStartIndices.Num();
		}

		FGreedyConstraintColoring::FGreedyConstraintColoring(Chaos::FConstraintContainerSolver& ContainerIn, FPasskey Passkey)
			: FSolverPartitionManager(ContainerIn, Passkey)
		{
		}

		TArray<int32> FGreedyConstraintColoring::ColorConstraints()
		{
			const int32 NumConstraints = Container.GetNumConstraints();
			static const TArray<int32> EmptyArray;
			if (NumConstraints < CVars::Chaos_SolverPartitionManager_MinConstraintsForColoring)
			{
				return EmptyArray;
			}

			TArray<int32> CountColors;
			CountColors.Reserve(NumConstraints);

			// Color the constraints
			// NOTE: We run several loops over all constraints or particles connected to the constraints.
			// This has been proven to be slightly faster than running only one loop doing everything
			{
				QUICK_SCOPE_CYCLE_COUNTER(STAT_ColoringConstraints);

				// TSet<int32> holds the color indices of all constraints connected to a solver body
				TMap<FUniqueIdx, TSet<int32>> ParticleToColorsMap;
				ParticleToColorsMap.Reserve(NumConstraints * 2);

				TArray<FConstraintHandle*> AllConstraints;
				AllConstraints.Reserve(NumConstraints);

				TArray<const FGeometryParticleHandle*> AllParticles;
				AllParticles.Reserve(NumConstraints * 2);

				TArray<TSet<int32>*> AllBodyColors;
				AllBodyColors.Reserve(NumConstraints * 2);

				TArray<int32> ConstraintColorIndex;
				ConstraintColorIndex.Reserve(NumConstraints);

				// Store pointers to all constraints and their connected particles in TArrays.
				{
					QUICK_SCOPE_CYCLE_COUNTER(STAT_ColoringConstraints_GetParticlesFromConstraint);

					for (int32 ConstraintIndex = 0; ConstraintIndex < NumConstraints; ++ConstraintIndex)
					{
						FConstraintHandle* Constraint = Container.GetConstraintHandle(ConstraintIndex);
						check(Constraint != nullptr);
						AllConstraints.Add(Constraint);

						const TVec2<const FGeometryParticleHandle*> Particles = Constraint->GetConstrainedParticles();
						AllParticles.Add(Particles[0]);
						AllParticles.Add(Particles[1]);
					}
				}

				// Link the set of color indices for each particles to a contiguous TArray.
				// This calls FindOrAdd on TMap.
				{
					QUICK_SCOPE_CYCLE_COUNTER(STAT_ColoringConstraints_FindOrAdd_BodyColors);

					for (const FGeometryParticleHandle* Particle : AllParticles)
					{
						const FPBDRigidParticleHandle* Rigid = Particle ? Particle->CastToRigidParticle() : nullptr;
						// Only link the set of color indices for dynamic, not sleeping rigid bodies.
						// Sleeping, kinematic, static bodies will not be corrected by the constraint.
						AllBodyColors.Add(Rigid ? (Rigid->IsDynamic() && !Rigid->IsSleeping()) ? &ParticleToColorsMap.FindOrAdd(Particle->UniqueIdx()) : nullptr : nullptr);
					}
				}

				// Determine color for each constraint by looking for the smallest available color indices not carried by the connect bodies.
				{
					QUICK_SCOPE_CYCLE_COUNTER(STAT_ColoringConstraints_DetermineColor);

					check(AllBodyColors.Num() == AllParticles.Num());
					check(AllBodyColors.Num() % 2 == 0);
					for (int32 BodyIdx = 0; BodyIdx < AllBodyColors.Num(); BodyIdx += 2)
					{
						// Greedy coloring: always choose the smallest color index possible
						TSet<int32>* BodyColors0 = AllBodyColors[BodyIdx];
						TSet<int32>* BodyColors1 = AllBodyColors[BodyIdx + 1];
						int32 ColorIndex = 0;
						while ((BodyColors0 && BodyColors0->Contains(ColorIndex)) ||
							(BodyColors1 && BodyColors1->Contains(ColorIndex)))
						{
							++ColorIndex;
						}

						// Add color index to a contiguous TArray.
						ConstraintColorIndex.Add(ColorIndex);

						// Add color index to the connected bodies.
						constexpr int32 NumColorsPerBody = 20;
						if (BodyColors0)
						{
							const int32 EmptyBuckets = BodyColors0->Num() % NumColorsPerBody;
							if (EmptyBuckets == 0)
							{
								const int32 NewSize = (BodyColors0->Num() / NumColorsPerBody * 2 + 1) * NumColorsPerBody;
								BodyColors0->Reserve(NewSize);
							}
							BodyColors0->Add(ColorIndex);
						}
						if (BodyColors1)
						{
							const int32 EmptyBuckets = BodyColors1->Num() % NumColorsPerBody;
							if (EmptyBuckets == 0)
							{
								const int32 NewSize = (BodyColors1->Num() / NumColorsPerBody * 2 + 1) * NumColorsPerBody;
								BodyColors1->Reserve(NewSize);
							}
							BodyColors1->Add(ColorIndex);
						}
					}
				}

				// Assign the color index to the constraint handle as its partition index
				{
					QUICK_SCOPE_CYCLE_COUNTER(STAT_ColoringConstraints_AssignColorIndexToConstraint);

					check(ConstraintColorIndex.Num() == NumConstraints);
					for (int32 ConstraintIndex = 0; ConstraintIndex < NumConstraints; ++ConstraintIndex)
					{
						FConstraintHandle* Constraint = AllConstraints[ConstraintIndex];
						const int32 ColorIndex = ConstraintColorIndex[ConstraintIndex];
						Constraint->SetSolverPartitionIndex(ColorIndex);
					}
				}

				// Determine how many constraints carry a certain color index.
				{
					QUICK_SCOPE_CYCLE_COUNTER(STAT_ColoringConstraints_CountColors);

					for (int32 ConstraintIndex = 0; ConstraintIndex < NumConstraints; ++ConstraintIndex)
					{
						const int32 ColorIndex = ConstraintColorIndex[ConstraintIndex];

						// Keep track of the highest color index and how often every color appears.
						if (ColorIndex >= CountColors.Num())
						{
							// Add a counter for a new color
							CountColors.Add(1);
						}
						else
						{
							// Count up for an existing color
							++CountColors[ColorIndex];
						}
					}
				}
			}

			// Sort the constraints according to color while maintaining relative order.
			{
				QUICK_SCOPE_CYCLE_COUNTER(STAT_SortConstraints);
				if (!Container.SortConstraintsByPartitionIndex())
				{
					// If the sort function is not implemented for this container type, do not color nor parallelize.
					return EmptyArray;
				}
			}

			// Find the start index of each color in the array of sorted constraints.
			const int32 NumColors = CountColors.Num();
			if (NumColors > 0)
			{
				QUICK_SCOPE_CYCLE_COUNTER(STAT_DetermineStartIndices);

				TArray<int32> ColorStartIndices;
				ColorStartIndices.SetNumUninitialized(NumColors);
				int32 ColorStartIndex = 0;
				ColorStartIndices[0] = ColorStartIndex;
				for (int32 I = 1; I < ColorStartIndices.Num(); ++I)
				{
					ColorStartIndex += CountColors[I - 1];
					ColorStartIndices[I] = ColorStartIndex;
				}
				return MoveTemp(ColorStartIndices);
			}

			return EmptyArray;
		}


		void FGreedyConstraintColoring::AssignParallelBatchIndices(const TArray<int32>& ColorStartIndices)
		{
			ConstraintsBatchIndices.SetNum(ColorStartIndices.Num());

			const int32 NumConstraints = Container.GetNumConstraints();
			const int32 MinConstraintsPerTask = CVars::Chaos_SolverPartitionManager_BatchSize;
			const int32 NumWorkerThreads = (FApp::ShouldUseThreadingForPerformance() && !bSingleWorkerPhysics) ? FMath::Min(FTaskGraphInterface::Get().GetNumWorkerThreads(), Chaos::MaxNumWorkers) : 1;

			for (int32 SerialIndex = 0; SerialIndex < ColorStartIndices.Num(); ++SerialIndex)
			{
				check(NumConstraints >= SerialIndex);

				const int32 SerialStartIndex = ColorStartIndices[SerialIndex];
				const int32 SerialEndIndex = SerialIndex < (ColorStartIndices.Num() - 1) ? (ColorStartIndices[SerialIndex + 1]) : (NumConstraints);
				const int32 NumConstraintsPerParallelBatch = SerialEndIndex - SerialStartIndex;
				const int32 ConstraintsByTask = FMath::Max(FMath::DivideAndRoundUp(NumConstraintsPerParallelBatch, NumWorkerThreads), MinConstraintsPerTask);
				const int32 NumConstraintBatches = FMath::DivideAndRoundUp(NumConstraintsPerParallelBatch, ConstraintsByTask);

				ConstraintsBatchIndices[SerialIndex].Reset(NumConstraintBatches);

				for (int32 ParallelIndex = 0; ParallelIndex < NumConstraintBatches; ++ParallelIndex)
				{
					const int32 BatchStartIndex = SerialStartIndex + ParallelIndex * ConstraintsByTask;
					check(NumConstraints >= BatchStartIndex);

					// Assign start indices of all parallel batches of this serial batch
					ConstraintsBatchIndices[SerialIndex].Add(BatchStartIndex);
				}
			}
		}
	}
}