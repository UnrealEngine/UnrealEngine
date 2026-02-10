// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"

#include "Facades/PVAttributes.h"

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

struct FPVBranchDescription
{
	int32 ParentBranchIndex = INDEX_NONE;
	int32 BranchIndex = INDEX_NONE;
	TArray<int32> ChildBranchIndices;
	TArray<int32> PointIndices;
};

struct FPVBranchHierarchyDescription
{
	int32 RootBranchIndex = INDEX_NONE;
	TArray<FPVBranchDescription> Branches;
	TArray<FVector3f> Points;
	TArray<float> PointsRadii;

	int32 GetNumBranches() const { return Branches.Num(); }
	int32 GetNumBranchPoints() const { return Points.Num(); }

	enum class EValidateHierarchyResult
	{
		InvalidRootBranchIndex,
		InvalidRootBranchParentIndex,
		InvalidParentBranchIndex,
		InvalidBranchIndex,
		InvalidChildBranchIndex,
		InvalidPointIndex,
		BranchIndexMismatch,
		DisjointedHierarchy,
		CircularHierarchy,
		Success
	};
	EValidateHierarchyResult ValidateHierarchy() const;
};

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

	void AddDynamicMeshToCollection(const UE::Geometry::FDynamicMesh3& DynamicMesh, FManagedArrayCollection& InOutCollection, const FTransform& Offset = FTransform::Identity);
	
	void AddBranchHierarchiesToCollection(const TArray<FPVBranchHierarchyDescription>& BranchHierarchyDescriptions, FManagedArrayCollection& OutCollection);

	TArray<int32> GetUniqueVertexIndices(const UE::Geometry::FDynamicMesh3& DynamicMesh, const TArray<int32>& TriangleIds);

	TArray<int32> GetVertexNeighbours(const UE::Geometry::FDynamicMesh3& DynamicMesh, int32 VertexID);

	TArray<int32> FindVerticesInRadius(const UE::Geometry::FDynamicMeshAABBTree3& DynamicMeshAABBTree, const FVector& Pos, float Radius);
	
	struct FMeshBranchHierarchy
	{
		struct FBranch
		{
			TArray<int32> BranchPoints;
			int32 ParentBranch = INDEX_NONE;
		};

		TArray<FBranch> Branches;
	};

	void ComputeDynamicMeshBranchHierarchies(
		const UE::Geometry::FDynamicMesh3& DynamicMesh,
		const FBooleanVertexAttribute& RootPointsAttribute,
		const FBooleanVertexAttribute& EndPointsAttribute,
		const FFloatVertexAttribute& VertexScaleAttribute,
		FFloatVertexAttribute& LengthFromRootAttribute,
		FIntVertexAttribute& NextBranchPointAttribute,
		const TFunction<bool(int32)>& VertexFilterPredicate,
		TArray<FMeshBranchHierarchy>& OutDynamicMeshBranchHierarchies
	);

	void ConvertDynamicMeshBranchHierarchiesToBranchDescription(
		const UE::Geometry::FDynamicMesh3& DynamicMesh,
		const FFloatVertexAttribute& VertexScaleAttribute,
		const FBooleanVertexAttribute& EndPointAttribute,
		const TArray<FMeshBranchHierarchy>& InMeshBranchHierarchies,
		TArray<FPVBranchHierarchyDescription>& OutBranchHierarchyDescriptions
	);
}

namespace PV::ImportHelper
{
	// Creates a collection containing all attributes (of the supplied size) required for creating PV growth data.
	void CreateEmptyGrowthData(FManagedArrayCollection& OutCollection, int32 NumBranchPoints, int32 NumFoliagePoints, int32 NumBranches, int32 NumFoliageMeshes);

	void FillAttributesFromBranchHierarchy(
		FManagedArrayCollection& OutCollection,
		TArrayView<const FPVBranchHierarchyDescription> InBranchHierarchies
	);

	// Copies the branch hierarchies from the input BranchHierarchies to the attributes.
	// Assumes the attributes are large enough to receive the hierarchies.
	void FillAttributesFromBranchHierarchy(
		PV::FPointPositionAttributeView PointPositionAttribute,
		PV::FPointScaleAttributeView PointScaleAttribute,
		PV::FBranchPointsAttributeView BranchPointsAttribute,
		PV::FBranchParentsAttributeView BranchParentsAttribute,
		PV::FBranchChildrenAttributeView BranchChildrenAttribute,
		PV::FBranchParentNumberAttributeView BranchParentNumberAttribute,
		PV::FBranchNumberAttributeView BranchNumberAttribute,
		PV::FBranchHierarchyNumberAttributeView BranchHierarchyNumberAttribute,
		PV::FBranchPlantNumberAttributeView BranchPlantNumberAttribute,
		TArrayView<const FPVBranchHierarchyDescription> InBranchHierarchies
	);

	// Re-computes the point bud numbers and writes them to the BudNumber and BranchSourceBudNumber attributes.
	void ComputeBudNumbers(
		FPointBudNumberAttributeView PointBudNumberAttribute,
		FBranchSourceBudNumberAttributeView BranchSourceBudNumberAttribute,
		FBranchPointsAttributeConstView BranchPointsAttribute
	);

	// Re-computes all njord pixel indices and writes them to the NjordPixelIndexAttribute.
	void ComputeNjordPixelIndex(
		PV::FPointNjordPixelIndexAttributeView PointNjordPixelIndexAttribute,
		PV::FBranchPointsAttributeConstView BranchPointsAttribute,
		PV::FBranchParentNumberAttributeConstView BranchParentNumberAttribute,
		PV::FBranchNumberAttributeConstView BranchNumberAttribute,
		PV::FBranchChildrenAttributeConstView BranchChildrenAttribute
	);

	// Re-computes the length from root and length from seed for all points.
	// NOTE: Assumes fused points
	void ComputeLengthFromRoot(
		PV::FPointLengthFromRootAttributeView PointLengthFromRootAttribute,
		PV::FPointLengthFromSeedAttributeView PointLengthFromSeedAttribute,
		PV::FPointPositionAttributeConstView PointPositionAttribute,
		PV::FBranchPointsAttributeConstView BranchPointsAttribute,
		PV::FBranchParentNumberAttributeConstView BranchParentNumberAttribute,
		PV::FBranchNumberAttributeConstView BranchNumberAttribute,
		PV::FBranchChildrenAttributeConstView BranchChildrenAttribute
	);

	// Re-computes bud development for all points using the existing branch hierarchy and plant gradient. 
	// NOTE: Assumes fused points
	void ComputeBudDevelopment(
		PV::FBudDevelopmentAttributeView BudDevelopmentAttribute,
		PV::FPointPlantGradientAttributeConstView PointPlantGradientAttribute,
		PV::FBranchPointsAttributeConstView BranchPointsAttribute,
		PV::FBranchParentNumberAttributeConstView BranchParentNumberAttribute,
		PV::FBranchParentsAttributeConstView BranchParentsAttribute,
		PV::FBranchNumberAttributeConstView BranchNumberAttribute
	);

	// Re-computes the bud directions for all points.
	// NOTE: Assumes fused points
	void ComputeBudDirections(
		PV::FBudDirectionAttributeView BudDirectionAttribute,
		PV::FPointPositionAttributeConstView PointPositionAttribute,
		PV::FBranchChildrenAttributeConstView BranchChildrenAttribute,
		PV::FBranchParentNumberAttributeConstView BranchParentNumberAttribute,
		PV::FBranchNumberAttributeConstView BranchNumberAttribute,
		PV::FBranchPointsAttributeConstView BranchPointsAttribute
	);

	// Re-computes the bud hormone levels using the plant gradient for all points.
	void ComputeBudHormoneLevels(
		PV::FBudHormoneLevelsAttributeView BudHormoneLevelsAttribute,
		PV::FPointPlantGradientAttributeConstView PointPlantGradientAttribute
	);

	// Re-computes the point- ground gradient, scale gradient, plant gradient, and branch gradient.
	void ComputeGradients(
		PV::FPointGroundGradientAttributeView PointGroundGradientAttribute,
		PV::FPointScaleGradientAttributeView PointScaleGradientAttribute,
		PV::FPointPlantGradientAttributeView PointPlantGradientAttribute,
		PV::FPointBranchGradientAttributeView PointBranchGradientAttribute,
		PV::FPointLengthFromRootAttributeConstView PointLengthFromRootAttribute,
		PV::FPointScaleAttributeConstView PointScaleAttribute,
		PV::FBranchPointsAttributeConstView BranchPointsAttribute,
		PV::FBranchParentNumberAttributeConstView BranchParentNumberAttribute,
		PV::FBranchNumberAttributeConstView BranchNumberAttribute,
		PV::FBranchChildrenAttributeConstView BranchChildrenAttribute
	);

	// Re-computes the bud status for all points.
	// NOTE: Assumes fused points
	void ComputeBudStatus(
		PV::FBudStatusAttributeView BudStatusAttribute,
		PV::FBranchPointsAttributeConstView BranchPointsAttribute,
		PV::FBranchParentNumberAttributeConstView BranchParentNumberAttribute,
		PV::FBranchNumberAttributeConstView BranchNumberAttribute,
		PV::FBranchChildrenAttributeConstView BranchChildrenAttribute
	);

	// Re-computes the bud lateral meristem for all points.
	void ComputeBudLateralMeristem(
		PV::FBudLateralMeristemAttributeView BudLateralMeristemAttribute,
		PV::FPointPositionAttributeConstView PointPositionAttribute,
		PV::FPointScaleAttributeConstView PointScaleAttribute,
		PV::FPointLengthFromRootAttributeConstView PointLengthFromRootAttribute,
		PV::FBudDirectionAttributeConstView BudDirectionAttribute,
		PV::FBranchPointsAttributeConstView BranchPointsAttribute,
		PV::FBranchParentNumberAttributeConstView BranchParentNumberAttribute,
		PV::FBranchChildrenAttributeConstView BranchChildrenAttribute,
		PV::FBranchNumberAttributeConstView BranchNumberAttribute
	);

	// Re-computes the bud light detected for all points.
	void ComputeBudLightDetected(PV::FBudLightDetectedAttributeView BudLightDetectedAttribute);

	// This function ensures all points have a valid point scale by walking the point hierarchy
	// and finding points with missing point scales. It then interpolates the missing point scales
	// using the point scale of the parent/child points.
	void InterpolatePointsScales(
		PV::FPointScaleAttributeView PointScaleAttribute,
		PV::FPointLengthFromRootAttributeConstView PointLengthFromRootAttribute,
		PV::FBranchPointsAttributeConstView BranchPointsAttribute,
		PV::FBranchParentNumberAttributeConstView BranchParentNumberAttribute,
		PV::FBranchChildrenAttributeConstView BranchChildrenAttribute,
		PV::FBranchNumberAttributeConstView BranchNumberAttribute
	);

	// Converts a growth data collection with fused points to a split points collection.
	// Will not validate that the input collection has split points.
	// NOTE: Assumes input collection is valid growth data.
	bool SplitFusedPoints(FManagedArrayCollection& Collection);

	void ConnectDisconnectedBranches(FPVBranchHierarchyDescription& InOutBranchHierarchy);

	void FuseCollinearBranches(FPVBranchHierarchyDescription& InOutBranchHierarchy);

	bool GenerateGrowthDataFromBranchHierarchies(FManagedArrayCollection& OutCollection, TArrayView<const FPVBranchHierarchyDescription> InBranchHierarchies, bool bSplitPoints = true);

	bool GenerateGrowthDataFromBranchHierarchy(FManagedArrayCollection& OutCollection, const FPVBranchHierarchyDescription& InBranchHierarchy, bool bSplitPoints = true);

	void DistToBranch(const FVector3f& Point, const TArray<FVector3f>& Points, const TArray<int32>& BranchPointIndices, FVector3f& OutClosestPoint, float& OutDistSquared, int32& OutPointIndex);

	float DistToBranch(const FVector3f& Point, const TArray<FVector3f>& Points, const TArray<int32>& BranchPointIndices);

	// Returns array of parent branch index for each supplied branch. Root branch will have parent index INDEX_NONE.
	TArray<int32> EstimateBranchHierarchy(const TArray<FVector3f>& Points, const TArray<TArray<int32>>& Branches, int32 RootBranchIndex);

	int32 FindRootBranch(const TArray<FVector3f>& InPoints, const TArray<TArray<int32>>& BranchIndices);

	FPVBranchHierarchyDescription CreateBranchHierarchyFromPoints(const TArray<FVector3f>& InPoints, const TArray<float>& InPointsRadii, const TArray<TArray<int32>>& InBranchPointIndices);
};