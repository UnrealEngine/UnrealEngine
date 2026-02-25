// Copyright Epic Games, Inc. All Rights Reserved.

#include "Graph/DataOverride/PCGDataOverridePoints.h"

#include "Data/PCGBasePointData.h"
#include "Data/PCGPointArrayData.h"
#include "Graph/DataOverride/PCGDataOverrideHelpers.h"

PCGIndexing::FPCGIndexCollection FPCGPointDeltaBase::FilterCandidates(const UPCGData* InData) const
{
	if (const UPCGBasePointData* PointData = Cast<UPCGBasePointData>(InData))
	{
		PCGIndexing::FPCGIndexCollection Collection(PointData->GetNumPoints());

		TArray<int32> CandidateIndices;
		const PCGPointOctree::FPointOctree& Octree = PointData->GetPointOctree();

		Octree.FindElementsWithBoundsTest(
			Bounds,
			[&CandidateIndices](const PCGPointOctree::FPointRef& Ref)
			{
				CandidateIndices.Add(Ref.Index);
			});

		Collection += CandidateIndices;

		return Collection;
	}

	return PCGIndexing::FPCGIndexCollection::Invalid();
}

int32 FPCGPointDeltaBase::Resolve(const UPCGData* InData, const PCGIndexing::FPCGIndexCollection& FilteredCandidates, const FPCGDeltaSettings& DeltaSettings) const
{
	using namespace PCG::DataOverride;

	int32 ResolvedIndex = INDEX_NONE;
	const UPCGBasePointData* PointData = Cast<UPCGBasePointData>(InData);
	if (!PointData)
	{
		return ResolvedIndex;
	}

	auto ComputeKey = [&DeltaSettings](const FTransform& InTransform, const FBox& InWorldBounds) -> FPCGDeltaKey
	{
		switch (DeltaSettings.KeyTarget)
		{
			case EPCGSpatialKeyTarget::Position:
				return Keys::FPCGLocationDeltaKey(InTransform.GetLocation(), DeltaSettings.SpatialTolerance);
			case EPCGSpatialKeyTarget::AABB:
				return Keys::FPCGAABBDeltaKey(InWorldBounds, DeltaSettings.SpatialTolerance);
			case EPCGSpatialKeyTarget::Transform:
				return Keys::FPCGTransformDeltaKey(InTransform, DeltaSettings.SpatialTolerance);
			default:
				return {};
		}
	};

	FPCGDeltaKey DeltaKey = ComputeKey(OriginalTransform, Bounds);

	FilteredCandidates.ForEach([&ResolvedIndex, &DeltaKey, ComputeKey, PointData](const PCGIndexing::FPCGIndexRange& IndexRange)
	{
		for (int32 Index = IndexRange.StartIndex; Index < IndexRange.EndIndex; ++Index)
		{
			FTransform Transform = PointData->GetTransform(Index);
			FBox LocalBounds = PointData->GetLocalBounds(Index);
			FBox WorldBounds = LocalBounds.TransformBy(Transform);

			FPCGDeltaKey CandidateKey = ComputeKey(Transform, WorldBounds);
			if (DeltaKey == CandidateKey)
			{
				ResolvedIndex = Index;
				return true;
			}
		}

		return false;
	});

	return ResolvedIndex;
}

FName FPCGPointEditDelta::GetDeltaName() const
{
	return GetDeltaNameStatic();
}

bool FPCGPointEditDelta::Apply(UPCGData* InData, const int32 ResolvedIndex) const
{
	if (UPCGPointArrayData* PointData = Cast<UPCGPointArrayData>(InData))
	{
		if (PointData->IsEmpty())
		{
			return false;
		}

		TPCGValueRange<FTransform> TransformRange = PointData->GetTransformValueRange();

		if (TransformRange.IsValidIndex(ResolvedIndex))
		{
			if (bOverridePosition)
			{
				TransformRange[ResolvedIndex].SetLocation(TransformOverride.GetLocation());
			}

			if (bOverrideRotation)
			{
				TransformRange[ResolvedIndex].SetRotation(TransformOverride.GetRotation());
			}

			if (bOverrideScale)
			{
				TransformRange[ResolvedIndex].SetScale3D(TransformOverride.GetScale3D());
			}

			return true;
		}
	}
	// @todo_pcg: Add the path to evaluate the other point data

	return false;
}

FName FPCGPointDeletionDelta::GetDeltaName() const
{
	return GetDeltaNameStatic();
}

bool FPCGPointDeletionDelta::Apply(UPCGData* InData, const int32 ResolvedIndex) const
{
	if (UPCGPointArrayData* PointData = Cast<UPCGPointArrayData>(InData))
	{
		if (PointData->IsEmpty() || ResolvedIndex == INDEX_NONE)
		{
			return false;
		}

		TPCGValueRange<FTransform> TransformRange = PointData->GetTransformValueRange();
		if (TransformRange.IsValidIndex(ResolvedIndex))
		{
			// @todo_pcg: To be discussed and fixed in second pass. For now, we'll set the scale to 0,0,0. We should
			// delete the point, but deletion of a point introduces index instability, so it should happen last or it may thrash the octree.
			TransformRange[ResolvedIndex].SetScale3D(FVector::ZeroVector);
			return true;
		}
	}

	return false;
}

FName FPCGPointInsertionDelta::GetDeltaName() const
{
	return GetDeltaNameStatic();
}

PCGIndexing::FPCGIndexCollection FPCGPointInsertionDelta::FilterCandidates(const UPCGData* InData) const
{
	// Filtering not needed. Points are simply injected.
	return PCGIndexing::FPCGIndexCollection::Invalid();
}

bool FPCGPointInsertionDelta::Apply(UPCGData* InData, const int32 ResolvedIndex) const
{
	if (UPCGPointArrayData* PointData = Cast<UPCGPointArrayData>(InData))
	{
		if (InjectedPoints.IsEmpty())
		{
			return false;
		}

		const int32 OriginalPointCount = PointData->GetNumPoints();
		if (!ensure(std::numeric_limits<int32>::max() - OriginalPointCount >= InjectedPoints.Num()))
		{
			// Too many point injections
			return false;
		}

		PointData->SetNumPoints(OriginalPointCount + InjectedPoints.Num());

		FPCGPointValueRanges PointRanges(PointData, /*bAllocate=*/true);

		for (int32 I = 0; I < InjectedPoints.Num(); ++I)
		{
			PointRanges.SetFromPoint(OriginalPointCount + I, InjectedPoints[I]);
		}

		return true;
	}
	// @todo_pcg: Add the path to evaluate the other point data

	return false;
}
