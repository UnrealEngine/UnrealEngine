// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Chaos/Core.h"
#include "Containers/Array.h"

namespace Chaos
{
	class FConstraintContainerSolver;

	namespace Private
	{
		enum class ESolverPartitionManagerType : uint8
		{
			GreedyConstraintColoring,
		};

		class FSolverPartitionManager
		{

		public:
			FSolverPartitionManager(Chaos::FConstraintContainerSolver& ContrainerIn);
			virtual ~FSolverPartitionManager();
			virtual ESolverPartitionManagerType GetType() const = 0;

			/**
			 * Global start indices into solver's constraint container.
			 * Constraint indices in two separate inner arrays must be processed in series (e.g. ConstraintBatchIndices[i][0] and ConstraintBatchIndices[i+1][0]).
			 * Constraint indices in the same inner array can be processed in parallel (e.g. ConstraintBatchIndices[i][j] and ConstraintBatchIndices[i][j+1]).
			 * The constraint solver will launch batches from ConstraintBatchIndices[i][j] to ConstraintBatchIndices[i][j+1].
			*/
			UE_INTERNAL const TArray<TArray<int32>>& GetConstraintsBatchIndices() const;

			/**
			 * Assigns a partition ID for all constraints in Container.
			 * Reorders the constraints in the order of their partition ID.
			 * Fills ConstraintsBatchIndices with the start indices of partitions which will be processed in serial and parallel. 
			*/
			UE_INTERNAL virtual int32 PreparePartitions() = 0;

		protected:
			TArray<TArray<int32>> ConstraintsBatchIndices;

			FConstraintContainerSolver& Container;
		};

		class FGreedyConstraintColoring : public FSolverPartitionManager
		{
		public:
			FGreedyConstraintColoring(Chaos::FConstraintContainerSolver& ContrainerIn);
			UE_INTERNAL virtual int32 PreparePartitions() override final;
			UE_INTERNAL virtual ESolverPartitionManagerType GetType() const override final { return ESolverPartitionManagerType::GreedyConstraintColoring; }

		private:
			/**
			 * Apply greedy graph coloring to all constraints.
			 * Stable sorts constraints according their color (if implemented for this solver).
			 * The returned array indicates the indices where the color changes.
			*/
			TArray<int32> ColorConstraints();
			/**
			 * Assigns ConstraintsBatchIndices to indicate which batches have to run in series (outer array) and which can run in parallel (inner arrary)
			 * based on the number of worker threads available and minimum constraints per batch.
			*/
			void AssignParallelBatchIndices(const TArray<int32>& ColorStartIndices);
		};

	}
}