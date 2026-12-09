// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Implementations/PVBoneTreeBuilder.h"

#include "Polyline3.h"
#include "ProceduralVegetationModule.h"
#include "SegmentTypes.h"

#include "Facades/PVBoneFacade.h"

#include "Helpers/PVAttributesHelper.h"

#include "ProfilingDebugging/CpuProfilerTrace.h"

namespace PV::BoneTreeBuilder::Internal
{
	constexpr int32 NoNodeEmitted = INDEX_NONE - 1;
}

FPVBoneTreeBuilder::FPVBoneTreeBuilder(const FManagedArrayCollection& InSkeleton)
	: PointPosition(PV::FPointPositionAttribute::FindAttribute(InSkeleton))
	, PointLengthFromRoot(PV::FPointLengthFromRootAttribute::FindAttribute(InSkeleton))
	, PointNjordPixelIndex(PV::FPointNjordPixelIndexAttribute::FindAttribute(InSkeleton))
	, BranchPoints(PV::FBranchPointsAttribute::FindAttribute(InSkeleton))
	, BranchParentNumber(PV::FBranchParentNumberAttribute::FindAttribute(InSkeleton))
	, BranchChildren(PV::FBranchChildrenAttribute::FindAttribute(InSkeleton))
{
	const PV::FBranchNumberAttributeConstView BranchNumber = PV::FBranchNumberAttribute::FindAttribute(InSkeleton);

	if (!PV::ValidateAttributeCollection(
		PointPosition,
		PointLengthFromRoot,
		PointNjordPixelIndex,
		BranchPoints,
		BranchParentNumber,
		BranchChildren,
		BranchNumber))
	{
		UE_LOGF(LogProceduralVegetation, Error,
			"Cannot create bones, the skeleton is missing the point or branch attributes the bone tree is built from.");
		return;
	}

	BranchNumberToIndex.Init(BranchNumber);
	bIsValid = true;
}

bool FPVBoneTreeBuilder::Build(const float InReductionStrength, const float InMaxBoneArcLength, TArray<PV::Facades::FBoneNode>& OutBones)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPVBoneTreeBuilder::Build);

	OutBones.Reset();

	if (!bIsValid)
	{
		return false;
	}

	Nodes.Reset();
	NumPlants = 0;

	BuildNodes();
	if (Nodes.IsEmpty())
	{
		UE_LOGF(LogProceduralVegetation, Error, "Cannot create bones, the skeleton carries no canonical point to place one on.");
		return false;
	}

	EnsureEveryBranchIsRepresented();
	ClassifyNodes();
	DecimateRuns(InReductionStrength, InMaxBoneArcLength);
	EmitBones(OutBones);

	return !OutBones.IsEmpty();
}

void FPVBoneTreeBuilder::BuildNodes()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPVBoneTreeBuilder::BuildNodes);

	using namespace PV::PlantTraversalHelper;

	Nodes.Reserve(PointPosition.Num());
	NodeCountPerBranch.Init(0, BranchPoints.Num());

	for (const int32 TrunkIndex : GetTrunkIndices(BranchParentNumber))
	{
		int32 PlantRootNodeIndex = INDEX_NONE;

		RecursiveWalkBranchPoints<int32>(
			BranchChildren,
			BranchParentNumber,
			BranchNumberToIndex,
			BranchPoints,
			TrunkIndex,
			PV::BoneTreeBuilder::Internal::NoNodeEmitted,
			[this, &PlantRootNodeIndex](const FRecursiveWalkBranchPointsParams& Params, int32& ParentNodeIndex) -> EForEachResult
			{
				if (!PV::AttributesHelper::IsOriginalSkeletonPoint(PointNjordPixelIndex[Params.PointIndex]))
				{
					return EForEachResult::Continue;
				}

				const int32 NodeIndex = Nodes.Num();

				FNode& Node = Nodes.AddDefaulted_GetRef();
				Node.PointIndex = Params.PointIndex;
				Node.BranchIndex = Params.BranchIndex;
				Node.bHasChildBranch = !Params.ChildBranchIndices.IsEmpty();

				Node.ParentNodeIndex = ParentNodeIndex == PV::BoneTreeBuilder::Internal::NoNodeEmitted
					? PlantRootNodeIndex
					: ParentNodeIndex;

				if (Node.ParentNodeIndex == INDEX_NONE)
				{
					PlantRootNodeIndex = NodeIndex;
					++NumPlants;
				}
				else
				{
					FNode& ParentNode = Nodes[Node.ParentNodeIndex];
					ParentNode.FirstChildNodeIndex = ParentNode.ChildCount == 0 ? NodeIndex : ParentNode.FirstChildNodeIndex;
					++ParentNode.ChildCount;
				}

				++NodeCountPerBranch[Params.BranchIndex];
				ParentNodeIndex = NodeIndex;

				return EForEachResult::Continue;
			});
	}
}

bool FPVBoneTreeBuilder::OwnsACanonicalPoint(const int32 InBranchIndex) const
{
	using namespace PV::PlantTraversalHelper;

	const TArray<int32>& Points = BranchPoints[InBranchIndex];
	if (Points.IsEmpty())
	{
		return false;
	}

	const int32 ParentBranchIndex = GetBranchParentIndex(BranchParentNumber, BranchNumberToIndex, InBranchIndex);
	const bool bOwnsFirstPoint = !BranchPoints.IsValidIndex(ParentBranchIndex) || !BranchPoints[ParentBranchIndex].Contains(Points[0]);

	for (int32 BranchPointIndex = bOwnsFirstPoint ? 0 : 1; BranchPointIndex < Points.Num(); ++BranchPointIndex)
	{
		if (PV::AttributesHelper::IsOriginalSkeletonPoint(PointNjordPixelIndex[Points[BranchPointIndex]]))
		{
			return true;
		}
	}

	return false;
}

void FPVBoneTreeBuilder::EnsureEveryBranchIsRepresented() const
{
	for (int32 BranchIndex = 0; BranchIndex < NodeCountPerBranch.Num(); ++BranchIndex)
	{
		if (NodeCountPerBranch[BranchIndex] > 0 || !OwnsACanonicalPoint(BranchIndex))
		{
			continue;
		}

		ensureMsgf(false,
			TEXT("Branch %i owns canonical skeleton points but the plant walk never reached it, so it receives no bone ")
			TEXT("and every vertex of it welds to the root unskinned."),
			BranchIndex);
	}
}

void FPVBoneTreeBuilder::ClassifyNodes()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPVBoneTreeBuilder::ClassifyNodes);

	for (FNode& Node : Nodes)
	{
		Node.bPinned = Node.ParentNodeIndex == INDEX_NONE || Node.ChildCount != 1 || Node.bHasChildBranch;
		Node.bKept = Node.bPinned;
	}
}

void FPVBoneTreeBuilder::CollectRuns()
{
	RunNodeIndices.Reset(Nodes.Num());
	RunStarts.Reset(Nodes.Num() / 2 + 2);
	RunStarts.Add(0);

	for (int32 NodeIndex = 0; NodeIndex < Nodes.Num(); ++NodeIndex)
	{
		if (Nodes[NodeIndex].bPinned || !Nodes[Nodes[NodeIndex].ParentNodeIndex].bPinned)
		{
			continue;
		}

		RunNodeIndices.Add(Nodes[NodeIndex].ParentNodeIndex);
		for (int32 RunNodeIndex = NodeIndex; RunNodeIndex != INDEX_NONE; RunNodeIndex = Nodes[RunNodeIndex].FirstChildNodeIndex)
		{
			RunNodeIndices.Add(RunNodeIndex);
			if (Nodes[RunNodeIndex].bPinned)
			{
				break;
			}
		}

		RunStarts.Add(RunNodeIndices.Num());
	}
}

double FPVBoneTreeBuilder::ComputeRunDeviationTolerance(const float InReductionStrength) const
{
	if (InReductionStrength <= 0.0f)
	{
		return 0.0;
	}

	double MaxDeviationSquared = 0.0;
	for (int32 RunIndex = 0; RunIndex + 1 < RunStarts.Num(); ++RunIndex)
	{
		const TConstArrayView<int32> Run = GetRun(RunIndex);
		if (Run.Num() < 3)
		{
			continue;
		}

		const FVector RunStart(PointPosition[Nodes[Run[0]].PointIndex]);
		const FVector RunEnd(PointPosition[Nodes[Run.Last()].PointIndex]);
		const UE::Geometry::FSegment3d RunChord(RunStart, RunEnd);

		for (int32 InteriorIndex = 1; InteriorIndex < Run.Num() - 1; ++InteriorIndex)
		{
			MaxDeviationSquared = FMath::Max(
				MaxDeviationSquared,
				RunChord.DistanceSquared(FVector(PointPosition[Nodes[Run[InteriorIndex]].PointIndex])));
		}
	}

	return FMath::IsNearlyZero(MaxDeviationSquared)
		? UE_KINDA_SMALL_NUMBER
		: InReductionStrength * FMath::Sqrt(MaxDeviationSquared);
}

void FPVBoneTreeBuilder::DecimateRuns(const float InReductionStrength, const float InMaxBoneArcLength)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPVBoneTreeBuilder::DecimateRuns);

	CollectRuns();

	const float ReductionStrength = FMath::Clamp(InReductionStrength, 0.0f, 1.0f);

	const bool bKeepPinnedOnly = ReductionStrength >= 1.0f;
	const double DeviationTolerance = bKeepPinnedOnly ? 0.0 : ComputeRunDeviationTolerance(ReductionStrength);

	UE::Geometry::FPolyline3d Polyline;
	TArray<int32> Survivors;
	TArray<TPair<int32, int32>> Spans;

	for (int32 RunIndex = 0; RunIndex + 1 < RunStarts.Num(); ++RunIndex)
	{
		const TConstArrayView<int32> Run = GetRun(RunIndex);

		if (bKeepPinnedOnly)
		{
			Survivors = {0, Run.Num() - 1};
		}
		else
		{
			Polyline.Clear(Run.Num());
			for (const int32 RunNodeIndex : Run)
			{
				Polyline.AppendVertex(FVector(PointPosition[Nodes[RunNodeIndex].PointIndex]));
			}

			Polyline.Simplify(0.0, DeviationTolerance, Survivors);
			for (const int32 SurvivorIndex : Survivors)
			{
				Nodes[Run[SurvivorIndex]].bKept = true;
			}
		}

		CapRunArcLength(Run, Survivors, InMaxBoneArcLength, Spans);
	}
}

void FPVBoneTreeBuilder::CapRunArcLength(
	const TConstArrayView<int32> InRun,
	const TConstArrayView<int32> InSurvivors,
	const float InMaxBoneArcLength,
	TArray<TPair<int32, int32>>& InOutSpans
)
{
	if (InMaxBoneArcLength <= 0.0f || InSurvivors.Num() < 2)
	{
		return;
	}

	InOutSpans.Reset(InSurvivors.Num() - 1);
	for (int32 SurvivorIndex = 1; SurvivorIndex < InSurvivors.Num(); ++SurvivorIndex)
	{
		InOutSpans.Emplace(InSurvivors[SurvivorIndex - 1], InSurvivors[SurvivorIndex]);
	}

	while (!InOutSpans.IsEmpty())
	{
		const TPair<int32, int32> Span = InOutSpans.Pop(EAllowShrinking::No);
		if (Span.Value <= Span.Key + 1)
		{
			continue;
		}

		const float SpanStart = PointLengthFromRoot[Nodes[InRun[Span.Key]].PointIndex];
		const float SpanEnd = PointLengthFromRoot[Nodes[InRun[Span.Value]].PointIndex];
		if (SpanEnd - SpanStart <= InMaxBoneArcLength)
		{
			continue;
		}

		const float SpanMiddle = 0.5f * (SpanStart + SpanEnd);
		int32 NearestRunIndex = Span.Key + 1;
		float NearestDistance = TNumericLimits<float>::Max();
		for (int32 RunIndex = Span.Key + 1; RunIndex < Span.Value; ++RunIndex)
		{
			const float Distance = FMath::Abs(PointLengthFromRoot[Nodes[InRun[RunIndex]].PointIndex] - SpanMiddle);
			if (Distance < NearestDistance)
			{
				NearestDistance = Distance;
				NearestRunIndex = RunIndex;
			}
		}

		Nodes[InRun[NearestRunIndex]].bKept = true;
		InOutSpans.Emplace(Span.Key, NearestRunIndex);
		InOutSpans.Emplace(NearestRunIndex, Span.Value);
	}
}

void FPVBoneTreeBuilder::EmitBones(TArray<PV::Facades::FBoneNode>& OutBones) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPVBoneTreeBuilder::EmitBones);

	const bool bNeedsSyntheticRoot = NumPlants > 1;

	int32 NumBones = bNeedsSyntheticRoot ? 1 : 0;
	for (const FNode& Node : Nodes)
	{
		NumBones += Node.bKept ? 1 : 0;
	}

	OutBones.Reset(NumBones);

	if (bNeedsSyntheticRoot)
	{
		PV::Facades::FBoneNode& RootBone = OutBones.AddDefaulted_GetRef();
		RootBone.BoneIndex = 0;
		RootBone.NjordPixelID = 1.0f;
	}

	TArray<int32> NodeToBoneIndex;
	NodeToBoneIndex.SetNumUninitialized(Nodes.Num());

	for (int32 NodeIndex = 0; NodeIndex < Nodes.Num(); ++NodeIndex)
	{
		const FNode& Node = Nodes[NodeIndex];

		const int32 ParentBoneIndex = Node.ParentNodeIndex == INDEX_NONE
			? (bNeedsSyntheticRoot ? 0 : INDEX_NONE)
			: NodeToBoneIndex[Node.ParentNodeIndex];

		if (!Node.bKept)
		{
			NodeToBoneIndex[NodeIndex] = ParentBoneIndex;
			continue;
		}

		const FVector AbsolutePosition(PointPosition[Node.PointIndex]);
		const FVector ParentPosition = OutBones.IsValidIndex(ParentBoneIndex)
			? OutBones[ParentBoneIndex].AbsolutePosition
			: FVector::ZeroVector;

		NodeToBoneIndex[NodeIndex] = OutBones.Num();

		PV::Facades::FBoneNode& Bone = OutBones.AddDefaulted_GetRef();
		Bone.BoneIndex = NodeToBoneIndex[NodeIndex];
		Bone.ParentBoneIndex = ParentBoneIndex;
		Bone.PointIndex = Node.PointIndex;
		Bone.BranchIndex = Node.BranchIndex;
		Bone.NjordPixelID = PointNjordPixelIndex[Node.PointIndex];
		Bone.AbsolutePosition = AbsolutePosition;
		Bone.BoneTransform = FTransform(AbsolutePosition - ParentPosition);
	}
}
