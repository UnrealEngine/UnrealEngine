// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once 
#include "UObject/NameTypes.h"
#include "Containers/Array.h"

namespace UE::Geometry
{
	class FDynamicMesh3;
}
namespace UE::MeshResizing
{
	struct MESHRESIZINGCORE_API FRBFInterpolation
	{

		struct FInterpolationData
		{
			TArray<uint32> SampleIndices;
			TArray<FVector3f> SampleRestPositions;
			TArray<float> InterpolationWeights;
		};

		static void GenerateWeights(const UE::Geometry::FDynamicMesh3& BaseMesh, int32 NumInterpolationPoints, FInterpolationData& OutData);
		static void DeformPoints(const TArray<FVector3f>& TargetPositions, const FInterpolationData& InterpolationData, UE::Geometry::FDynamicMesh3& DeformingMesh);
	};
}

