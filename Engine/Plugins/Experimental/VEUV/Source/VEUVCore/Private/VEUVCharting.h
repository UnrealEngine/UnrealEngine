// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "VEUVEigen.h"
#include "VEUVSolver.h"

namespace VEUV
{
	struct FAABounds
	{
		Eigen::Vector2f Min = Eigen::Vector2f::Constant(FLT_MAX);
		Eigen::Vector2f Max = Eigen::Vector2f::Constant(-FLT_MAX);
	};
	
	struct FEVBounds
	{
		Eigen::VectorXf Mean = Eigen::Vector2f::Zero();
		Eigen::VectorXf EV0 = Eigen::Vector2f::Zero();
		Eigen::VectorXf EV1 = Eigen::Vector2f::Zero();
	};

	struct FChartContext : FSolveRegion
	{
		FAABounds AABounds;
		FAABounds PackedAABounds;

		FEVBounds EVBounds;
		FEVBounds PackedEVBounds;
		
		float Area = 0.0f;
	};

	struct FGlobalSolveContext : FSolveRegion
	{
		TSet<int32> SolvedCornerIndices;
		
		TArray<FChartContext> Charts;
		
		TArray<int32> VoxelChartIndices;
	};

	struct FChartTraversalContext
	{
		TSet<int32> Visited;
		TSet<int32> Skipped;
	};

	struct FTraversalInfo
	{
		int32 From = INDEX_NONE;
		int32 To   = INDEX_NONE;
	};

	class FCharting
	{
	public:
		static void FillCharts(
			FVoxelGrid& Grid,
			FGlobalSolveContext& SolveContext,
			const TArray<Eigen::Vector3f>& Vertices,
			const TArray<Eigen::Vector3i>& Faces,
			const TArray<int32>& VertexVoxelIndices
		);
		
		static FTraversalInfo TraverseLowestCut(
			const FVoxelGrid& Grid,
			FChartTraversalContext& Charting
		);
	};
}
