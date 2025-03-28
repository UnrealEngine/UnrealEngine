// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once 
#include "UObject/NameTypes.h"
#include "Containers/Array.h"
#include "RBFInterpolation.generated.h"

namespace UE::Geometry
{
	class FDynamicMesh3;
}

USTRUCT()
struct MESHRESIZINGCORE_API FMeshResizingRBFInterpolationData
{
	GENERATED_BODY()

	UPROPERTY()
	TArray<uint32> SampleIndices;
	UPROPERTY()
	TArray<FVector3f> SampleRestPositions;
	UPROPERTY()
	TArray<float> InterpolationWeights;
};

namespace UE::MeshResizing
{
	struct MESHRESIZINGCORE_API FRBFInterpolation
	{

		static void GenerateWeights(const UE::Geometry::FDynamicMesh3& BaseMesh, int32 NumInterpolationPoints, FMeshResizingRBFInterpolationData& OutData);
		static void DeformPoints(const TArray<FVector3f>& TargetPositions, const FMeshResizingRBFInterpolationData& InterpolationData, bool bInterpolateNormals,  UE::Geometry::FDynamicMesh3& DeformingMesh);
	};
}

