// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

#include "Containers/Array.h"
#include "Containers/ArrayView.h"

#include "Helpers/PVPlantTraversalHelper.h"

#include "Templates/Tuple.h"

#include "Utils/PVAttributes.h"

struct FManagedArrayCollection;

namespace PV::Facades
{
	struct FBoneNode;
}

/**
 * Builds a plant's bone hierarchy from its skeleton topology. Roots, junctions and branch tips are always
 * kept, and the runs between them are reduced with Ramer-Douglas-Peucker under a maximum arc length.
 */
class FPVBoneTreeBuilder final
{
public:
	explicit FPVBoneTreeBuilder(const FManagedArrayCollection& InSkeleton);

	bool IsValid() const
	{
		return bIsValid;
	}

	bool Build(float InReductionStrength, float InMaxBoneArcLength, TArray<PV::Facades::FBoneNode>& OutBones);

private:
	struct FNode
	{
		int32 PointIndex = INDEX_NONE;
		int32 BranchIndex = INDEX_NONE;
		int32 ParentNodeIndex = INDEX_NONE;
		int32 FirstChildNodeIndex = INDEX_NONE;
		int32 ChildCount = 0;
		bool bHasChildBranch = false;
		bool bPinned = false;
		bool bKept = false;
	};

	void BuildNodes();

	bool OwnsACanonicalPoint(int32 InBranchIndex) const;

	void EnsureEveryBranchIsRepresented() const;

	void ClassifyNodes();

	void CollectRuns();

	TConstArrayView<int32> GetRun(int32 InRunIndex) const
	{
		return MakeArrayView(RunNodeIndices).Slice(RunStarts[InRunIndex], RunStarts[InRunIndex + 1] - RunStarts[InRunIndex]);
	}

	double ComputeRunDeviationTolerance(float InReductionStrength) const;

	void DecimateRuns(float InReductionStrength, float InMaxBoneArcLength);

	void EmitBones(TArray<PV::Facades::FBoneNode>& OutBones) const;

	void CapRunArcLength(
		TConstArrayView<int32> InRun,
		TConstArrayView<int32> InSurvivors,
		float InMaxBoneArcLength,
		TArray<TPair<int32, int32>>& InOutSpans);

	PV::FPointPositionAttributeConstView PointPosition;
	PV::FPointLengthFromRootAttributeConstView PointLengthFromRoot;
	PV::FPointNjordPixelIndexAttributeConstView PointNjordPixelIndex;
	PV::FBranchPointsAttributeConstView BranchPoints;
	PV::FBranchParentNumberAttributeConstView BranchParentNumber;
	PV::FBranchChildrenAttributeConstView BranchChildren;

	PV::PlantTraversalHelper::FBranchNumberToIndexTable BranchNumberToIndex;

	TArray<FNode> Nodes;
	TArray<int32> NodeCountPerBranch;

	TArray<int32> RunNodeIndices;
	TArray<int32> RunStarts;

	int32 NumPlants = 0;
	bool bIsValid = false;
};
