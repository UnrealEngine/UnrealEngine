// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "UObject/ObjectMacros.h"
#include "GroomSettings.h"
#include "HairStrandsInterface.h"
#include "HairStrandsMeshProjection.h"
#include "HairStrandsDatas.h"
#include "GroomBindingAsset.h"

class ITargetPlatform;
class UGroomBindingAsset;

struct HAIRSTRANDSCORE_API FGroomBindingBuilder
{
	struct FInput
	{
		FInput() = default;
		FInput(UGroomBindingAsset* BindingAsset, const ITargetPlatform* TargetPlatform, int32 InSourceMeshLOD, int32 InTargetMeshMinLOD);

		EGroomBindingMeshType BindingType = EGroomBindingMeshType::SkeletalMesh;
		int32 NumInterpolationPoints = 0;
		int32 MatchingSection = 0;
		FName TargetBindingAttribute = NAME_None;

		// These must be initialized to valid LODs.
		// 
		// When binding to a geometry cache, they must be set to 0.
		int32 SourceMeshLOD = INDEX_NONE;
		int32 TargetMeshMinLOD = INDEX_NONE;

		bool bHasValidTarget = false;
		UGroomAsset* GroomAsset = nullptr;
		USkeletalMesh* SourceSkeletalMesh = nullptr;
		USkeletalMesh* TargetSkeletalMesh = nullptr;
		UGeometryCache* SourceGeometryCache = nullptr;
		UGeometryCache* TargetGeometryCache = nullptr;
	};

	static FString GetVersion();

	// Build binding asset data
	UE_DEPRECATED(5.4, "Please do not access this funciton; but rather call BindingAsset->CacheDerivedDatas()")
	static bool BuildBinding(UGroomBindingAsset* BindingAsset, bool bInitResource);

	// Build binding asset data
	UE_DEPRECATED(5.4, "Please do not access this funciton; but rather call BindingAsset->CacheDerivedDatas()")
	static bool BuildBinding(UGroomBindingAsset* BindingAsset, uint32 InGroupIndex);

	// Build binding asset data
	//
	// The caller must ensure that the referenced mesh LODs stay loaded until this function returns.
	static bool BuildBinding(
		const FInput& In,
		uint32 InGroupIndex,
		const ITargetPlatform* TargetPlatform,
		UGroomBindingAsset::FHairGroupPlatformData& Out);

	// Extract root data from bulk data
	static void GetRootData(FHairStrandsRootData& Out, const FHairStrandsRootBulkData& In);
};

namespace GroomBinding_RBFWeighting
{
	struct HAIRSTRANDSCORE_API FPointsSampler
	{
		FPointsSampler(TArray<bool>& ValidPoints, const FVector3f* PointPositions, const int32 NumSamples);

		/** Build the sample position from the sample indices */
		void BuildPositions(const FVector3f* PointPositions);

		/** Compute the furthest point */
		void FurthestPoint(const int32 NumPoints, const FVector3f* PointPositions, const uint32 SampleIndex, TArray<bool>& ValidPoints, TArray<float>& PointsDistance);

		/** Compute the starting point */
		int32 StartingPoint(const TArray<bool>& ValidPoints, int32& NumPoints) const;

		/** List of sampled points */
		TArray<uint32> SampleIndices;

		/** List of sampled positions */
		TArray<FVector3f> SamplePositions;
	};


	struct HAIRSTRANDSCORE_API FWeightsBuilder
	{
		FWeightsBuilder(const uint32 NumRows, const uint32 NumColumns,
			const FVector3f* SourcePositions, const FVector3f* TargetPositions);

		/** Compute the weights by inverting the matrix*/
		void ComputeWeights(const uint32 NumRows, const uint32 NumColumns);

		/** Entries in the dense structure */
		TArray<float> MatrixEntries;

		/** Entries of the matrix inverse */
		TArray<float> InverseEntries;
	};
}