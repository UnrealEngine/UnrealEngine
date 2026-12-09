// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DoodleSceneFunctions.h"
#include "Algo/BinarySearch.h"
#include "Algo/Sort.h"
#include "Algo/Unique.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "DoodleScene.h"
#include "DoodleUtils.h"
#include "Geometry/DoodleGeoEraser.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector.h"
#include "Misc/EnumerateRange.h"
#include "Misc/Zip.h"
#include "Polyline.h"
#include "Primitives/DoodlePrimitive.h"
#include "Primitives/DoodleSceneTransform.h"
#include "Primitives/DoodleStroke.h"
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

/** Removes the placements of the erasers on the primitives with the given ids */
template<typename InErasersType>
void RemovePlacements(TArray<int32>& OutIndices, InErasersType& InOutErasers, const TSet<FGuid>& InPrimitiveIds)
{
	OutIndices.Reset();
	OutIndices.Reserve(InOutErasers.GetPlacements().Num());

	for (TConstEnumerateRef<FGuid> PrimitiveId : EnumerateRange(InOutErasers.GetPlacements().GetPrimitiveIds()))
	{
		if (InPrimitiveIds.Contains(*PrimitiveId))
		{
			OutIndices.Add(PrimitiveId.GetIndex());
		}
	}

	if (!OutIndices.IsEmpty())
	{
		InOutErasers.Remove(OutIndices);
	}
}

/** Places the eraser at the given index on each of the given primitives */
template<typename InErasersType>
void AddPlacements(InErasersType& InOutErasers, int32 InEraserIndex, const TMap<FGuid, FVector2f>& InPrimitiveOffsets)
{
	for (const TPair<FGuid, FVector2f>& PrimitiveOffset : InPrimitiveOffsets)
	{
		InOutErasers.AddPlacement(InEraserIndex, PrimitiveOffset.Key, PrimitiveOffset.Value);
	}
}

/** Offsets the scene transforms at the given indices. Returns true if any of them changed. */
bool OffsetSceneTransforms(FDoodleSceneTransforms& InOutSceneTransforms, TConstArrayView<int32> InIndices, FVector2f InOffset)
{
	const TArrayView<FVector2f> Offsets = InOutSceneTransforms.GetOffsetsMutable();

	bool bOffset = false;

	for (int32 Index : InIndices)
	{
		if (ensure(Offsets.IsValidIndex(Index)))
		{
			Offsets[Index] += InOffset;
			bOffset = true;
		}
	}

	return bOffset;
}

/** Adds the offsets of the primitives with the given descs and scene transforms that match the given ids */
void AddPrimitiveOffsets(TMap<FGuid, FVector2f>& OutOffsets, const FDoodlePrimitiveDescs& InDescs, const FDoodleSceneTransforms& InSceneTransforms, const TSet<FGuid>& InPrimitiveIds)
{
	const TConstArrayView<FVector2f> Offsets = InSceneTransforms.GetOffsets();
	const TConstArrayView<FGuid> PrimitiveIds = InDescs.GetPrimitiveIds();

	if (!ensure(Offsets.Num() == PrimitiveIds.Num()))
	{
		return;
	}

	for (const auto& [PrimitiveId, Offset] : UE::Zip(PrimitiveIds, Offsets))
	{
		if (InPrimitiveIds.Contains(PrimitiveId))
		{
			OutOffsets.Add(PrimitiveId, Offset);
		}
	}
}

/** Finds the offsets of the scene's primitives that have the given ids */
TMap<FGuid, FVector2f> FindPrimitiveOffsets(const FDoodleScene& InScene, const TSet<FGuid>& InPrimitiveIds)
{
	TMap<FGuid, FVector2f> Offsets;
	Offsets.Reserve(InPrimitiveIds.Num());
	AddPrimitiveOffsets(Offsets, InScene.Lines.GetDescs()     , InScene.Lines.GetSceneTransforms()     , InPrimitiveIds);
	AddPrimitiveOffsets(Offsets, InScene.FreeLines.GetDescs() , InScene.FreeLines.GetSceneTransforms() , InPrimitiveIds);
	AddPrimitiveOffsets(Offsets, InScene.Lassos.GetDescs()    , InScene.Lassos.GetSceneTransforms()    , InPrimitiveIds);
	AddPrimitiveOffsets(Offsets, InScene.Ellipses.GetDescs()  , InScene.Ellipses.GetSceneTransforms()  , InPrimitiveIds);
	AddPrimitiveOffsets(Offsets, InScene.Rectangles.GetDescs(), InScene.Rectangles.GetSceneTransforms(), InPrimitiveIds);
	AddPrimitiveOffsets(Offsets, InScene.Triangles.GetDescs() , InScene.Triangles.GetSceneTransforms() , InPrimitiveIds);
	AddPrimitiveOffsets(Offsets, InScene.Arrows.GetDescs()    , InScene.Arrows.GetSceneTransforms()    , InPrimitiveIds);
	return Offsets;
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
	InOutTargetScene.Erasers.Append(MoveTemp(InOtherScene.Erasers));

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
		Private::RemovePlacements(Indices, InOutTargetScene.Erasers.Lines     , InPrimitiveIds);
		Private::RemovePlacements(Indices, InOutTargetScene.Erasers.FreeLines , InPrimitiveIds);
		Private::RemovePlacements(Indices, InOutTargetScene.Erasers.Lassos    , InPrimitiveIds);
		Private::RemovePlacements(Indices, InOutTargetScene.Erasers.Ellipses  , InPrimitiveIds);
		Private::RemovePlacements(Indices, InOutTargetScene.Erasers.Rectangles, InPrimitiveIds);
		Private::RemovePlacements(Indices, InOutTargetScene.Erasers.Triangles , InPrimitiveIds);
		InOutTargetScene.MarkDirty();
	}
	return bRemoved;
}

FScenePrimitiveIndices FScenePrimitiveIndices::Find(const FDoodleScene& InScene, const TSet<FGuid>& InPrimitiveIds)
{
	FScenePrimitiveIndices PrimitiveIndices;
	PrimitiveIndices.GeometryChangeId = InScene.GetGeometryChangeId();
	if (InPrimitiveIds.IsEmpty())
	{
		return PrimitiveIndices;
	}

	PrimitiveIndices.Indices.Reserve(FMath::Min(InPrimitiveIds.Num(), GetPrimitiveCount(InScene)));

	ForEachPrimitiveDescs(InScene,
		[&PrimitiveIndices, &InPrimitiveIds](const FDoodlePrimitiveDescs& InDescs)
		{
			PrimitiveIndices.Ranges.Add(PrimitiveIndices.Indices.Num());

			for (TConstEnumerateRef<FGuid> PrimitiveId : EnumerateRange(InDescs.GetPrimitiveIds()))
			{
				if (InPrimitiveIds.Contains(*PrimitiveId))
				{
					PrimitiveIndices.Indices.Add(PrimitiveId.GetIndex());
				}
			}
		});

	return PrimitiveIndices;
}

bool OffsetPrimitives(FDoodleScene& InOutTargetScene, const FScenePrimitiveIndices& InIndices, FVector2f InOffset)
{
	if (InOffset.IsZero())
	{
		return false;
	}

	if (InIndices.GetGeometryChangeId() != InOutTargetScene.GetGeometryChangeId())
	{
		return false;
	}

	bool bOffset = false;
	int32 ContainerIndex = 0;

	ForEachSceneTransforms(InOutTargetScene,
		[&InIndices, &bOffset, &ContainerIndex, InOffset](FDoodleSceneTransforms& InOutSceneTransforms)
		{
			const TConstArrayView<int32> Indices = GetSlicedViewSafe(InIndices.GetIndices(), InIndices.GetRanges(), ContainerIndex);
			bOffset |= Private::OffsetSceneTransforms(InOutSceneTransforms, Indices, InOffset);
			++ContainerIndex;
		});

	if (bOffset)
	{
		InOutTargetScene.MarkDirty(ESceneChangeType::Transform);
	}
	return bOffset;
}

bool ErasePrimitives(FDoodleScene& InOutTargetScene, const FGuid& InEraserId, const FErasePath& InPath, const FEraserStyle& InStyle)
{
	if (!InEraserId.IsValid() || InStyle.Size <= 0.f || InStyle.Tip.Opacity <= 0.f || InPath.Points.IsEmpty() || InPath.Runs.IsEmpty())
	{
		return false;
	}

	TSet<FGuid> PrimitiveIds;
	PrimitiveIds.Reserve(InPath.Runs.Num());
	for (const FEraseRun& Run : InPath.Runs)
	{
		PrimitiveIds.Add(Run.PrimitiveId);
	}

	const TMap<FGuid, FVector2f> Offsets = Private::FindPrimitiveOffsets(InOutTargetScene, PrimitiveIds);

	const int32 PathPointCount = InPath.Points.Num();
	TArray<const FEraseRun*> Runs;
	Runs.Reserve(InPath.Runs.Num());
	for (const FEraseRun& Run : InPath.Runs)
	{
		if (Run.FirstPoint >= 0 && Run.PointCount > 0 && Run.FirstPoint + Run.PointCount <= PathPointCount && Offsets.Contains(Run.PrimitiveId))
		{
			Runs.Add(&Run);
		}
	}

	if (Runs.IsEmpty())
	{
		return false;
	}

	// The path is cut at the first and last point of every run, so that each run starts and ends on a kept point
	TArray<int32> Cuts;
	Cuts.Reserve(Runs.Num() * 2);
	for (const FEraseRun* Run : Runs)
	{
		Cuts.Add(Run->FirstPoint);
		Cuts.Add(Run->FirstPoint + Run->PointCount - 1);
	}
	Algo::Sort(Cuts);
	Cuts.SetNum(Algo::Unique(Cuts));

	// The piece at N goes from the cut at N to the cut at N+1. Only the pieces that a run covers are kept.
	TArray<int32> RunCountChanges;
	RunCountChanges.Init(0, Cuts.Num());
	for (const FEraseRun* Run : Runs)
	{
		++RunCountChanges[Algo::LowerBound(Cuts, Run->FirstPoint)];
		--RunCountChanges[Algo::LowerBound(Cuts, Run->FirstPoint + Run->PointCount - 1)];
	}

	// A point without a scale erases with the eraser's width
	auto GetScale = [&InPath](int32 InPointIndex)
		{
			return InPath.Scales.IsValidIndex(InPointIndex) ? InPath.Scales[InPointIndex] : 1.f;
		};

	TArray<FVector2f> Points;
	Points.Reserve(PathPointCount);

	// The eraser keeps no scales when they are all one
	TArray<float> Scales;
	Scales.Reserve(PathPointCount);

	TArray<int32> CutPointIndices;
	CutPointIndices.SetNum(Cuts.Num());

	TArray<FVector3f> PiecePoints;
	TArray<int32> KeptPieceIndices;
	int32 RunCount = 0;
	bool bIsCutAdded = false;

	for (int32 CutIndex = 0; CutIndex < Cuts.Num(); ++CutIndex)
	{
		if (!bIsCutAdded)
		{
			Points.Add(InPath.Points[Cuts[CutIndex]]);
			Scales.Add(GetScale(Cuts[CutIndex]));
		}
		CutPointIndices[CutIndex] = Points.Num() - 1;
		bIsCutAdded = false;

		RunCount += RunCountChanges[CutIndex];
		if (RunCount <= 0 || CutIndex + 1 == Cuts.Num())
		{
			continue;
		}

		const int32 PieceStart = Cuts[CutIndex];
		const int32 PieceEnd = Cuts[CutIndex + 1];

		// The radius is a third axis, so that simplifying keeps the points where only the width changes
		PiecePoints.Reset(PieceEnd - PieceStart + 1);
		for (int32 PointIndex = PieceStart; PointIndex <= PieceEnd; ++PointIndex)
		{
			const FVector2f Point = InPath.Points[PointIndex];
			PiecePoints.Emplace(Point.X, Point.Y, InStyle.Size * GetScale(PointIndex) * 0.5f);
		}

		constexpr float ClusterTolerance = 0.f;
		constexpr float SimplifyToleranceWidthFraction = 0.015625f;

		UE::Geometry::TPolyline<float, 3> Polyline(PiecePoints);
		Polyline.Simplify(ClusterTolerance, InStyle.Size * SimplifyToleranceWidthFraction, KeptPieceIndices);

		// The first kept point is the cut just added, and the last one is the next cut
		for (int32 KeptIndex = 1; KeptIndex < KeptPieceIndices.Num(); ++KeptIndex)
		{
			const int32 PointIndex = PieceStart + KeptPieceIndices[KeptIndex];
			Points.Add(InPath.Points[PointIndex]);
			Scales.Add(GetScale(PointIndex));
		}
		bIsCutAdded = true;
	}

	FDoodleFreeLineErasers& FreeLineErasers = InOutTargetScene.Erasers.FreeLines;
	FreeLineErasers.Reserve(FreeLineErasers.Num() + 1, FreeLineErasers.GetAllPoints().Num() + Points.Num(), FreeLineErasers.GetPlacements().Num() + Runs.Num());

	const int32 EraserIndex = FreeLineErasers.AddEraser(InEraserId, Points, Scales, InStyle);
	for (const FEraseRun* Run : Runs)
	{
		const int32 FirstPoint = CutPointIndices[Algo::LowerBound(Cuts, Run->FirstPoint)];
		const int32 LastPoint = CutPointIndices[Algo::LowerBound(Cuts, Run->FirstPoint + Run->PointCount - 1)];
		FreeLineErasers.AddPlacement(EraserIndex, Run->PrimitiveId, Offsets.FindChecked(Run->PrimitiveId), FirstPoint, LastPoint - FirstPoint + 1);
	}

	InOutTargetScene.MarkDirty(ESceneChangeType::Erase);
	return true;
}

bool EraseShapes(FDoodleScene& InOutTargetScene, const FGuid& InEraserId, TConstArrayView<FGuid> InPrimitiveIds, const FDoodleScene& InShapes, const FEraserStyle& InStyle)
{
	if (!InEraserId.IsValid() || InStyle.Size <= 0.f || InStyle.Tip.Opacity <= 0.f || InPrimitiveIds.IsEmpty())
	{
		return false;
	}

	const TMap<FGuid, FVector2f> Offsets = Private::FindPrimitiveOffsets(InOutTargetScene, TSet<FGuid>(InPrimitiveIds));
	if (Offsets.IsEmpty())
	{
		return false;
	}

	// Lassos are simplified first, so that the erasers can reserve room for all their points
	const FDoodleLassos& Lassos = InShapes.Lassos;
	TArray<TArray<FVector2f>> LassoPoints;
	LassoPoints.Reserve(Lassos.Num());
	int32 LassoPointCount = 0;
	for (int32 Index = 0; Index < Lassos.Num(); ++Index)
	{
		TArray<FVector2f> Points;
		GetLassoEraserPoints(Points, Lassos, Index);
		if (Points.IsEmpty())
		{
			continue;
		}

		LassoPointCount += Points.Num();
		LassoPoints.Add(MoveTemp(Points));
	}

	// Shapes with no length or area erase nothing
	const FDoodleRectangles& Rectangles = InShapes.Rectangles;
	TArray<int32> RectangleIndices;
	RectangleIndices.Reserve(Rectangles.Num());
	for (int32 Index = 0; Index < Rectangles.Num(); ++Index)
	{
		if (HasRectangleArea(Rectangles.GetSizes()[Index]))
		{
			RectangleIndices.Add(Index);
		}
	}

	const FDoodleEllipses& Ellipses = InShapes.Ellipses;
	TArray<int32> EllipseIndices;
	EllipseIndices.Reserve(Ellipses.Num());
	for (int32 Index = 0; Index < Ellipses.Num(); ++Index)
	{
		if (HasEllipseArea(Ellipses.GetRadii()[Index]))
		{
			EllipseIndices.Add(Index);
		}
	}

	const FDoodleLines& Lines = InShapes.Lines;
	TArray<int32> LineIndices;
	LineIndices.Reserve(Lines.Num());
	for (int32 Index = 0; Index < Lines.Num(); ++Index)
	{
		if (HasLineLength(Lines.GetPoints(Index)))
		{
			LineIndices.Add(Index);
		}
	}

	const FDoodleTriangles& Triangles = InShapes.Triangles;
	TArray<int32> TriangleIndices;
	TriangleIndices.Reserve(Triangles.Num());
	for (int32 Index = 0; Index < Triangles.Num(); ++Index)
	{
		if (HasTriangleArea(Triangles.GetPoints(Index)))
		{
			TriangleIndices.Add(Index);
		}
	}

	if (LineIndices.Num() + EllipseIndices.Num() + RectangleIndices.Num() + TriangleIndices.Num() + LassoPoints.Num() == 0)
	{
		return false;
	}

	// Each shape adds one eraser, placed on each primitive
	const int32 PrimitiveCount = Offsets.Num();
	FDoodleErasers& Erasers = InOutTargetScene.Erasers;
	Erasers.Lines.Reserve(Erasers.Lines.Num() + LineIndices.Num(), Erasers.Lines.GetPlacements().Num() + LineIndices.Num() * PrimitiveCount);
	Erasers.Ellipses.Reserve(Erasers.Ellipses.Num() + EllipseIndices.Num(), Erasers.Ellipses.GetPlacements().Num() + EllipseIndices.Num() * PrimitiveCount);
	Erasers.Rectangles.Reserve(Erasers.Rectangles.Num() + RectangleIndices.Num(), Erasers.Rectangles.GetPlacements().Num() + RectangleIndices.Num() * PrimitiveCount);
	Erasers.Triangles.Reserve(Erasers.Triangles.Num() + TriangleIndices.Num(), Erasers.Triangles.GetPlacements().Num() + TriangleIndices.Num() * PrimitiveCount);
	Erasers.Lassos.Reserve(Erasers.Lassos.Num() + LassoPoints.Num(), Erasers.Lassos.GetAllPoints().Num() + LassoPointCount, Erasers.Lassos.GetPlacements().Num() + LassoPoints.Num() * PrimitiveCount);

	// Each shape is placed by its own offset
	for (const int32 Index : LineIndices)
	{
		const TConstArrayView<FVector2f> Points = Lines.GetPoints(Index);
		const FVector2f ShapeOffset = Lines.GetOffsets()[Index];
		const int32 EraserIndex = Erasers.Lines.AddEraser(InEraserId, Points[0] + ShapeOffset, Points[1] + ShapeOffset, InStyle);
		Private::AddPlacements(Erasers.Lines, EraserIndex, Offsets);
	}

	for (const int32 Index : EllipseIndices)
	{
		const FVector2f Center = Ellipses.GetCenters()[Index] + Ellipses.GetOffsets()[Index];
		const int32 EraserIndex = Erasers.Ellipses.AddEraser(InEraserId, Center, Ellipses.GetRadii()[Index], InStyle);
		Private::AddPlacements(Erasers.Ellipses, EraserIndex, Offsets);
	}

	for (const int32 Index : RectangleIndices)
	{
		const FVector2f Point = Rectangles.GetPoints()[Index] + Rectangles.GetOffsets()[Index];
		const int32 EraserIndex = Erasers.Rectangles.AddEraser(InEraserId, Point, Rectangles.GetSizes()[Index], InStyle);
		Private::AddPlacements(Erasers.Rectangles, EraserIndex, Offsets);
	}

	for (const int32 Index : TriangleIndices)
	{
		const TConstArrayView<FVector2f> Points = Triangles.GetPoints(Index);
		const FVector2f ShapeOffset = Triangles.GetOffsets()[Index];
		const FVector2f Corners[3] = { Points[0] + ShapeOffset, Points[1] + ShapeOffset, Points[2] + ShapeOffset };
		const int32 EraserIndex = Erasers.Triangles.AddEraser(InEraserId, Corners, InStyle);
		Private::AddPlacements(Erasers.Triangles, EraserIndex, Offsets);
	}

	for (const TArray<FVector2f>& Points : LassoPoints)
	{
		const int32 EraserIndex = Erasers.Lassos.AddEraser(InEraserId, Points, InStyle);
		Private::AddPlacements(Erasers.Lassos, EraserIndex, Offsets);
	}

	InOutTargetScene.MarkDirty(ESceneChangeType::Erase);
	return true;
}

void ResetPrimitives(FDoodleScene& InOutScene)
{
	// Nothing to reset
	if (GetPrimitiveCount(InOutScene) == 0)
	{
		return;
	}

	InOutScene = FDoodleScene();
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
	if (OutTarget.GetGeometryChangeId() != InSource.GetGeometryChangeId() || !ensure(GetPrimitiveCount(OutTarget) == GetPrimitiveCount(InSource)))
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

void ForEachSceneTransforms(FDoodleScene& InOutScene, TFunctionRef<void(FDoodleSceneTransforms&)> InFunc)
{
	InFunc(InOutScene.Lines.GetSceneTransformsMutable());
	InFunc(InOutScene.FreeLines.GetSceneTransformsMutable());
	InFunc(InOutScene.Lassos.GetSceneTransformsMutable());
	InFunc(InOutScene.Ellipses.GetSceneTransformsMutable());
	InFunc(InOutScene.Rectangles.GetSceneTransformsMutable());
	InFunc(InOutScene.Triangles.GetSceneTransformsMutable());
	InFunc(InOutScene.Arrows.GetSceneTransformsMutable());
}

void ForEachSceneTransforms(FDoodleScene& OutTarget, const FDoodleScene& InSource, TFunctionRef<void(FDoodleSceneTransforms&, const FDoodleSceneTransforms&)> InFunc)
{
	if (OutTarget.GetGeometryChangeId() != InSource.GetGeometryChangeId() || !ensure(GetPrimitiveCount(OutTarget) == GetPrimitiveCount(InSource)))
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

void TransformScenePoints(FDoodleScene& OutTarget, const FDoodleScene& InSource, TFunctionRef<void(TArrayView<FVector2f>, TConstArrayView<FVector2f>)> InTransform)
{
	if (OutTarget.GetGeometryChangeId() != InSource.GetGeometryChangeId() || !ensure(GetPrimitiveCount(OutTarget) == GetPrimitiveCount(InSource)))
	{
		return;
	}

	auto TransformPoints = [&InTransform](TArrayView<FVector2f> OutTargetPoints, TConstArrayView<FVector2f> InSourcePoints)
		{
			if (ensure(OutTargetPoints.Num() == InSourcePoints.Num()))
			{
				InTransform(OutTargetPoints, InSourcePoints);
			}
		};

	TransformPoints(OutTarget.Lines.GetAllPointsMutable(), InSource.Lines.GetAllPoints());
	TransformPoints(OutTarget.FreeLines.GetAllPointsMutable(), InSource.FreeLines.GetAllPoints());
	TransformPoints(OutTarget.Lassos.GetAllPointsMutable(), InSource.Lassos.GetAllPoints());
	TransformPoints(OutTarget.Ellipses.GetCentersMutable(), InSource.Ellipses.GetCenters());
	TransformPoints(OutTarget.Rectangles.GetPointsMutable(), InSource.Rectangles.GetPoints());
	TransformPoints(OutTarget.Triangles.GetAllPointsMutable(), InSource.Triangles.GetAllPoints());
	TransformPoints(OutTarget.Arrows.GetAllPointsMutable(), InSource.Arrows.GetAllPoints());
}

void TransformSceneVectors(FDoodleScene& OutTarget, const FDoodleScene& InSource, TFunctionRef<void(FVector2f&, FVector2f)> InTransform)
{
	if (OutTarget.GetGeometryChangeId() != InSource.GetGeometryChangeId() || !ensure(GetPrimitiveCount(OutTarget) == GetPrimitiveCount(InSource)))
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
