// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "PVPlantDescription.h"

namespace PV::Facades
{
	class FPointFacade;
	class FBranchFacade;
	class FPlantFacade;
};

struct FManagedArrayCollection;
class UProceduralVegetationPreset;
class UPackage;

namespace PV::Import::Helper
{
	void CreateEmptyGrowthData(FManagedArrayCollection& OutCollection, int32 NumBranchPoints, int32 NumFoliagePoints, int32 NumBranches, int32 NumFoliageMeshes);

	void FillGrowthDataFromBranchHierarchyDescription(FManagedArrayCollection& Collection, const FPVBranchHierarchyDescription& InBranchHierarchy);

	void FillGrowthDataFromFoliageDescription(FManagedArrayCollection& Collection, const FPVFoliageDescription& InFoliageDescription, const FPVBranchHierarchyDescription& InBranchHierarchy);

	void ComputeLengthFromRoot(PV::Facades::FPointFacade& PointFacade, const PV::Facades::FBranchFacade& BranchFacade, const PV::Facades::FPlantFacade& PlantFacade);

	void ComputeBudDevelopment(PV::Facades::FPointFacade& PointFacade, const PV::Facades::FBranchFacade& BranchFacade, const PV::Facades::FPlantFacade& PlantFacade);

	void ComputeBudDirections(PV::Facades::FPointFacade& PointFacade, const PV::Facades::FBranchFacade& BranchFacade, const PV::Facades::FPlantFacade& PlantFacade);

	void InterpolatePointsScales(PV::Facades::FPointFacade& PointFacade, const PV::Facades::FBranchFacade& BranchFacade, const PV::Facades::FPlantFacade& PlantFacade);

	bool SplitFusedPoints(FManagedArrayCollection& Collection);

	void ConnectDisconnectedBranches(FPVBranchHierarchyDescription& InOutBranchHierarchy);

	void FuseCollinearBranches(FPVBranchHierarchyDescription& InOutBranchHierarchy);

	bool GenerateGrowthDataFromPlantDescription(FManagedArrayCollection& InOutCollection, const FPVPlantDescription& InPlantDescription);

	bool GenerateProceduralVegetationPresetFromPlantDescription(const FPVPlantDescription& InPlantDescription, UProceduralVegetationPreset* InOutProceduralVegetationPreset);

	void DistToBranch(const FVector3f& Point, const TArray<FVector3f>& Points, const TArray<int32>& BranchPointIndices, FVector3f& OutClosestPoint, float& OutDistSquared, int32& OutPointIndex);

	float DistToBranch(const FVector3f& Point, const TArray<FVector3f>& Points, const TArray<int32>& BranchPointIndices);

	// Returns array of parent branch index for each supplied branch. Root branch will have parent index INDEX_NONE.
	TArray<int32> EstimateBranchHierarchy(const TArray<FVector3f>& Points, const TArray<TArray<int32>>& Branches, int32 RootBranchIndex);

	int32 FindRootBranch(const TArray<FVector3f>& InPoints, const TArray<TArray<int32>>& BranchIndices);

	FPVBranchHierarchyDescription CreateBranchHierarchyFromPoints(const TArray<FVector3f>& InPoints, const TArray<float>& InPointsRadii, const TArray<TArray<int32>>& InBranchPointIndices);
};