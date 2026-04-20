// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "VEUVVoxelGrid.h"
#include "VEUVSolver.h"

namespace VEUV
{
	struct FNormalization;

	class FSampling
	{
	public:
		/**
		 * Sample all voxels
	 	 * @param Grid Parent grid
		 * @param Config Build config
		 * @param Norm Normalization state
		 * @param Vertices Mesh vertex set
		 * @param Faces Mesh face set
		 * @param VertexVoxelIndices All vertex to voxel associations
		 */
		static void SampleVoxels(
			FVoxelGrid& Grid,
			const FConfig& Config,
			const FNormalization& Norm,
			const TArray<Eigen::Vector3f>& Vertices,
			const TArray<Eigen::Vector3i>& Faces,
			const TArray<int32>& VertexVoxelIndices
		);

		/**
		 * Adaptively resample voxels on error
    	 * @param Grid Parent grid
		 * @param Config Build config
		 * @param Norm Normalization state
		 * @param Region The solve region to evaluate error against
		 * @param Vertices Mesh vertex set
		 * @param Faces Mesh face set
		 */
		static int32 AdaptiveResample(
			FVoxelGrid& Grid,
			const FConfig& Config,
			const FNormalization& Norm,
			const FSolveRegion& Region,
			const TArray<Eigen::Vector3f>& Vertices,
			const TArray<Eigen::Vector3i>& Faces
		);
	};
}
