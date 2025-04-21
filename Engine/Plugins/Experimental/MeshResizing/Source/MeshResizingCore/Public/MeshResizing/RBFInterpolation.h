// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once 
#include "UObject/NameTypes.h"
#include "Containers/Array.h"
#include "RBFInterpolation.generated.h"

namespace UE::Geometry
{
	class FDynamicMesh3;
}
struct FMeshDescription;

USTRUCT()
struct MESHRESIZINGCORE_API FMeshResizingRBFInterpolationData
{
	GENERATED_BODY()

	UPROPERTY()
	TArray<int32> SampleIndices;
	UPROPERTY()
	TArray<FVector3f> SampleRestPositions;
	UPROPERTY()
	TArray<float> InterpolationWeights;
};

namespace UE::MeshResizing
{
	struct MESHRESIZINGCORE_API FRBFInterpolation
	{
		static void GenerateWeights(const TConstArrayView<FVector3f>& SourcePositions, int32 NumInterpolationPoints, FMeshResizingRBFInterpolationData& OutData);
		static void GenerateWeights(const UE::Geometry::FDynamicMesh3& BaseMesh, int32 NumInterpolationPoints, FMeshResizingRBFInterpolationData& OutData);
		static void GenerateWeights(const FMeshDescription& BaseMesh, int32 NumInterpolationPoints, FMeshResizingRBFInterpolationData& OutData);
		static void DeformPoints(const TArray<FVector3f>& TargetPositions, const FMeshResizingRBFInterpolationData& InterpolationData, bool bInterpolateNormals,  UE::Geometry::FDynamicMesh3& DeformingMesh);
		static void DeformPoints(const FMeshDescription& TargetMesh, const FMeshResizingRBFInterpolationData& InterpolationData, bool bInterpolateNormals, UE::Geometry::FDynamicMesh3& DeformingMesh);
	};
}

