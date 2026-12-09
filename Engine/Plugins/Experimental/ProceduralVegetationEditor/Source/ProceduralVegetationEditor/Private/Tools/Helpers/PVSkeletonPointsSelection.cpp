// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tools/Helpers/PVSkeletonPointsSelection.h"

#include "Facades/PVBranchFacade.h"
#include "Facades/PVPointFacade.h"

#include "GeometryCollection/ManagedArrayCollection.h"

namespace PV::Tools::Internal
{
	float GetExtensionLimit(const FPVSkeletonSelectionParams& SelectionParams)
	{
		return SelectionParams.SkeletonSelectionMode == ESkeletonSelectionMode::SelectByNeighbours
			? static_cast<float>(SelectionParams.NumPointsSelection)
			: SelectionParams.SelectionDistance;
	}

	bool ShouldGrowAscendants(const ESkeletonSelectionGrowMode GrowMode)
	{
		return GrowMode == ESkeletonSelectionGrowMode::Ascendants || GrowMode == ESkeletonSelectionGrowMode::Both;
	}

	bool ShouldGrowDescendants(const ESkeletonSelectionGrowMode GrowMode)
	{
		return GrowMode == ESkeletonSelectionGrowMode::Descendants || GrowMode == ESkeletonSelectionGrowMode::Both;
	}

	// Walk one step toward the root: given a branch, find the (BranchIndex, BranchPointIndex) of the
	// parent-branch point whose length-from-root is just past this branch's root point.
	TPair<int32, int32> GetParentPointOnParentBranch(
		const PV::Facades::FPointFacade& PointFacade,
		const PV::Facades::FBranchFacade& BranchFacade,
		const int32 BranchIndex)
	{
		const int32 RootPointIndex = BranchFacade.GetRootPoint(BranchIndex);
		if (RootPointIndex != INDEX_NONE)
		{
			const float PointLFR = PointFacade.GetLengthFromRoot(RootPointIndex);
			const int32 ParentBranchIndex = BranchFacade.GetParentBranchIndex(BranchIndex);
			if (ParentBranchIndex != INDEX_NONE)
			{
				const TArray<int32>& ParentBranchPoints = BranchFacade.GetPoints(ParentBranchIndex);
				for (int32 BranchPointIndex = 0; BranchPointIndex < ParentBranchPoints.Num(); BranchPointIndex++)
				{
					if (PointFacade.GetLengthFromRoot(ParentBranchPoints[BranchPointIndex]) >= PointLFR)
					{
						return {ParentBranchIndex, BranchPointIndex};
					}
				}
			}
		}
		return {INDEX_NONE, INDEX_NONE};
	}

	// Find the immediate child branches whose root point sits in the segment between
	// (BranchIndex, BranchPointIndex) and the next point on the same branch.
	TArray<TPair<int32, int32>> GetChildPointsAtSegment(
		const PV::Facades::FPointFacade& PointFacade,
		const PV::Facades::FBranchFacade& BranchFacade,
		const int32 BranchIndex,
		const int32 BranchPointIndex,
		const TArray<int32>& ImmediateChildBranches)
	{
		const TArray<int32>& BranchPoints = BranchFacade.GetPoints(BranchIndex);

		const float PointLFR = PointFacade.GetLengthFromRoot(BranchPoints[BranchPointIndex]);
		const float NextPointLFR = BranchPoints.IsValidIndex(BranchPointIndex + 1)
			? PointFacade.GetLengthFromRoot(BranchPoints[BranchPointIndex + 1])
			: UE_MAX_FLT;

		TArray<TPair<int32, int32>> ChildPoints;
		for (int32 ChildBranch : ImmediateChildBranches)
		{
			const int32 ChildBranchIndex = BranchFacade.GetBranchNumbers().Find(ChildBranch);
			if (ChildBranchIndex != INDEX_NONE)
			{
				const int32 ChildBranchRootPointIndex = BranchFacade.GetRootPoint(ChildBranchIndex);
				if (ChildBranchRootPointIndex != INDEX_NONE)
				{
					const float ChildLFR = PointFacade.GetLengthFromRoot(ChildBranchRootPointIndex);
					if (ChildLFR >= PointLFR && ChildLFR < NextPointLFR)
					{
						ChildPoints.Emplace(ChildBranchIndex, 0);
					}
				}
			}
		}

		return ChildPoints;
	}
}

FSkeletonPointsSelection::FSkeletonPointsSelection(const TSharedPtr<const FManagedArrayCollection>& InCollection)
	: Collection(InCollection)
{
	check(Collection.IsValid());
}

void FSkeletonPointsSelection::SelectPoint(const int32 InBranchIndex, const int32 InBranchPointIndex)
{
	PrimarySelectedPoint.BranchIndex = InBranchIndex;
	PrimarySelectedPoint.BranchPointIndex = InBranchPointIndex;
	PrimarySelectedPoint.Weight = 1.0f;
	PrimarySelectedPoint.NeighbourIndex = 0;

	SelectedPoints.Empty();
}

void FSkeletonPointsSelection::ExtendSelection(const FPVSkeletonSelectionParams& SelectionParams, const TArray<FVector3f>& Offsets)
{
	check(Collection.IsValid());

	const PV::Facades::FPointFacade PointFacade(*Collection);
	const PV::Facades::FBranchFacade BranchFacade(*Collection);
	if (!PointFacade.IsValid() || !BranchFacade.IsValid())
	{
		return;
	}

	SelectedPoints.Empty();
	PrimarySelectedPoint.Weight = 0.0f;
	SelectedPoints.Add(PrimarySelectedPoint);

	const ESkeletonSelectionMode SelectionMode = SelectionParams.SkeletonSelectionMode;
	const ESkeletonSelectionGrowMode GrowMode = SelectionParams.SkeletonSelectionGrowMode;
	const bool bRestrictToPrimaryBranch = SelectionParams.bRestrictToPrimaryBranch;
	const float ExtensionLimit = PV::Tools::Internal::GetExtensionLimit(SelectionParams);

	switch (SelectionMode)
	{
	case ESkeletonSelectionMode::SelectByNeighbours:
		ExtendSelectionByNeighbours(PointFacade, BranchFacade, GrowMode, bRestrictToPrimaryBranch, ExtensionLimit);
		break;

	case ESkeletonSelectionMode::SelectByTreeDistance:
		ExtendSelectionByTreeDistance(PointFacade, BranchFacade, GrowMode, bRestrictToPrimaryBranch, Offsets, ExtensionLimit);
		break;

	case ESkeletonSelectionMode::SelectByEuclideanDistance:
		ExtendSelectionByEuclideanDistance(PointFacade, BranchFacade, bRestrictToPrimaryBranch, Offsets, ExtensionLimit);
		break;

	default:
		break;
	}

	ApplySelectionWeights(SelectionMode, SelectionParams.SelectionFalloff);
}

void FSkeletonPointsSelection::ExtendSelectionByNeighbours(
	const PV::Facades::FPointFacade& PointFacade,
	const PV::Facades::FBranchFacade& BranchFacade,
	const ESkeletonSelectionGrowMode GrowMode,
	const bool bRestrictToPrimaryBranch,
	const float ExtensionLimit)
{
	using namespace PV::Tools::Internal;

	const bool bGrowAscendants = ShouldGrowAscendants(GrowMode);
	const bool bGrowDescendants = ShouldGrowDescendants(GrowMode);

	int32 CurrentNeighbour = 0;
	const int32 MaxNeighbours = static_cast<int32>(ExtensionLimit);
	while (CurrentNeighbour <= MaxNeighbours)
	{
		for (int32 SelectedPointIndex = 0; SelectedPointIndex < SelectedPoints.Num(); SelectedPointIndex++)
		{
			// AddUnique below can reallocate SelectedPoints.
			const FSelectedPoint SelectedPoint = SelectedPoints[SelectedPointIndex];
			if (SelectedPoint.NeighbourIndex != CurrentNeighbour)
			{
				continue;
			}

			// The two hops that leave the branch. Skipping both is what confines the selection: every step below
			// keeps BranchIndex, so once these are off the walk can only ever run along the primary branch.
			if (!bRestrictToPrimaryBranch)
			{
				if (bGrowAscendants && SelectedPoint.BranchPointIndex == 0)
				{
					const auto [ParentBranchIndex, ParentBranchPointIndex] = GetParentPointOnParentBranch(
						PointFacade, BranchFacade, SelectedPoint.BranchIndex
					);
					if (ParentBranchIndex != INDEX_NONE && ParentBranchPointIndex != INDEX_NONE)
					{
						SelectedPoints.AddUnique({ParentBranchIndex, ParentBranchPointIndex, 0.0f, CurrentNeighbour});
					}
				}
				if (bGrowDescendants)
				{
					const TArray<TPair<int32, int32>> ChildPoints = GetChildPointsAtSegment(
						PointFacade, BranchFacade,
						SelectedPoint.BranchIndex,
						SelectedPoint.BranchPointIndex,
						BranchFacade.GetImmediateChildren(SelectedPoint.BranchIndex)
					);
					for (const auto [ChildBranchIndex, ChildBranchPointIndex] : ChildPoints)
					{
						SelectedPoints.AddUnique({ChildBranchIndex, ChildBranchPointIndex, 0.0f, CurrentNeighbour});
					}
				}
			}

			if (CurrentNeighbour < static_cast<int32>(ExtensionLimit))
			{
				const TArray<int32>& BranchPoints = BranchFacade.GetPoints(SelectedPoint.BranchIndex);
				if (bGrowAscendants && BranchPoints.IsValidIndex(SelectedPoint.BranchPointIndex - 1))
				{
					SelectedPoints.AddUnique({SelectedPoint.BranchIndex, SelectedPoint.BranchPointIndex - 1, 0.0f, CurrentNeighbour + 1});
				}
				if (bGrowDescendants && BranchPoints.IsValidIndex(SelectedPoint.BranchPointIndex + 1))
				{
					SelectedPoints.AddUnique({SelectedPoint.BranchIndex, SelectedPoint.BranchPointIndex + 1, 0.0f, CurrentNeighbour + 1});
				}
			}
		}

		++CurrentNeighbour;
	}
}

void FSkeletonPointsSelection::ExtendSelectionByTreeDistance(
	const PV::Facades::FPointFacade& PointFacade,
	const PV::Facades::FBranchFacade& BranchFacade,
	const ESkeletonSelectionGrowMode GrowMode,
	const bool bRestrictToPrimaryBranch,
	const TArray<FVector3f>& Offsets,
	const float ExtensionLimit)
{
	using namespace PV::Tools::Internal;

	const bool bGrowAscendants = ShouldGrowAscendants(GrowMode);
	const bool bGrowDescendants = ShouldGrowDescendants(GrowMode);

	int32 CurrentNeighbour = 0;
	bool bPointAdded = true;
	while (bPointAdded)
	{
		bPointAdded = false;
		for (int32 SelectedPointIndex = 0; SelectedPointIndex < SelectedPoints.Num(); SelectedPointIndex++)
		{
			// AddUnique below can reallocate SelectedPoints.
			const FSelectedPoint SelectedPoint = SelectedPoints[SelectedPointIndex];
			if (SelectedPoint.NeighbourIndex != CurrentNeighbour)
			{
				continue;
			}

			// See ExtendSelectionByNeighbours: these are the only two steps that change BranchIndex.
			if (!bRestrictToPrimaryBranch)
			{
				if (bGrowAscendants && SelectedPoint.BranchPointIndex == 0)
				{
					const auto [ParentBranchIndex, ParentBranchPointIndex] = GetParentPointOnParentBranch(
						PointFacade, BranchFacade, SelectedPoint.BranchIndex
					);
					if (ParentBranchIndex != INDEX_NONE && ParentBranchPointIndex != INDEX_NONE)
					{
						SelectedPoints.AddUnique({ParentBranchIndex, ParentBranchPointIndex, SelectedPoint.Weight, CurrentNeighbour});
					}
				}
				if (bGrowDescendants)
				{
					const TArray<TPair<int32, int32>> ChildPoints = GetChildPointsAtSegment(
						PointFacade, BranchFacade,
						SelectedPoint.BranchIndex,
						SelectedPoint.BranchPointIndex,
						BranchFacade.GetImmediateChildren(SelectedPoint.BranchIndex)
					);
					for (const auto [ChildBranchIndex, ChildBranchPointIndex] : ChildPoints)
					{
						SelectedPoints.AddUnique({ChildBranchIndex, ChildBranchPointIndex, SelectedPoint.Weight, CurrentNeighbour});
					}
				}
			}

			const TArray<int32>& BranchPoints = BranchFacade.GetPoints(SelectedPoint.BranchIndex);
			const int32 SelectedIndex = BranchPoints[SelectedPoint.BranchPointIndex];
			const int32 SelectedBudNumber = PointFacade.GetBudNumber(SelectedIndex);
			const FVector3f SelectedPointPosition = PointFacade.GetPosition(SelectedIndex) + Offsets[SelectedBudNumber];

			if (bGrowAscendants && BranchPoints.IsValidIndex(SelectedPoint.BranchPointIndex - 1))
			{
				const int32 PointIndex = BranchPoints[SelectedPoint.BranchPointIndex - 1];
				const int32 PointBudNumber = PointFacade.GetBudNumber(PointIndex);
				const FVector3f PointPosition = PointFacade.GetPosition(PointIndex) + Offsets[PointBudNumber];
				const float PointDistance = SelectedPoint.Weight + FVector3f::Distance(SelectedPointPosition, PointPosition);
				if (PointDistance < ExtensionLimit)
				{
					SelectedPoints.AddUnique({
						SelectedPoint.BranchIndex, SelectedPoint.BranchPointIndex - 1, PointDistance, CurrentNeighbour + 1
					});
					bPointAdded = true;
				}
			}
			if (bGrowDescendants && BranchPoints.IsValidIndex(SelectedPoint.BranchPointIndex + 1))
			{
				const int32 PointIndex = BranchPoints[SelectedPoint.BranchPointIndex + 1];
				const int32 PointBudNumber = PointFacade.GetBudNumber(PointIndex);
				const FVector3f PointPosition = PointFacade.GetPosition(PointIndex) + Offsets[PointBudNumber];
				const float PointDistance = SelectedPoint.Weight + FVector3f::Distance(SelectedPointPosition, PointPosition);
				if (PointDistance < ExtensionLimit)
				{
					SelectedPoints.AddUnique({
						SelectedPoint.BranchIndex, SelectedPoint.BranchPointIndex + 1, PointDistance, CurrentNeighbour + 1
					});
					bPointAdded = true;
				}
			}
		}

		++CurrentNeighbour;
	}
}

void FSkeletonPointsSelection::ExtendSelectionByEuclideanDistance(
	const PV::Facades::FPointFacade& PointFacade,
	const PV::Facades::FBranchFacade& BranchFacade,
	const bool bRestrictToPrimaryBranch,
	const TArray<FVector3f>& Offsets,
	const float ExtensionLimit)
{
	// Get the primary selected point's position
	const TArray<int32>& PrimaryBranchPoints = BranchFacade.GetPoints(PrimarySelectedPoint.BranchIndex);
	const int32 PrimaryPointIndex = PrimaryBranchPoints[PrimarySelectedPoint.BranchPointIndex];
	const int32 PrimaryBudNumber = PointFacade.GetBudNumber(PrimaryPointIndex);
	const FVector3f PrimaryPointPosition = PointFacade.GetPosition(PrimaryPointIndex) + Offsets[PrimaryBudNumber];

	// Loop through all branches and their points
	for (int32 BranchIndex = 0; BranchIndex < BranchFacade.GetElementCount(); BranchIndex++)
	{
		// Radial selection reaches branches it never walked to, so the restriction has to be a filter here.
		if (bRestrictToPrimaryBranch && BranchIndex != PrimarySelectedPoint.BranchIndex)
		{
			continue;
		}

		const TArray<int32>& BranchPoints = BranchFacade.GetPoints(BranchIndex);
		for (int32 BranchPointIndex = 0; BranchPointIndex < BranchPoints.Num(); BranchPointIndex++)
		{
			// Skip the primary selected point as it's already added
			if (BranchIndex == PrimarySelectedPoint.BranchIndex && BranchPointIndex == PrimarySelectedPoint.BranchPointIndex)
			{
				continue;
			}

			const int32 PointIndex = BranchPoints[BranchPointIndex];
			const int32 PointBudNumber = PointFacade.GetBudNumber(PointIndex);
			const FVector3f PointPosition = PointFacade.GetPosition(PointIndex) + Offsets[PointBudNumber];

			// Calculate Euclidean distance from primary selected point
			const float PointDistance = FVector3f::Distance(PrimaryPointPosition, PointPosition);

			if (PointDistance <= ExtensionLimit)
			{
				SelectedPoints.Add({BranchIndex, BranchPointIndex, PointDistance, 0});
			}
		}
	}
}

void FSkeletonPointsSelection::ApplySelectionWeights(
	const ESkeletonSelectionMode SelectionMode,
	const EPointSelectionSmoothnessMethod SmoothnessMethod
)
{
	// Normalized against what the skeleton actually yielded, not the requested limit: the walk
	// usually runs out of points first, and normalizing against the limit then flattens the falloff.
	switch (SelectionMode)
	{
	case ESkeletonSelectionMode::SelectByNeighbours:
		{
			int32 FurthestNeighbourIndex = 0;
			for (const FSelectedPoint& SelectedPoint : SelectedPoints)
			{
				FurthestNeighbourIndex = FMath::Max(FurthestNeighbourIndex, SelectedPoint.NeighbourIndex);
			}

			const float MaxNeighbours = FurthestNeighbourIndex + 1;
			for (FSelectedPoint& SelectedPoint : SelectedPoints)
			{
				// Rotation needs full strength at the band edge, so it cannot share Weight's floor
				const float NormalizedDistance = FurthestNeighbourIndex > 0
					? SelectedPoint.NeighbourIndex / static_cast<float>(FurthestNeighbourIndex)
					: 0.0f;

				SelectedPoint.RotationStrength = GetWeightBySelectedSmoothness(NormalizedDistance, SmoothnessMethod);
				SelectedPoint.Weight = GetWeightBySelectedSmoothness(
					(MaxNeighbours - SelectedPoint.NeighbourIndex) / MaxNeighbours,
					SmoothnessMethod
				);
			}
		}
		break;

	case ESkeletonSelectionMode::SelectByTreeDistance:
	case ESkeletonSelectionMode::SelectByEuclideanDistance:
		{
			float FurthestDistance = 0.0f;
			for (const FSelectedPoint& SelectedPoint : SelectedPoints)
			{
				FurthestDistance = FMath::Max(FurthestDistance, SelectedPoint.Weight);
			}

			for (FSelectedPoint& SelectedPoint : SelectedPoints)
			{
				// Weight still holds the accumulated distance here
				const float NormalizedDistance = FurthestDistance != 0.0f ? SelectedPoint.Weight / FurthestDistance : 0.0f;

				SelectedPoint.RotationStrength = GetWeightBySelectedSmoothness(NormalizedDistance, SmoothnessMethod);
				SelectedPoint.Weight = GetWeightBySelectedSmoothness(1.0f - NormalizedDistance, SmoothnessMethod);
			}
		}
		break;

	default:
		break;
	}
}

void FSkeletonPointsSelection::ClearSelection()
{
	SelectedPoints.Empty();
	PrimarySelectedPoint = FSelectedPoint();
}

bool FSkeletonPointsSelection::HasSelection() const
{
	return PrimarySelectedPoint.BranchIndex != INDEX_NONE && PrimarySelectedPoint.BranchPointIndex != INDEX_NONE;
}

float FSkeletonPointsSelection::GetWeightBySelectedSmoothness(const float Weight, const EPointSelectionSmoothnessMethod SmoothnessMethod) const
{
	switch (SmoothnessMethod)
	{
	case EPointSelectionSmoothnessMethod::Linear:
		return Weight;

	case EPointSelectionSmoothnessMethod::Smooth:
		return Weight * Weight * (3.0f - 2.0f * Weight);

	case EPointSelectionSmoothnessMethod::Sphere:
		return FMath::Sqrt(1 - FMath::Square(Weight - 1));

	case EPointSelectionSmoothnessMethod::Root:
		return FMath::Sqrt(Weight);

	case EPointSelectionSmoothnessMethod::Sharp:
		return FMath::Square(Weight);

	case EPointSelectionSmoothnessMethod::Sine:
		return FMath::Sin(Weight * UE_HALF_PI);

	case EPointSelectionSmoothnessMethod::Constant:
		return 1.0f;

	default:
		return Weight;
	}
}

uint32 GetTypeHash(const FSkeletonPointsSelection::FSelectedPoint& InPoint)
{
	return static_cast<uint32>(InPoint.BranchIndex ^ InPoint.BranchPointIndex);
}
