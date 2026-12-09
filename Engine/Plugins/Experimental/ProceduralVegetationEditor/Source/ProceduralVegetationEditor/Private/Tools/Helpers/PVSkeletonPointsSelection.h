// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

#include "Nodes/PVManualEditSettings.h"

struct FManagedArrayCollection;

namespace PV::Facades
{
	class FPointFacade;
	class FBranchFacade;
}


// Selection state for the skeleton edit tool: a primary "anchor" point plus an extended set
// reachable from the anchor via one of three modes (neighbour count, tree distance, or
// Euclidean distance). Owned exclusively by UPVManualEditTool.
struct FSkeletonPointsSelection
{
	struct FSelectedPoint
	{
		int32 BranchIndex = INDEX_NONE;
		int32 BranchPointIndex = INDEX_NONE;
		float Weight = 0.0f;

		int32 NeighbourIndex = INDEX_NONE;

		/**
		 * The falloff ramped the other way: 0 at the anchor, 1 at the furthest selected point. Rotation pivots on the
		 * anchor, so its influence has to grow with distance instead of decaying like Weight.
		 */
		float RotationStrength = 0.0f;

		bool operator==(const FSelectedPoint& Other) const
		{
			return BranchIndex == Other.BranchIndex && BranchPointIndex == Other.BranchPointIndex;
		}
	};
	
	/**
	 * @param InCollection The skeleton every selection index refers to. Must be valid, and is held shared because
	 *                     the selection outlives the graph run that produced it.
	 */
	explicit FSkeletonPointsSelection(const TSharedPtr<const FManagedArrayCollection>& InCollection);

	void SelectPoint(int32 InBranchIndex, int32 InBranchPointIndex);

	// Offsets are the tool's per-bud manual translations, so distance-based modes measure the skeleton
	// as the user currently sees it.
	void ExtendSelection(const FPVSkeletonSelectionParams& SelectionParams, const TArray<FVector3f>& Offsets);

	void ClearSelection();

	bool HasSelection() const;

	int32 GetSelectedBranchIndex() const { return PrimarySelectedPoint.BranchIndex; }
	int32 GetSelectedBranchPointIndex() const { return PrimarySelectedPoint.BranchPointIndex; }

	const FSelectedPoint& GetPrimarySelected() const { return PrimarySelectedPoint; }
	bool HasPrimarySelected() const { return PrimarySelectedPoint.BranchIndex != INDEX_NONE; }

	const TArray<FSelectedPoint>& GetSelectedPoints() const { return SelectedPoints; }
	int32 NumSelectedPoints() const { return SelectedPoints.Num(); }

private:
	void ApplySelectionWeights(ESkeletonSelectionMode SelectionMode, EPointSelectionSmoothnessMethod SmoothnessMethod);

	// Mode-specific extension helpers, dispatched from ExtendSelection.
	void ExtendSelectionByNeighbours(
		const PV::Facades::FPointFacade& PointFacade,
		const PV::Facades::FBranchFacade& BranchFacade,
		ESkeletonSelectionGrowMode GrowMode,
		bool bRestrictToPrimaryBranch,
		float ExtensionLimit);

	void ExtendSelectionByTreeDistance(
		const PV::Facades::FPointFacade& PointFacade,
		const PV::Facades::FBranchFacade& BranchFacade,
		ESkeletonSelectionGrowMode GrowMode,
		bool bRestrictToPrimaryBranch,
		const TArray<FVector3f>& Offsets,
		float ExtensionLimit);

	void ExtendSelectionByEuclideanDistance(
		const PV::Facades::FPointFacade& PointFacade,
		const PV::Facades::FBranchFacade& BranchFacade,
		bool bRestrictToPrimaryBranch,
		const TArray<FVector3f>& Offsets,
		float ExtensionLimit);

	float GetWeightBySelectedSmoothness(
		float Weight,
		EPointSelectionSmoothnessMethod SmoothnessMethod = EPointSelectionSmoothnessMethod::Linear
	) const;

	const TSharedPtr<const FManagedArrayCollection> Collection;

	FSelectedPoint PrimarySelectedPoint;
	TArray<FSelectedPoint> SelectedPoints;
};

uint32 GetTypeHash(const FSkeletonPointsSelection::FSelectedPoint& InPoint);
