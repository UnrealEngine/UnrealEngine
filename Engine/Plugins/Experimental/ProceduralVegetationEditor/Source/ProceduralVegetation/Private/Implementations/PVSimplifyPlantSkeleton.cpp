// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVSimplifyPlantSkeleton.h"
#include "Helpers/PVPlantTraversalHelper.h"
#include "Polyline3.h"
#include "Implementations/PVCarve.h"

void PV::SimplifyPlantSkeleton(FManagedArrayCollection& InOutCollection, float SimplificationAmount)
{
	using namespace PV::PlantTraversalHelper;
	using namespace UE::Geometry;

	const PV::FPointPositionAttributeConstView PointPositionAttribute = PV::FPointPositionAttribute::FindAttribute(InOutCollection);
	const PV::FBranchChildrenAttributeConstView BranchChildrenAttribute = PV::FBranchChildrenAttribute::FindAttribute(InOutCollection);
	const PV::FBranchParentNumberAttributeConstView BranchParentNumberAttribute = PV::FBranchParentNumberAttribute::FindAttribute(InOutCollection);
	const PV::FBranchNumberAttributeConstView BranchNumberAttribute = PV::FBranchNumberAttribute::FindAttribute(InOutCollection);
	const PV::FBranchPointsAttributeConstView BranchPointsAttribute = PV::FBranchPointsAttribute::FindAttribute(InOutCollection);
	const PV::FPointLengthFromRootAttributeConstView PointLengthFromRootAttribute = PV::FPointLengthFromRootAttribute::FindAttribute(InOutCollection);
	const PV::FBranchFoliageIDsAttributeConstView BranchFoliageIDsAttribute = PV::FBranchFoliageIDsAttribute::FindAttribute(InOutCollection);
	const PV::FFoliageLengthFromRootAttributeConstView FoliageLengthFromRootAttribute = PV::FFoliageLengthFromRootAttribute::FindAttribute(InOutCollection);

	if (!PointPositionAttribute
		|| !BranchChildrenAttribute
		|| !BranchParentNumberAttribute
		|| !BranchNumberAttribute
		|| !BranchPointsAttribute
		|| !PointLengthFromRootAttribute
		|| !BranchFoliageIDsAttribute
		|| !FoliageLengthFromRootAttribute)
	{
		return;
	}

	const bool bHasFusedPoints = HasFusedPoints(BranchPointsAttribute, BranchParentNumberAttribute, BranchNumberAttribute);
	const auto GetNumAxillaryBranches = [&](int32 BranchIndex, int32 BranchPointIndex)
	{
		if (bHasFusedPoints)
		{
			return GetBranchPointChildBranchIndices_FusedPoints(
				BranchChildrenAttribute,
				BranchParentNumberAttribute,
				BranchNumberAttribute,
				BranchPointsAttribute,
				BranchIndex,
				BranchPointIndex
			).Num();
		}
		else
		{
			return GetBranchPointChildBranchIndices_SplitPoints(
				BranchChildrenAttribute,
				BranchParentNumberAttribute,
				BranchNumberAttribute,
				BranchPointsAttribute,
				PointLengthFromRootAttribute,
				BranchIndex,
				BranchPointIndex
			).Num();
		}
	};

	TArray<bool> PointsToRemove;
	PointsToRemove.Init(false, PointPositionAttribute.Num());

	TArray<bool> BranchesToRemove;
	BranchesToRemove.Init(false, BranchNumberAttribute.Num());

	TArray<bool> FoliageInstancesToRemove;
	FoliageInstancesToRemove.Init(false, FoliageLengthFromRootAttribute.Num());

	TArray<int32> NewVertexIndices;
	const auto SimplifySegment = [&](
		const TArray<int32>& BranchPoints,
		UE::Geometry::FPolyline3f& Polyline,
		int32 SegmentStartIdx,
		int32 BranchIndex)
	{
		const float LineDeviationTolerance = SimplificationAmount;
		const float ClusterTolerance = 0.001;
		Polyline.Simplify(ClusterTolerance, LineDeviationTolerance, NewVertexIndices);

		for (int32 i = 1; i < NewVertexIndices.Num(); ++i)
		{
			const int32 PrevBranchPointIndex = SegmentStartIdx + NewVertexIndices[i - 1];
			const int32 ThisBranchPointIndex = SegmentStartIdx + NewVertexIndices[i];

			for (int32 BranchPointIndex = PrevBranchPointIndex + 1; BranchPointIndex < ThisBranchPointIndex; ++BranchPointIndex)
			{
				PointsToRemove[BranchPoints[BranchPointIndex]] = true;

				const TArray<int32> BranchSegmentFoliageEntryIds = GetBranchPointFoliageEntryIds(
					BranchPointsAttribute,
					PointLengthFromRootAttribute,
					BranchFoliageIDsAttribute,
					FoliageLengthFromRootAttribute,
					BranchIndex,
					BranchPointIndex
				);

				for (int32 FoliageEntryIndex : BranchSegmentFoliageEntryIds)
				{
					FoliageInstancesToRemove[FoliageEntryIndex] = true;
				}
			}
		}
	};

	UE::Geometry::FPolyline3f Polyline;
	for (int32 BranchIndex = 0; BranchIndex < BranchPointsAttribute.Num(); ++BranchIndex)
	{
		const TArray<int32>& BranchPoints = BranchPointsAttribute[BranchIndex];
		Polyline.Clear(BranchPoints.Num());

		int32 SegmentStartIdx = 0;
		for (int32 BranchPointIndex = 0; BranchPointIndex < BranchPoints.Num(); ++BranchPointIndex)
		{
			const int32 PointIndex = BranchPoints[BranchPointIndex];
			Polyline.AppendVertex(PointPositionAttribute[PointIndex]);
			if (GetNumAxillaryBranches(BranchIndex, BranchPointIndex) > 0)
			{
				SimplifySegment(BranchPoints, Polyline, SegmentStartIdx, BranchIndex);
				Polyline.Clear();
				Polyline.AppendVertex(PointPositionAttribute[PointIndex]);
				SegmentStartIdx = BranchPointIndex;
			}
		}
		SimplifySegment(BranchPoints, Polyline, SegmentStartIdx, BranchIndex);
	}

	const FManagedArrayCollection SourceCollection = InOutCollection;
	FPVCarve::RemoveEntriesAndRecomputeAttributes(
		InOutCollection,
		SourceCollection,
		PointsToRemove,
		BranchesToRemove,
		FoliageInstancesToRemove
	);
}
