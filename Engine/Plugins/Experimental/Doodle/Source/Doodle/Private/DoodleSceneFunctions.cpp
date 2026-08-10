// Copyright Epic Games, Inc. All Rights Reserved.

#include "DoodleSceneFunctions.h"
#include "DoodleScene.h"
#include "Misc/EnumerateRange.h"
#include "Misc/Zip.h"
#include "Primitives/DoodleSceneTransform.h"
#include "Templates/Function.h"

namespace UE::Doodle
{
namespace Private
{
namespace
{

template<typename InContainerType, typename InRangeType>
bool RemovePrimitives(TArray<int32>& OutIndices, InContainerType& InContainer, InRangeType&& InPrimitiveIds)
{
	OutIndices.Reset();

	for (TConstEnumerateRef<FGuid> PrimitiveId : EnumerateRange(InContainer.GetDescs().GetPrimitiveIds()))
	{
		if (InPrimitiveIds.Contains(*PrimitiveId))
		{
			OutIndices.Add(PrimitiveId.GetIndex());
		}
	}

	if (!OutIndices.IsEmpty())
	{
		InContainer.Remove(OutIndices);
		return true;
	}
	return false;
}

template<typename InContainerType, typename InRangeType>
bool OffsetPrimitives(InContainerType& InOutContainer, InRangeType&& InPrimitiveIds, FVector2f InOffset)
{
	const TArrayView<FVector2f> Offsets = InOutContainer.GetOffsetsMutable();
	const TConstArrayView<FGuid> PrimitiveIds = InOutContainer.GetPrimitiveIds();

	if (!ensure(Offsets.Num() == PrimitiveIds.Num()))
	{
		return false;
	}

	bool bOffset = false;

	for (const auto& [PrimitiveId, Offset] : UE::Zip(AsConst(PrimitiveIds), Offsets))
	{
		if (InPrimitiveIds.Contains(PrimitiveId))
		{
			Offset += InOffset;
			bOffset = true;
		}
	}

	return bOffset;
}

} // Anonymous namespace
} // Private

int32 GetPrimitiveCount(const FDoodleScene& InScene)
{
	return InScene.Lines.Num()
		+ InScene.FreeLines.Num()
		+ InScene.Lassos.Num()
		+ InScene.Ellipses.Num()
		+ InScene.Rectangles.Num()
		+ InScene.Triangles.Num()
		+ InScene.Arrows.Num();
}

bool AppendPrimitives(FDoodleScene& InOutTargetScene, FDoodleScene&& InOtherScene)
{
	if (&InOutTargetScene == &InOtherScene || GetPrimitiveCount(InOtherScene) == 0)
	{
		return false;
	}

	InOutTargetScene.Lines.Append(MoveTemp(InOtherScene.Lines));
	InOutTargetScene.FreeLines.Append(MoveTemp(InOtherScene.FreeLines));
	InOutTargetScene.Lassos.Append(MoveTemp(InOtherScene.Lassos));
	InOutTargetScene.Ellipses.Append(MoveTemp(InOtherScene.Ellipses));
	InOutTargetScene.Rectangles.Append(MoveTemp(InOtherScene.Rectangles));
	InOutTargetScene.Triangles.Append(MoveTemp(InOtherScene.Triangles));
	InOutTargetScene.Arrows.Append(MoveTemp(InOtherScene.Arrows));

	ResetPrimitives(InOtherScene);
	InOtherScene.MarkDirty();

	InOutTargetScene.MarkDirty();
	return true;
}

bool RemovePrimitives(FDoodleScene& InOutTargetScene, const TSet<FGuid>& InPrimitiveIds)
{
	if (InPrimitiveIds.IsEmpty())
	{
		return false;
	}

	TArray<int32> Indices;
	Indices.Reserve(InPrimitiveIds.Num());

	bool bRemoved = false;

	bRemoved |= Private::RemovePrimitives(Indices, InOutTargetScene.Lines     , InPrimitiveIds);
	bRemoved |= Private::RemovePrimitives(Indices, InOutTargetScene.FreeLines , InPrimitiveIds);
	bRemoved |= Private::RemovePrimitives(Indices, InOutTargetScene.Lassos    , InPrimitiveIds);
	bRemoved |= Private::RemovePrimitives(Indices, InOutTargetScene.Ellipses  , InPrimitiveIds);
	bRemoved |= Private::RemovePrimitives(Indices, InOutTargetScene.Rectangles, InPrimitiveIds);
	bRemoved |= Private::RemovePrimitives(Indices, InOutTargetScene.Triangles , InPrimitiveIds);
	bRemoved |= Private::RemovePrimitives(Indices, InOutTargetScene.Arrows    , InPrimitiveIds);

	if (bRemoved)
	{
		InOutTargetScene.MarkDirty();
	}
	return bRemoved;
}

bool OffsetPrimitives(FDoodleScene& InOutTargetScene, const TSet<FGuid>& InPrimitiveIds, FVector2f InOffset)
{
	if (InPrimitiveIds.IsEmpty() || InOffset.IsZero())
	{
		return false;
	}

	bool bOffset = false;

	bOffset |= Private::OffsetPrimitives(InOutTargetScene.Lines     , InPrimitiveIds, InOffset);
	bOffset |= Private::OffsetPrimitives(InOutTargetScene.FreeLines , InPrimitiveIds, InOffset);
	bOffset |= Private::OffsetPrimitives(InOutTargetScene.Lassos    , InPrimitiveIds, InOffset);
	bOffset |= Private::OffsetPrimitives(InOutTargetScene.Ellipses  , InPrimitiveIds, InOffset);
	bOffset |= Private::OffsetPrimitives(InOutTargetScene.Rectangles, InPrimitiveIds, InOffset);
	bOffset |= Private::OffsetPrimitives(InOutTargetScene.Triangles , InPrimitiveIds, InOffset);
	bOffset |= Private::OffsetPrimitives(InOutTargetScene.Arrows    , InPrimitiveIds, InOffset);

	if (bOffset)
	{
		InOutTargetScene.MarkDirty();
	}
	return bOffset;
}

void ResetPrimitives(FDoodleScene& InOutScene)
{
	// Nothing to reset
	if (GetPrimitiveCount(InOutScene) == 0)
	{
		return;
	}

	FDoodleViewBox ViewBoxCopy = InOutScene.ViewBox;

	InOutScene = FDoodleScene();
	InOutScene.ViewBox = MoveTemp(ViewBoxCopy);

	InOutScene.MarkDirty();
}

void ForEachPrimitiveDescs(const FDoodleScene& InScene, TFunctionRef<void(const FDoodlePrimitiveDescs&)> InFunc)
{
	InFunc(InScene.Lines.GetDescs());
	InFunc(InScene.FreeLines.GetDescs());
	InFunc(InScene.Lassos.GetDescs());
	InFunc(InScene.Ellipses.GetDescs());
	InFunc(InScene.Rectangles.GetDescs());
	InFunc(InScene.Triangles.GetDescs());
	InFunc(InScene.Arrows.GetDescs());
}

void ForEachBrushStyles(const FDoodleScene& InScene, TFunctionRef<void(const FDoodleBrushStyles&)> InFunc)
{
	InFunc(InScene.Lines.GetBrushStyles());
	InFunc(InScene.FreeLines.GetBrushStyles());
	InFunc(InScene.Lassos.GetBrushStyles());
	InFunc(InScene.Ellipses.GetBrushStyles());
	InFunc(InScene.Rectangles.GetBrushStyles());
	InFunc(InScene.Triangles.GetBrushStyles());
	InFunc(InScene.Arrows.GetBrushStyles());
}

void ForEachBrushStyles(FDoodleScene& OutTarget, const FDoodleScene& InSource, TFunctionRef<void(FDoodleBrushStyles&, const FDoodleBrushStyles&)> InFunc)
{
	if (OutTarget.GetChangeId() != InSource.GetChangeId() || !ensure(GetPrimitiveCount(OutTarget) == GetPrimitiveCount(InSource)))
	{
		return;
	}

	InFunc(OutTarget.Lines.GetBrushStylesMutable(), InSource.Lines.GetBrushStyles());
	InFunc(OutTarget.FreeLines.GetBrushStylesMutable(), InSource.FreeLines.GetBrushStyles());
	InFunc(OutTarget.Lassos.GetBrushStylesMutable(), InSource.Lassos.GetBrushStyles());
	InFunc(OutTarget.Ellipses.GetBrushStylesMutable(), InSource.Ellipses.GetBrushStyles());
	InFunc(OutTarget.Rectangles.GetBrushStylesMutable(), InSource.Rectangles.GetBrushStyles());
	InFunc(OutTarget.Triangles.GetBrushStylesMutable(), InSource.Triangles.GetBrushStyles());
	InFunc(OutTarget.Arrows.GetBrushStylesMutable(), InSource.Arrows.GetBrushStyles());
}

void ForEachSceneTransforms(const FDoodleScene& InScene, TFunctionRef<void(const FDoodleSceneTransforms&)> InFunc)
{
	InFunc(InScene.Lines.GetSceneTransforms());
	InFunc(InScene.FreeLines.GetSceneTransforms());
	InFunc(InScene.Lassos.GetSceneTransforms());
	InFunc(InScene.Ellipses.GetSceneTransforms());
	InFunc(InScene.Rectangles.GetSceneTransforms());
	InFunc(InScene.Triangles.GetSceneTransforms());
	InFunc(InScene.Arrows.GetSceneTransforms());
}

void ForEachSceneTransforms(FDoodleScene& OutTarget, const FDoodleScene& InSource, TFunctionRef<void(FDoodleSceneTransforms&, const FDoodleSceneTransforms&)> InFunc)
{
	if (OutTarget.GetChangeId() != InSource.GetChangeId() || !ensure(GetPrimitiveCount(OutTarget) == GetPrimitiveCount(InSource)))
	{
		return;
	}

	InFunc(OutTarget.Lines.GetSceneTransformsMutable(), InSource.Lines.GetSceneTransforms());
	InFunc(OutTarget.FreeLines.GetSceneTransformsMutable(), InSource.FreeLines.GetSceneTransforms());
	InFunc(OutTarget.Lassos.GetSceneTransformsMutable(), InSource.Lassos.GetSceneTransforms());
	InFunc(OutTarget.Ellipses.GetSceneTransformsMutable(), InSource.Ellipses.GetSceneTransforms());
	InFunc(OutTarget.Rectangles.GetSceneTransformsMutable(), InSource.Rectangles.GetSceneTransforms());
	InFunc(OutTarget.Triangles.GetSceneTransformsMutable(), InSource.Triangles.GetSceneTransforms());
	InFunc(OutTarget.Arrows.GetSceneTransformsMutable(), InSource.Arrows.GetSceneTransforms());
}

void TransformScenePoints(FDoodleScene& OutTarget, const FDoodleScene& InSource, TFunctionRef<void(FVector2f&, FVector2f)> InTransform)
{
	if (OutTarget.GetChangeId() != InSource.GetChangeId() || !ensure(GetPrimitiveCount(OutTarget) == GetPrimitiveCount(InSource)))
	{
		return;
	}

	auto TransformPoints = [&InTransform](TArrayView<FVector2f> OutTargetPoints, TConstArrayView<FVector2f> InSourcePoints)
		{
			if (ensure(OutTargetPoints.Num() == InSourcePoints.Num()))
			{
				for (const auto& [TargetPoint, SourcePoint] : UE::Zip(OutTargetPoints, InSourcePoints))
				{
					InTransform(TargetPoint, SourcePoint);
				}
			}
		};

	// Lines
	TransformPoints(OutTarget.Lines.GetStartsMutable(), InSource.Lines.GetStarts());
	TransformPoints(OutTarget.Lines.GetEndsMutable(), InSource.Lines.GetEnds());

	// Free Lines
	TransformPoints(OutTarget.FreeLines.GetAllPointsMutable(), InSource.FreeLines.GetAllPoints());

	// Lassos
	TransformPoints(OutTarget.Lassos.GetAllPointsMutable(), InSource.Lassos.GetAllPoints());

	// Ellipses
	TransformPoints(OutTarget.Ellipses.GetCentersMutable(), InSource.Ellipses.GetCenters());

	// Rectangles
	TransformPoints(OutTarget.Rectangles.GetPointsMutable(), InSource.Rectangles.GetPoints());

	// Triangles
	TransformPoints(OutTarget.Triangles.GetAllPointsMutable(), InSource.Triangles.GetAllPoints());

	// Arrows
	TransformPoints(OutTarget.Arrows.GetStartsMutable(), InSource.Arrows.GetStarts());
	TransformPoints(OutTarget.Arrows.GetEndsMutable(), InSource.Arrows.GetEnds());
}

void TransformSceneVectors(FDoodleScene& OutTarget, const FDoodleScene& InSource, TFunctionRef<void(FVector2f&, FVector2f)> InTransform)
{
	if (OutTarget.GetChangeId() != InSource.GetChangeId() || !ensure(GetPrimitiveCount(OutTarget) == GetPrimitiveCount(InSource)))
	{
		return;
	}

	auto TransformVectors = [&InTransform](TArrayView<FVector2f> OutTargetVectors, TConstArrayView<FVector2f> InSourceVectors)
		{
			if (ensure(OutTargetVectors.Num() == InSourceVectors.Num()))
			{
				for (const auto& [TargetVector, SourceVector] : UE::Zip(OutTargetVectors, InSourceVectors))
				{
					InTransform(TargetVector, SourceVector);
				}
			}
		};

	// Only Ellipses and Rectangles have vector properties
	TransformVectors(OutTarget.Ellipses.GetRadiiMutable(), InSource.Ellipses.GetRadii());
	TransformVectors(OutTarget.Rectangles.GetSizesMutable(), InSource.Rectangles.GetSizes());
}

} // UE::Doodle
