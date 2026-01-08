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

namespace PV
{
	template<typename T> class TDynamicMeshVertexAttributeDefinition;
	template<typename AttribValueType> class TDynamicMeshVertexAttributeExt;
	template<typename AttribValueType> class TVertexAttributeView;
}

namespace UE::Geometry
{
	class FDynamicMesh3;
	template<class T> class TMeshAABBTree3;
	using FDynamicMeshAABBTree3 = TMeshAABBTree3<FDynamicMesh3>;
}

namespace PV::DynamicMeshHelper
{
	using FBooleanVertexAttribute = TDynamicMeshVertexAttributeExt<bool>;
	using FIntVertexAttribute     = TDynamicMeshVertexAttributeExt<int32>;
	using FFloatVertexAttribute   = TDynamicMeshVertexAttributeExt<float>;

	extern const TUniquePtr<TDynamicMeshVertexAttributeDefinition<float>> VertexScaleAttributeDefinition;
	extern const TUniquePtr<TDynamicMeshVertexAttributeDefinition<bool>> EndPointAttributeDefinition;
	extern const TUniquePtr<TDynamicMeshVertexAttributeDefinition<bool>> RootPointAttributeDefinition;
	extern const TUniquePtr<TDynamicMeshVertexAttributeDefinition<float>> LengthFromRootAttributeDefinition;
	extern const TUniquePtr<TDynamicMeshVertexAttributeDefinition<int32>> NextBranchPointAttributeDefinition;

	void AddDynamicMeshToCollection(const UE::Geometry::FDynamicMesh3& DynamicMesh, FManagedArrayCollection& InOutCollection);
	
	void AddBranchHierarchiesToCollection(const TArray<FPVBranchHierarchyDescription>& BranchHierarchyDescriptions, FManagedArrayCollection& OutCollection);

	TArray<int32> GetUniqueVertexIndices(const UE::Geometry::FDynamicMesh3& DynamicMesh, const TArray<int32>& TriangleIds);

	TArray<int32> GetVertexNeighbours(const UE::Geometry::FDynamicMesh3& DynamicMesh, int32 VertexID);

	TArray<int32> FindVerticesInRadius(const UE::Geometry::FDynamicMeshAABBTree3& DynamicMeshAABBTree, const FVector& Pos, float Radius);
	
	void ComputeBranchHierarchies(
		const UE::Geometry::FDynamicMesh3& DynamicMesh,
		const FBooleanVertexAttribute& RootPointsAttribute,
		const FBooleanVertexAttribute& EndPointsAttribute,
		const FFloatVertexAttribute& VertexScaleAttribute,
		FFloatVertexAttribute& LengthFromRootAttribute,
		FIntVertexAttribute& NextBranchPointAttribute,
		const TFunction<bool(int32)>& VertexFilterPredicate,
		TArray<FPVBranchHierarchyDescription>& OutBranchHierarchyDescriptions
	);
}

namespace PV::Import::Helper
{
	void CreateEmptyGrowthData(FManagedArrayCollection& OutCollection, int32 NumBranchPoints, int32 NumFoliagePoints, int32 NumBranches, int32 NumFoliageMeshes);

	void FillGrowthDataFromBranchHierarchyDescription(
		FManagedArrayCollection& Collection, 
		const TArray<FPVBranchHierarchyDescription>& InBranchHierarchies
	);

	void FillGrowthDataFromFoliageDescription(
		FManagedArrayCollection& Collection, 
		const FPVFoliageDescription& InFoliageDescription, 
		const TArray<FPVBranchHierarchyDescription>& InBranchHierarchies
	);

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