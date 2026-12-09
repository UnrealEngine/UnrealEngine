// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Geometry/DoodleGeoScene.h"
#include "Algo/Compare.h"
#include "Algo/IsSorted.h"
#include "Algo/Sort.h"
#include "Async/ParallelFor.h"
#include "Containers/BitArray.h"
#include "Containers/ContainerAllocationPolicies.h"
#include "Containers/Map.h"
#include "DoodleScene.h"
#include "DoodleSceneFunctions.h"
#include "DoodleUtils.h"
#include "Geometry/DoodleGeoArrow.h"
#include "Geometry/DoodleGeoEllipse.h"
#include "Geometry/DoodleGeoEraser.h"
#include "Geometry/DoodleGeoFreeLine.h"
#include "Geometry/DoodleGeoLasso.h"
#include "Geometry/DoodleGeoLine.h"
#include "Geometry/DoodleGeoRectangle.h"
#include "Geometry/DoodleGeoTriangle.h"
#include "Intersection/IntrTriangle2AxisAlignedBox2.h"
#include "Math/Box2D.h"
#include "Math/NumericLimits.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Templates/Function.h"
#include "Templates/Tuple.h"
#include "Templates/TypeHash.h"
#include "Templates/UnrealTemplate.h"

namespace UE::Doodle
{
namespace Private
{
namespace
{

/** A stroke point range and the highest opacity of its points */
struct FStrokePointRangeOpacity
{
	FGeometryStrokePointRange Range;
	float MaxOpacity = 0.f;
};

/** Builds one primitive's geometry into the given mesh, with its indices starting from zero */
void BuildPrimitiveGeometry(FGeometryPrimitiveMesh& OutMesh, FGeometryPrimitives::FBuildGeometry InBuildGeometry, const FDoodleScene& InScene, int32 InPrimitiveIndex, const FGeometryOptions& InOptions)
{
	OutMesh = FGeometryPrimitiveMesh();

	// A single boundary splits the vertices while there are only two groups. A third would need a start of its own.
	static_assert(static_cast<uint8>(EVertexGroup::MAX) == 2, "FGeometryPrimitiveMesh::FillVertexStart only splits a Stroke run from a Fill run");

	EVertexGroup CurrentGroup = EVertexGroup::Stroke;
	int32 FillVertexStart = INDEX_NONE;
	FGeometryStrokePointRange CurrentStrokePointRange;
	bool bKeepsStrokePointRanges = false;

	auto AddVertex = [&OutMesh, &CurrentStrokePointRange, &bKeepsStrokePointRanges](FVector2f InPoint)->int32
		{
			// Only a primitive with stroke opacities keeps a range for each vertex.
			// A flag tracks this, since the ranges are still empty when the first vertex gets one.
			if (!CurrentStrokePointRange.IsEmpty() && !bKeepsStrokePointRanges)
			{
				OutMesh.VertexStrokePointRanges.SetNum(OutMesh.Vertices.Num());
				bKeepsStrokePointRanges = true;
			}
			if (bKeepsStrokePointRanges)
			{
				OutMesh.VertexStrokePointRanges.Add(CurrentStrokePointRange);
			}
			return OutMesh.Vertices.Add(InPoint);
		};

	auto SetVertexGroup = [&OutMesh, &CurrentGroup, &FillVertexStart](EVertexGroup InGroup)
		{
			if (!ensureMsgf(InGroup >= CurrentGroup && InGroup < EVertexGroup::MAX, TEXT("Primitive wrongly went back to an earlier vertex group. Fix it so that groups are selected in EVertexGroup order. See FGeometryBuilder::SetVertexGroup.")))
			{
				return;
			}

			CurrentGroup = InGroup;
			if (InGroup == EVertexGroup::Fill && FillVertexStart == INDEX_NONE)
			{
				FillVertexStart = OutMesh.Vertices.Num();
			}
		};

	auto AddTriangle = [&OutMesh](int32 Index0, int32 Index1, int32 Index2)
		{
			OutMesh.Triangles.Add(FGeometryPrimitiveMesh::FTriangle
				{
					.A = Index0,
					.B = Index1,
					.C = Index2,
				});
		};

	auto AddStrokePoint = [&OutMesh](const FGeometryStrokePoint& InStrokePoint)->int32
		{
			return OutMesh.StrokePoints.Add(InStrokePoint);
		};

	TArray<FStrokePointRangeOpacity> SortedRanges;
	TArray<FGeometryStrokePointRange> LastListRanges;

	auto AddStrokePointRanges = [&OutMesh, &SortedRanges, &LastListRanges](TConstArrayView<FGeometryStrokePointRange> InRanges)->FGeometryStrokePointRange
		{
			if (InRanges.Num() <= 1)
			{
				return InRanges.IsEmpty() ? FGeometryStrokePointRange() : InRanges[0];
			}

			// Neighboring disks often give the same ranges. Their vertices then share the first disk's list.
			if (!OutMesh.StrokePointRangeLists.IsEmpty() && Algo::Compare(LastListRanges, InRanges))
			{
				return FGeometryStrokePointRange
					{
						.First = static_cast<uint32>(OutMesh.StrokePointRangeLists.Num() - 1),
						.bIsList = 1,
					};
			}
			LastListRanges = InRanges;

			// Lists start with their most opaque range, so the pixel shader can stop at the first range that can't change a pixel
			SortedRanges.Reset(InRanges.Num());
			for (const FGeometryStrokePointRange& Range : InRanges)
			{
				float MaxOpacity = 0.f;
				const int32 End = FMath::Min(static_cast<int32>(Range.First + Range.Count), OutMesh.StrokePoints.Num());
				for (int32 Index = static_cast<int32>(Range.First); Index < End; ++Index)
				{
					MaxOpacity = FMath::Max(MaxOpacity, OutMesh.StrokePoints[Index].Opacity);
				}
				SortedRanges.Add(FStrokePointRangeOpacity{ .Range = Range, .MaxOpacity = MaxOpacity });
			}
			SortedRanges.Sort(
				[](const FStrokePointRangeOpacity& InA, const FStrokePointRangeOpacity& InB)
				{
					return InA.MaxOpacity > InB.MaxOpacity;
				});

			OutMesh.StrokePointRangeLists.Add(FGeometryStrokePointRangeList
				{
					.Start = static_cast<uint32>(OutMesh.ListedStrokePointRanges.Num()),
					.Num = static_cast<uint32>(SortedRanges.Num()),
				});
			for (const FStrokePointRangeOpacity& SortedRange : SortedRanges)
			{
				OutMesh.ListedStrokePointRanges.Add(SortedRange.Range);
				OutMesh.ListedStrokePointRangeOpacities.Add(SortedRange.MaxOpacity);
			}

			return FGeometryStrokePointRange
				{
					.First = static_cast<uint32>(OutMesh.StrokePointRangeLists.Num() - 1),
					.bIsList = 1,
				};
		};

	auto SetStrokePointRange = [&CurrentStrokePointRange](FGeometryStrokePointRange InRange)
		{
			CurrentStrokePointRange = InRange;
		};

	const FGeometryStrokeOpacityBuilder StrokeOpacityBuilder
		{
			.AddStrokePoint = AddStrokePoint,
			.AddStrokePointRanges = AddStrokePointRanges,
			.SetStrokePointRange = SetStrokePointRange,
		};

	const FGeometryBuilder GeometryBuilder
		{
			.AddVertex = AddVertex,
			.SetVertexGroup = SetVertexGroup,
			.AddTriangle = AddTriangle,
			.StrokeOpacity = &StrokeOpacityBuilder,
		};

	Invoke(InBuildGeometry, GeometryBuilder, InScene, InPrimitiveIndex, InOptions);
	OutMesh.FillVertexStart = FillVertexStart == INDEX_NONE ? OutMesh.Vertices.Num() : FillVertexStart; //-V547
	OutMesh.Vertices.Shrink();
	OutMesh.Triangles.Shrink();
	OutMesh.StrokePoints.Shrink();
	OutMesh.VertexStrokePointRanges.Shrink();
	OutMesh.StrokePointRangeLists.Shrink();
	OutMesh.ListedStrokePointRanges.Shrink();
	OutMesh.ListedStrokePointRangeOpacities.Shrink();

	for (const FVector2f& Vertex : OutMesh.Vertices)
	{
		OutMesh.Bounds += Vertex;
	}
}

/** Vertices of a convex polygon */
using FConvexPolygon = TArray<FVector2f, TInlineAllocator<8>>;

/** Returns the part of the given convex polygon inside the given box, which has no vertices if they don't overlap */
FConvexPolygon ClipToBox(const FConvexPolygon& InPolygon, const FBox2f& InBox)
{
	FBox2f Bounds(ForceInit);
	for (const FVector2f& Vertex : InPolygon)
	{
		Bounds += Vertex;
	}

	// Most polygons are all inside or all outside, for example a stroke's triangles against a marquee or an erase tile
	if (!Bounds.bIsValid || !InBox.Intersect(Bounds))
	{
		return {};
	}

	if (InBox.IsInsideOrOn(Bounds.Min) && InBox.IsInsideOrOn(Bounds.Max))
	{
		return InPolygon;
	}

	FConvexPolygon Buffers[2] = { InPolygon, {} };
	int32 Current = 0;

	// Clips one side of the box at a time, the low then the high bound of each axis
	for (int32 Side = 0; Side < 4; ++Side)
	{
		const int32 Axis = Side / 2;
		const bool bHighBound = Side % 2 == 1;
		const float Bound = bHighBound ? InBox.Max[Axis] : InBox.Min[Axis];

		// The polygon is all inside the sides its bounds don't cross
		if (bHighBound ? Bounds.Max[Axis] <= Bound : Bounds.Min[Axis] >= Bound)
		{
			continue;
		}

		auto IsInside = [Axis, bHighBound, Bound](const FVector2f& InPoint)
			{
				return bHighBound ? InPoint[Axis] <= Bound : InPoint[Axis] >= Bound;
			};

		const FConvexPolygon& Polygon = Buffers[Current];
		FConvexPolygon& Clipped = Buffers[1 - Current];
		Clipped.Reset();

		bool bStartInside = IsInside(Polygon[0]);
		for (int32 Index = 0; Index < Polygon.Num(); ++Index)
		{
			const FVector2f& Start = Polygon[Index];
			const FVector2f& End = Polygon[Index + 1 < Polygon.Num() ? Index + 1 : 0];
			const bool bEndInside = IsInside(End);

			if (bStartInside)
			{
				Clipped.Add(Start);
			}
			if (bStartInside != bEndInside)
			{
				Clipped.Add(FMath::Lerp(Start, End, (Bound - Start[Axis]) / (End[Axis] - Start[Axis])));
			}
			bStartInside = bEndInside;
		}

		Current = 1 - Current;
		if (Clipped.IsEmpty())
		{
			break;
		}
	}
	return Buffers[Current];
}

/** Returns whether geometry in the given erase state has some in the wanted erase state */
bool HasEraseState(EGeometryEraseState InState, EGeometryEraseState InWanted)
{
	if (InState == EGeometryEraseState::None || InWanted == EGeometryEraseState::None)
	{
		return false;
	}
	return InState == InWanted || InState == EGeometryEraseState::Any || InWanted == EGeometryEraseState::Any;
}

/** Returns the erase state of geometry made of geometry in each of the given erase states */
EGeometryEraseState CombineEraseStates(EGeometryEraseState InA, EGeometryEraseState InB)
{
	if (InA == EGeometryEraseState::None || InA == InB)
	{
		return InB;
	}
	return InB == EGeometryEraseState::None ? InA : EGeometryEraseState::Any;
}

/** Gets the erase data of the primitive at the given index, or null when no eraser reaches it */
const FGeometryPrimitiveErase* GetPrimitiveErase(const FGeometrySceneErase& InErase, int32 InPrimitiveIndex)
{
	return InErase.Primitives.IsValidIndex(InPrimitiveIndex) ? InErase.Primitives[InPrimitiveIndex].Get() : nullptr;
}

/** Returns whether the convex polygon covers some area, rather than being a point or a line */
bool HasArea(const FConvexPolygon& InPolygon)
{
	float DoubleArea = 0.f;
	FBox2f Bounds(ForceInit);
	for (int32 Index = 0; Index < InPolygon.Num(); ++Index)
	{
		Bounds += InPolygon[Index];
		if (Index >= 2)
		{
			DoubleArea += FVector2f::CrossProduct(InPolygon[Index - 1] - InPolygon[0], InPolygon[Index] - InPolygon[0]);
		}
	}
	return Bounds.bIsValid && FMath::Abs(DoubleArea) > 1e-6f * FMath::Square(Bounds.GetSize().GetMax());
}

/** Returns whether the cell at the given index can have erased parts */
bool CanCellHaveErasedParts(const FGeometryPrimitiveErase& InErase, int32 InCellIndex)
{
	return InErase.IsCellErased(InCellIndex) || !InErase.GetCellEntries(InCellIndex).IsEmpty();
}

/** Gets the erase states among the wanted ones that aren't found yet */
EGeometryEraseState GetMissingEraseState(EGeometryEraseState InWanted, EGeometryEraseState InFound)
{
	if (InFound == EGeometryEraseState::None)
	{
		return InWanted;
	}
	if (InWanted == EGeometryEraseState::Any && InFound != EGeometryEraseState::Any)
	{
		return InFound == EGeometryEraseState::Shown ? EGeometryEraseState::Erased : EGeometryEraseState::Shown;
	}
	return HasEraseState(InFound, InWanted) ? EGeometryEraseState::None : InWanted;
}

/**
 * Calls the given function with the index of each cell the convex polygon covers, the part of the polygon in that cell's row, and the cell's corner.
 * The polygon is in units of a cell's size, and so are the part and the corner. Stops when the function returns true.
 */
void ForEachCoveredCell(const FGeometryPrimitiveErase& InErase, const FConvexPolygon& InPolygon, TFunctionRef<bool(int32 InCellIndex, const FConvexPolygon& InRowPiece, FVector2f InCellMin)> InFunc)
{
	FBox2f Bounds(ForceInit);
	for (const FVector2f& Vertex : InPolygon)
	{
		Bounds += Vertex;
	}

	if (!Bounds.bIsValid)
	{
		return;
	}

	// A row or a column the polygon only touches holds none of its area
	const int32 MinCellY = FMath::Clamp(FMath::FloorToInt(Bounds.Min.Y), 0, InErase.Height - 1);
	const int32 MaxCellY = FMath::Clamp(FMath::CeilToInt(Bounds.Max.Y) - 1, 0, InErase.Height - 1);
	for (int32 CellY = MinCellY; CellY <= MaxCellY; ++CellY)
	{
		// Only the cells the polygon covers in this row, not all of its bounds. This matters for a long diagonal triangle.
		const float RowY = static_cast<float>(CellY);
		const FConvexPolygon RowPiece = ClipToBox(InPolygon, FBox2f(FVector2f(Bounds.Min.X, RowY), FVector2f(Bounds.Max.X, RowY + 1.f)));
		if (!HasArea(RowPiece))
		{
			continue;
		}

		float RowMinX = TNumericLimits<float>::Max();
		float RowMaxX = TNumericLimits<float>::Lowest();
		for (const FVector2f& Vertex : RowPiece)
		{
			RowMinX = FMath::Min(RowMinX, Vertex.X);
			RowMaxX = FMath::Max(RowMaxX, Vertex.X);
		}

		const int32 MinCellX = FMath::Clamp(FMath::FloorToInt(RowMinX), 0, InErase.Width - 1);
		const int32 MaxCellX = FMath::Clamp(FMath::CeilToInt(RowMaxX) - 1, 0, InErase.Width - 1);
		for (int32 CellX = MinCellX; CellX <= MaxCellX; ++CellX)
		{
			if (InFunc(CellY * InErase.Width + CellX, RowPiece, FVector2f(static_cast<float>(CellX), RowY)))
			{
				return;
			}
		}
	}
}

/**
 * Finds whether the part of a primitive's convex polygon in the given cell has shown parts, erased parts, or both, among the wanted states.
 * Shown parts are found exactly. A part in a cell that lists entries counts as having erased parts.
 * The row piece is the part of the polygon in the cell's row. It and the cell's corner are in units of a cell's size.
 */
EGeometryEraseState FindCellEraseState(const FGeometryPrimitiveErase& InErase, int32 InCellIndex, const FConvexPolygon& InRowPiece, FVector2f InCellMin, EGeometryEraseState InWanted)
{
	EGeometryEraseState Found = EGeometryEraseState::None;

	// Returns whether all of the wanted state is found
	auto AddFound = [InWanted, &Found](EGeometryEraseState InState)
		{
			if (HasEraseState(InWanted, InState))
			{
				Found = CombineEraseStates(Found, InState);
			}
			return Found == InWanted;
		};

	if (InErase.IsCellErased(InCellIndex))
	{
		AddFound(EGeometryEraseState::Erased);
		return Found;
	}

	if (!CanCellHaveErasedParts(InErase, InCellIndex))
	{
		AddFound(EGeometryEraseState::Shown);
		return Found;
	}

	const FConvexPolygon Piece = ClipToBox(InRowPiece, FBox2f(InCellMin, InCellMin + FVector2f(1.f)));
	if (!HasArea(Piece))
	{
		return Found;
	}

	// The cell lists entries, so the piece can have erased parts. That is enough, as it only decides whether drawing and hit tests check the erase data.
	if (AddFound(EGeometryEraseState::Erased))
	{
		return Found;
	}

	// Back in the primitive's own space
	FConvexPolygon LocalPiece;
	for (const FVector2f& Vertex : Piece)
	{
		LocalPiece.Add(InErase.Origin + Vertex * InErase.CellSize);
	}

	if (!IsPolygonErased(InErase, InCellIndex, LocalPiece))
	{
		AddFound(EGeometryEraseState::Shown);
	}
	return Found;
}

/**
 * Finds whether the convex polygon of a primitive has shown parts, erased parts, or both, among the wanted states. The polygon is in the primitive's own space.
 * Shown parts are found exactly. A part in a cell that lists entries counts as having erased parts.
 */
EGeometryEraseState FindPolygonEraseState(const FGeometryPrimitiveErase* InErase, const FConvexPolygon& InPolygon, EGeometryEraseState InWanted)
{
	if (!InErase)
	{
		// All of a primitive no eraser reaches is shown
		return HasEraseState(InWanted, EGeometryEraseState::Shown) ? EGeometryEraseState::Shown : EGeometryEraseState::None;
	}

	// In units of a cell's size, so each cell is 1 wide
	FConvexPolygon Polygon;
	for (const FVector2f& Vertex : InPolygon)
	{
		Polygon.Add((Vertex - InErase->Origin) / InErase->CellSize);
	}

	EGeometryEraseState Found = EGeometryEraseState::None;
	ForEachCoveredCell(*InErase, Polygon, [InErase, InWanted, &Found](int32 InCellIndex, const FConvexPolygon& InRowPiece, FVector2f InCellMin)
		{
			Found = CombineEraseStates(Found, FindCellEraseState(*InErase, InCellIndex, InRowPiece, InCellMin, GetMissingEraseState(InWanted, Found)));
			return Found == InWanted;
		});
	return Found;
}

/**
 * Returns whether the primitive at the given index can have some of the wanted state inside the box, with or without geometry there.
 * The box is in the primitive's own space. The wanted state must be shown or erased.
 * False is exact. True only means it can't be ruled out.
 */
bool DoesBoxHaveEraseState(const FGeometrySceneErase& InErase, int32 InPrimitiveIndex, const FBox2f& InBox, EGeometryEraseState InWanted)
{
	const bool bWantsShown = InWanted == EGeometryEraseState::Shown;
	const FGeometryPrimitiveErase* const Erase = GetPrimitiveErase(InErase, InPrimitiveIndex);
	if (!Erase)
	{
		return bWantsShown;
	}

	// In units of a cell's size. A box past the grid reads its last cells, as drawing and the hit tests do.
	const FVector2f BoxMin = (InBox.Min - Erase->Origin) / Erase->CellSize;
	const FVector2f BoxMax = (InBox.Max - Erase->Origin) / Erase->CellSize;

	const int32 MinCellX = FMath::Clamp(FMath::FloorToInt(BoxMin.X), 0, Erase->Width - 1);
	const int32 MinCellY = FMath::Clamp(FMath::FloorToInt(BoxMin.Y), 0, Erase->Height - 1);
	const int32 MaxCellX = FMath::Clamp(FMath::FloorToInt(BoxMax.X), 0, Erase->Width - 1);
	const int32 MaxCellY = FMath::Clamp(FMath::FloorToInt(BoxMax.Y), 0, Erase->Height - 1);

	for (int32 CellY = MinCellY; CellY <= MaxCellY; ++CellY)
	{
		for (int32 CellX = MinCellX; CellX <= MaxCellX; ++CellX)
		{
			// An erased cell shows nothing. A cell that lists entries can have both states.
			const int32 CellIndex = CellY * Erase->Width + CellX;
			if (bWantsShown ? !Erase->IsCellErased(CellIndex) : CanCellHaveErasedParts(*Erase, CellIndex))
			{
				return true;
			}
		}
	}
	return false;
}

/**
 * Returns whether the primitive at the given index has geometry in the given erase state where the box overlaps the given triangle.
 * The box and the triangle are in the space the primitive is placed in. The inverse transform maps them into its own space.
 * Shown is exact. For erased, true only means it can't be ruled out.
 */
bool DoesTriangleHaveEraseState(const FGeometrySceneErase& InErase, int32 InPrimitiveIndex, const UE::Geometry::FTriangle2f& InTriangle, const FBox2f& InBox, const FTransform2f& InInverseTransform, EGeometryEraseState InEraseState)
{
	// Any matches all of the geometry, and none matches nothing
	if (InEraseState == EGeometryEraseState::Any || InEraseState == EGeometryEraseState::None)
	{
		return InEraseState == EGeometryEraseState::Any;
	}

	// The overlap goes into the primitive's own space, where its erase data is
	FConvexPolygon Overlap = ClipToBox({ InTriangle.V[0], InTriangle.V[1], InTriangle.V[2] }, InBox);
	for (FVector2f& Vertex : Overlap)
	{
		Vertex = InInverseTransform.TransformPoint(Vertex);
	}
	return FindPolygonEraseState(GetPrimitiveErase(InErase, InPrimitiveIndex), Overlap, InEraseState) != EGeometryEraseState::None;
}

/** Updates the erase states of the entry's cells and of all of its geometry. The cell states must be those of the given earlier erase data, if any. */
void UpdateEraseStates(FGeometryPrimitiveCache& InOutEntry, const FGeometryPrimitiveErase* InEarlier)
{
	const FGeometryPrimitiveErase* const Erase = InOutEntry.Erase.Get();
	if (!Erase)
	{
		InOutEntry.CellEraseStates.Empty();
		InOutEntry.EraseState = EGeometryEraseState::Shown;
		return;
	}

	const int32 CellCount = Erase->Width * Erase->Height;
	TArray<EGeometryEraseState>& CellStates = InOutEntry.CellEraseStates;

	// The earlier states only hold for the same cells
	const bool bSameCells = InEarlier
		&& CellStates.Num() == CellCount
		&& InEarlier->Origin == Erase->Origin
		&& InEarlier->CellSize == Erase->CellSize
		&& InEarlier->Width == Erase->Width
		&& InEarlier->Height == Erase->Height;

	// In units of a cell's size
	TBitArray<> IsCellChanged(!bSameCells, CellCount);
	FBox2f ChangedBounds(ForceInit);
	if (bSameCells)
	{
		for (int32 CellIndex = 0; CellIndex < CellCount; ++CellIndex)
		{
			if (Erase->IsCellErased(CellIndex) != InEarlier->IsCellErased(CellIndex) || Erase->GetCellEntries(CellIndex).Num() != InEarlier->GetCellEntries(CellIndex).Num())
			{
				IsCellChanged[CellIndex] = true;
				CellStates[CellIndex] = EGeometryEraseState::None;

				const FVector2f CellMin(static_cast<float>(CellIndex % Erase->Width), static_cast<float>(CellIndex / Erase->Width));
				ChangedBounds += CellMin;
				ChangedBounds += CellMin + FVector2f(1.f);
			}
		}
	}
	else
	{
		CellStates.Init(EGeometryEraseState::None, CellCount);
		ChangedBounds = FBox2f(FVector2f::ZeroVector, FVector2f(static_cast<float>(Erase->Width), static_cast<float>(Erase->Height)));
	}

	if (ChangedBounds.bIsValid)
	{
		// The cached geometry is in the primitive's own space, where its erase data is
		const FGeometryPrimitiveMesh& Mesh = InOutEntry.Mesh;
		for (const FGeometryPrimitiveMesh::FTriangle& Triangle : Mesh.Triangles)
		{
			FConvexPolygon Polygon;
			for (const int32 VertexIndex : { Triangle.A, Triangle.B, Triangle.C })
			{
				Polygon.Add((Mesh.Vertices[VertexIndex] - Erase->Origin) / Erase->CellSize);
			}

			// The changed cells are whole, so clipping to their bounds keeps all of the triangle in them
			const FConvexPolygon ChangedPart = ClipToBox(Polygon, ChangedBounds);
			if (!HasArea(ChangedPart))
			{
				continue;
			}

			ForEachCoveredCell(*Erase, ChangedPart, [Erase, &CellStates, &IsCellChanged](int32 InCellIndex, const FConvexPolygon& InRowPiece, FVector2f InCellMin)
				{
					EGeometryEraseState& CellState = CellStates[InCellIndex];
					if (IsCellChanged[InCellIndex] && CellState != EGeometryEraseState::Any)
					{
						CellState = CombineEraseStates(CellState, FindCellEraseState(*Erase, InCellIndex, InRowPiece, InCellMin, GetMissingEraseState(EGeometryEraseState::Any, CellState)));
					}
					return false;
				});
		}
	}

	// All of the geometry has the states of all of its cells
	EGeometryEraseState State = EGeometryEraseState::None;
	for (const EGeometryEraseState CellState : CellStates)
	{
		State = CombineEraseStates(State, CellState);
		if (State == EGeometryEraseState::Any)
		{
			break;
		}
	}
	InOutEntry.EraseState = State != EGeometryEraseState::None ? State : EGeometryEraseState::Shown;
}

/**
 * Finds the index matching the given id, or INDEX_NONE if not found.
 * @param InIds container of ids to search from.
 * @param InId the id to search.
 * @param InOutSearchStart index to start the search from. If id is found, this will return one past the found index.
 */
int32 FindIndexWithId(TConstArrayView<FGuid> InIds, const FGuid& InId, int32& InOutSearchStart)
{
	// Iterate from SearchStart to End
	for (int32 Index = InOutSearchStart; Index < InIds.Num(); ++Index)
	{
		if (InIds[Index] == InId)
		{
			InOutSearchStart = Index + 1;
			return Index;
		}
	}

	return INDEX_NONE;
}

/** Gets the index of each id among the previous ids, or INDEX_NONE for a new id. No previous index is given to more than one id. */
void FindPreviousIndices(TConstArrayView<FGuid> InPreviousIds, TConstArrayView<FGuid> InIds, TArray<int32>& OutPreviousIndices)
{
	const int32 PreviousCount = InPreviousIds.Num();
	const int32 IdCount = InIds.Num();
	OutPreviousIndices.SetNum(IdCount);

	// Ids mostly keep their order, so each search goes on from the last match and needs one comparison.
	// Stepping over the ids of removed primitives costs one comparison each, so removals never need the map below.
	constexpr int32 MaxSteppedOverCount = 64;

	int32 SearchStart = 0;
	int32 SteppedOverCount = 0;
	int64 MissedSearchCount = 0;
	int32 IdIndex = 0;

	for (; IdIndex < IdCount; ++IdIndex)
	{
		const int32 SearchFrom = SearchStart;
		const int32 PreviousIndex = FindIndexWithId(InPreviousIds, InIds[IdIndex], SearchStart);
		if (PreviousIndex != INDEX_NONE)
		{
			SteppedOverCount += PreviousIndex - SearchFrom;
			OutPreviousIndices[IdIndex] = PreviousIndex;
			continue;
		}

		// The searches for missing ids stop once they have gone over more ids than a map would hold.
		// They also stop once a missing id may be one of many ids stepped over, as when a primitive moves back. A map then finds the rest.
		MissedSearchCount += PreviousCount - SearchFrom;

		const bool bSearchesCostMoreThanMap = MissedSearchCount > PreviousCount;
		const bool bMayBeSteppedOver = SteppedOverCount > MaxSteppedOverCount;
		if (bSearchesCostMoreThanMap || bMayBeSteppedOver)
		{
			break;
		}

		OutPreviousIndices[IdIndex] = INDEX_NONE;
	}

	if (IdIndex == IdCount)
	{
		return;
	}

	// The map holds the previous ids that no id has taken, which are the ones stepped over and the ones after the last match
	TMap<FGuid, int32> UnmatchedPreviousIndices;
	UnmatchedPreviousIndices.Reserve(SteppedOverCount + PreviousCount - SearchStart);

	int32 UnmatchedPreviousIndex = 0;
	for (int32 MatchedIdIndex = 0; MatchedIdIndex < IdIndex; ++MatchedIdIndex)
	{
		const int32 MatchedPreviousIndex = OutPreviousIndices[MatchedIdIndex];
		if (MatchedPreviousIndex == INDEX_NONE)
		{
			continue;
		}

		for (; UnmatchedPreviousIndex < MatchedPreviousIndex; ++UnmatchedPreviousIndex)
		{
			UnmatchedPreviousIndices.Add(InPreviousIds[UnmatchedPreviousIndex], UnmatchedPreviousIndex);
		}

		UnmatchedPreviousIndex = MatchedPreviousIndex + 1;
	}

	for (; UnmatchedPreviousIndex < PreviousCount; ++UnmatchedPreviousIndex)
	{
		UnmatchedPreviousIndices.Add(InPreviousIds[UnmatchedPreviousIndex], UnmatchedPreviousIndex);
	}

	for (; IdIndex < IdCount; ++IdIndex)
	{
		int32 PreviousIndex = INDEX_NONE;
		UnmatchedPreviousIndices.RemoveAndCopyValue(InIds[IdIndex], PreviousIndex);
		OutPreviousIndices[IdIndex] = PreviousIndex;
	}
}

/** Gets the bounding box of the given box once transformed */
FBox2f TransformBox(const FTransform2f& InTransform, const FBox2f& InBox)
{
	if (!InBox.bIsValid)
	{
		return InBox;
	}

	FBox2f Box(ForceInit);
	Box += InTransform.TransformPoint(InBox.Min);
	Box += InTransform.TransformPoint(InBox.Max);
	Box += InTransform.TransformPoint(FVector2f(InBox.Min.X, InBox.Max.Y));
	Box += InTransform.TransformPoint(FVector2f(InBox.Max.X, InBox.Min.Y));
	return Box;
}

/** The primitives of one type, read from the scene in draw order */
struct FPrimitiveRun
{
	/** Returns whether every primitive of the run is gathered */
	bool IsDone() const
	{
		return Next >= DrawOrders.Num();
	}

	/** Gets the index in the scene of the primitive at the given position in draw order */
	int32 GetSourceIndex(int32 InPosition) const
	{
		return SortedIndices.IsEmpty()
			? InPosition
			: SortedIndices[InPosition];
	}

	/** Gets the draw order of the next primitive to gather */
	uint32 GetNextDrawOrder() const
	{
		return DrawOrders[GetSourceIndex(Next)];
	}

	TConstArrayView<uint32> DrawOrders;
	TConstArrayView<FGuid> Ids;

	/** Indices in the scene of the primitives in draw order. It is empty when the scene already keeps them in draw order. */
	TArray<int32> SortedIndices;

	EGeometryPrimitiveType Type = EGeometryPrimitiveType::MAX;

	/** Position in draw order of the next primitive to gather */
	int32 Next = 0;
};

using FPrimitiveRuns = TArray<FPrimitiveRun, TInlineAllocator<static_cast<uint32>(EGeometryPrimitiveType::MAX)>>;

/**
 * Registers the geometry functions of one primitive type and adds the run of the primitives that type holds.
 * @tparam InPrimitives the FDoodleScene member holding the primitives of this type. Picks the geometry function overloads the type uses.
 */
template<auto InPrimitives>
void AddPrimitives(FGeometryPrimitives& OutPrimitives, FPrimitiveRuns& OutRuns, EGeometryPrimitiveType InType, const FDoodleScene& InScene)
{
	const uint32 TypeIndex = static_cast<uint32>(InType);

	OutPrimitives.BuildGeometryFunctions[TypeIndex] =
		[](const FGeometryBuilder& InBuilder, const FDoodleScene& InScene, int32 InIndex, FGeometryOptions InOptions)
		{
			BuildGeometry(InBuilder, InScene.*InPrimitives, InIndex, InOptions);
		};

	OutPrimitives.HashGeometryFunctions[TypeIndex] =
		[](const FDoodleScene& InScene, int32 InIndex)
		{
			return HashGeometry(InScene.*InPrimitives, InIndex);
		};

	OutPrimitives.GetSceneTransformsFunctions[TypeIndex] =
		[](const FDoodleScene& InScene)->const FDoodleSceneTransforms&
		{
			return (InScene.*InPrimitives).GetSceneTransforms();
		};

	OutPrimitives.GetVertexColorsFunctions[TypeIndex] =
		[](const FDoodleScene& InScene, int32 InIndex)
		{
			return GetVertexColors(InScene.*InPrimitives, InIndex);
		};

	const FDoodlePrimitiveDescs& Descs = (InScene.*InPrimitives).GetDescs();
	if (Descs.Num() == 0)
	{
		return;
	}

	FPrimitiveRun& Run = OutRuns.AddDefaulted_GetRef();
	Run.DrawOrders = Descs.GetDrawOrders();
	Run.Ids = Descs.GetPrimitiveIds();
	Run.Type = InType;

	// Removing primitives keeps the others in draw order, but a scene saved by an older version can have them out of order
	if (!Algo::IsSorted(Run.DrawOrders))
	{
		Run.SortedIndices.Reserve(Descs.Num());
		for (int32 PrimitiveIndex = 0; PrimitiveIndex < Descs.Num(); ++PrimitiveIndex)
		{
			Run.SortedIndices.Add(PrimitiveIndex);
		}

		// Primitives with the same draw order keep their order in the scene
		Algo::SortBy(Run.SortedIndices,
			[DrawOrders = Run.DrawOrders](int32 InPrimitiveIndex)
			{
				return MakeTuple(DrawOrders[InPrimitiveIndex], InPrimitiveIndex);
			});
	}
}

/** Primitives next to each other in draw order that make one chunk of a geometry scene */
struct FChunkDefinition
{
	/** The chunk, or null for a chunk still to build */
	TSharedPtr<const FGeometrySceneChunk> Chunk;

	/** Index of the first primitive */
	int32 PrimitiveStart = 0;

	/** Number of primitives */
	int32 PrimitiveCount = 0;

	/** Number of vertices of the primitives */
	int32 VertexCount = 0;
};

/** The id, geometry hash, colors and cache entry of each primitive of a scene, in draw order */
struct FChunkPrimitives
{
	TConstArrayView<FGuid> Ids;
	TConstArrayView<uint32> GeometryHashes;
	TConstArrayView<FVertexColors> Colors;
	TConstArrayView<FGeometryPrimitiveCache> Entries;
};

/** Returns whether the primitives from the given index on differ from those the chunk holds, in ids, geometry or colors */
bool HasChunkChanged(const FGeometrySceneChunk& InChunk, const FChunkPrimitives& InPrimitives, int32 InPrimitiveStart)
{
	if (InPrimitiveStart + InChunk.Num() > InPrimitives.Ids.Num())
	{
		return true;
	}

	for (int32 Index = 0; Index < InChunk.Num(); ++Index)
	{
		const int32 PrimitiveIndex = InPrimitiveStart + Index;
		if (InChunk.PrimitiveIds[Index] != InPrimitives.Ids[PrimitiveIndex])
		{
			return true;
		}
		if (InChunk.PrimitiveGeometryHashes[Index] != InPrimitives.GeometryHashes[PrimitiveIndex])
		{
			return true;
		}

		const FVertexColors& ChunkColors = InChunk.PrimitiveColors[Index];
		const FVertexColors& Colors = InPrimitives.Colors[PrimitiveIndex];
		if (ChunkColors.Stroke != Colors.Stroke || ChunkColors.Fill != Colors.Fill)
		{
			return true;
		}
	}
	return false;
}

/** Splits the primitives into chunks. Keeps each chunk of the last rebuild that holds the same primitives, and defines new chunks for the rest. */
TArray<FChunkDefinition> DefineChunks(TConstArrayView<TSharedRef<const FGeometrySceneChunk>> InPreviousChunks, const FChunkPrimitives& InPrimitives)
{
	constexpr int32 MaxChunkVertices = 512 * 1024;
	constexpr int32 MaxChunkPrimitives = 8 * 1024;

	// A chunk under both sizes is small. They stay well below the largest sizes, so that adding a primitive only builds a small chunk again.
	constexpr int32 SmallChunkVertices = 32 * 1024;
	constexpr int32 SmallChunkPrimitives = 512;

	// A kept chunk can only start at the first primitive of a previous chunk
	TMap<FGuid, int32> ChunksByFirstId;
	ChunksByFirstId.Reserve(InPreviousChunks.Num());
	for (int32 ChunkIndex = 0; ChunkIndex < InPreviousChunks.Num(); ++ChunkIndex)
	{
		const FGeometrySceneChunk& Chunk = *InPreviousChunks[ChunkIndex];
		if (Chunk.Num() > 0)
		{
			ChunksByFirstId.Add(Chunk.PrimitiveIds[0], ChunkIndex);
		}
	}

	TArray<FChunkDefinition> Definitions;

	auto IsSmallChunk = [](int32 InVertexCount, int32 InPrimitiveCount)
		{
			return InVertexCount < SmallChunkVertices && InPrimitiveCount < SmallChunkPrimitives;
		};

	auto IsLastChunkSmall = [&Definitions, &IsSmallChunk]()
		{
			return !Definitions.IsEmpty() && IsSmallChunk(Definitions.Last().VertexCount, Definitions.Last().PrimitiveCount);
		};

	auto AddNewChunks = [&Definitions, &InPrimitives, &IsLastChunkSmall](int32 InStart, int32 InEnd)
		{
			if (InStart >= InEnd)
			{
				return;
			}

			// A small chunk just before is built again with these primitives, so that adding primitives one at a time doesn't make many small chunks
			if (IsLastChunkSmall())
			{
				InStart = Definitions.Last().PrimitiveStart;
				Definitions.Pop(EAllowShrinking::No);
			}

			int32 DefinitionIndex = INDEX_NONE;
			for (int32 PrimitiveIndex = InStart; PrimitiveIndex < InEnd; ++PrimitiveIndex)
			{
				const int32 VertexCount = InPrimitives.Entries[PrimitiveIndex].Mesh.Vertices.Num();

				// A primitive larger than a chunk gets a chunk of its own
				const bool bIsChunkFull = DefinitionIndex != INDEX_NONE
					&& (Definitions[DefinitionIndex].PrimitiveCount == MaxChunkPrimitives || Definitions[DefinitionIndex].VertexCount + VertexCount > MaxChunkVertices);

				if (DefinitionIndex == INDEX_NONE || bIsChunkFull)
				{
					DefinitionIndex = Definitions.Add(FChunkDefinition{ .PrimitiveStart = PrimitiveIndex });
				}

				++Definitions[DefinitionIndex].PrimitiveCount;
				Definitions[DefinitionIndex].VertexCount += VertexCount;
			}
		};

	const int32 PrimitiveCount = InPrimitives.Ids.Num();
	int32 NewStart = 0;
	int32 PrimitiveIndex = 0;
	while (PrimitiveIndex < PrimitiveCount)
	{
		const int32* const ChunkIndex = ChunksByFirstId.Find(InPrimitives.Ids[PrimitiveIndex]);
		if (!ChunkIndex || HasChunkChanged(*InPreviousChunks[*ChunkIndex], InPrimitives, PrimitiveIndex))
		{
			++PrimitiveIndex;
			continue;
		}

		const TSharedRef<const FGeometrySceneChunk>& Chunk = InPreviousChunks[*ChunkIndex];

		// A small chunk is built again with the new primitives or the small chunk just before it, so that inserting primitives before kept chunks doesn't make many small chunks
		const bool bHasNewPrimitivesBefore = NewStart < PrimitiveIndex;
		if (IsSmallChunk(Chunk->Vertices.Num(), Chunk->Num()) && (bHasNewPrimitivesBefore || IsLastChunkSmall()))
		{
			PrimitiveIndex += Chunk->Num();
			continue;
		}

		AddNewChunks(NewStart, PrimitiveIndex);

		Definitions.Add(FChunkDefinition
			{
				.Chunk = Chunk,
				.PrimitiveStart = PrimitiveIndex,
				.PrimitiveCount = Chunk->Num(),
				.VertexCount = Chunk->Vertices.Num(),
			});

		PrimitiveIndex += Chunk->Num();
		NewStart = PrimitiveIndex;
	}

	AddNewChunks(NewStart, PrimitiveCount);
	return Definitions;
}

/**
 * Appends the mesh's vertex stroke point ranges and lists of ranges to the chunk.
 * The ranges index the chunk's stroke points, where the mesh's points start at the given index.
 */
void AppendVertexStrokePointRanges(FGeometrySceneChunk& OutChunk, const FGeometryPrimitiveMesh& InMesh, int32 InStrokePointStart)
{
	// A range's first point and a list's index each have 24 bits
	constexpr int64 MaxIndexCount = 1 << 24;

	const int32 ListStart = OutChunk.StrokePointRangeLists.Num();
	const bool bFits = static_cast<int64>(InStrokePointStart) + InMesh.StrokePoints.Num() <= MaxIndexCount
		&& static_cast<int64>(ListStart) + InMesh.StrokePointRangeLists.Num() <= MaxIndexCount;
	if (!ensureMsgf(bFits, TEXT("A Doodle geometry chunk has more stroke points or lists than a stroke point range can index. The stroke draws at full opacity.")))
	{
		OutChunk.VertexStrokePointRanges.AddDefaulted(InMesh.Vertices.Num());
		return;
	}

	const uint32 ListedRangeStart = static_cast<uint32>(OutChunk.ListedStrokePointRanges.Num());
	for (const FGeometryStrokePointRangeList& List : InMesh.StrokePointRangeLists)
	{
		OutChunk.StrokePointRangeLists.Add(FGeometryStrokePointRangeList
			{
				.Start = List.Start + ListedRangeStart,
				.Num = List.Num,
			});
	}

	for (FGeometryStrokePointRange Range : InMesh.ListedStrokePointRanges)
	{
		Range.First = Range.First + static_cast<uint32>(InStrokePointStart);
		OutChunk.ListedStrokePointRanges.Add(Range);
	}
	OutChunk.ListedStrokePointRangeOpacities.Append(InMesh.ListedStrokePointRangeOpacities);

	for (int32 VertexIndex = 0; VertexIndex < InMesh.Vertices.Num(); ++VertexIndex)
	{
		FGeometryStrokePointRange Range = InMesh.VertexStrokePointRanges.IsValidIndex(VertexIndex)
			? InMesh.VertexStrokePointRanges[VertexIndex]
			: FGeometryStrokePointRange();

		if (Range.bIsList)
		{
			Range.First = Range.First + static_cast<uint32>(ListStart);
		}
		else if (Range.Count > 0)
		{
			Range.First = Range.First + static_cast<uint32>(InStrokePointStart);
		}
		OutChunk.VertexStrokePointRanges.Add(Range);
	}
}

/** Builds the chunk holding the geometry of the primitives the definition covers */
TSharedRef<const FGeometrySceneChunk> BuildChunk(const FChunkDefinition& InDefinition, const FChunkPrimitives& InPrimitives)
{
	const TSharedRef<FGeometrySceneChunk> Chunk = MakeShared<FGeometrySceneChunk>();
	const TConstArrayView<FGeometryPrimitiveCache> Entries = InPrimitives.Entries.Slice(InDefinition.PrimitiveStart, InDefinition.PrimitiveCount);

	int32 TriangleCount = 0;
	int32 StrokePointCount = 0;
	int32 StrokePointRangeListCount = 0;
	int32 ListedStrokePointRangeCount = 0;
	bool bHasStrokeOpacities = false;

	for (const FGeometryPrimitiveCache& Entry : Entries)
	{
		TriangleCount += Entry.Mesh.Triangles.Num();
		StrokePointCount += Entry.Mesh.StrokePoints.Num();
		StrokePointRangeListCount += Entry.Mesh.StrokePointRangeLists.Num();
		ListedStrokePointRangeCount += Entry.Mesh.ListedStrokePointRanges.Num();
		bHasStrokeOpacities = bHasStrokeOpacities || !Entry.Mesh.VertexStrokePointRanges.IsEmpty();
	}

	Chunk->PrimitiveIds.Append(InPrimitives.Ids.Slice(InDefinition.PrimitiveStart, InDefinition.PrimitiveCount));
	Chunk->PrimitiveGeometryHashes.Append(InPrimitives.GeometryHashes.Slice(InDefinition.PrimitiveStart, InDefinition.PrimitiveCount));
	Chunk->PrimitiveColors.Append(InPrimitives.Colors.Slice(InDefinition.PrimitiveStart, InDefinition.PrimitiveCount));
	Chunk->PrimitiveBounds.Reserve(InDefinition.PrimitiveCount);
	Chunk->PrimitiveVertexStarts.Reserve(InDefinition.PrimitiveCount);
	Chunk->PrimitiveFillVertexStarts.Reserve(InDefinition.PrimitiveCount);
	Chunk->PrimitiveTriangleStarts.Reserve(InDefinition.PrimitiveCount);
	Chunk->Vertices.Reserve(InDefinition.VertexCount);
	Chunk->Triangles.Reserve(TriangleCount);
	Chunk->PrimitiveStrokePointStarts.Reserve(InDefinition.PrimitiveCount);
	Chunk->StrokePoints.Reserve(StrokePointCount);

	if (bHasStrokeOpacities)
	{
		Chunk->VertexStrokePointRanges.Reserve(InDefinition.VertexCount);
		Chunk->StrokePointRangeLists.Reserve(StrokePointRangeListCount);
		Chunk->ListedStrokePointRanges.Reserve(ListedStrokePointRangeCount);
		Chunk->ListedStrokePointRangeOpacities.Reserve(ListedStrokePointRangeCount);
	}

	for (const FGeometryPrimitiveCache& Entry : Entries)
	{
		const FGeometryPrimitiveMesh& Mesh = Entry.Mesh;
		const int32 VertexStart = Chunk->Vertices.Num();
		const int32 StrokePointStart = Chunk->StrokePoints.Num();

		Chunk->PrimitiveBounds.Add(Mesh.Bounds);
		Chunk->PrimitiveVertexStarts.Add(VertexStart);
		Chunk->PrimitiveFillVertexStarts.Add(VertexStart + FMath::Clamp(Mesh.FillVertexStart, 0, Mesh.Vertices.Num()));
		Chunk->PrimitiveTriangleStarts.Add(Chunk->Triangles.Num());
		Chunk->PrimitiveStrokePointStarts.Add(StrokePointStart);

		Chunk->StrokePoints.Append(Mesh.StrokePoints);
		if (bHasStrokeOpacities)
		{
			AppendVertexStrokePointRanges(*Chunk, Mesh, StrokePointStart);
		}

		Chunk->Vertices.Append(Mesh.Vertices);
		for (const FGeometryPrimitiveMesh::FTriangle& Triangle : Mesh.Triangles)
		{
			Chunk->Triangles.Add(FGeometryPrimitiveMesh::FTriangle
				{
					.A = Triangle.A + VertexStart,
					.B = Triangle.B + VertexStart,
					.C = Triangle.C + VertexStart,
				});
		}
	}

	return Chunk;
}

/** Indices of the placements of one eraser container, grouped by the primitive they erase */
struct FEraserGroups
{
	template<typename InErasersType>
	FEraserGroups(const InErasersType& InErasers, const TMap<FGuid, int32>& InPrimitiveIndices, int32 InPrimitiveCount)
		: Ids(InErasers.GetDescs().GetIds())
		, EraserIndices(InErasers.GetPlacements().GetEraserIndices())
	{
		const TConstArrayView<FGuid> PlacementPrimitiveIds = InErasers.GetPlacements().GetPrimitiveIds();

		// An empty Starts gives every primitive no placements
		if (PlacementPrimitiveIds.IsEmpty())
		{
			return;
		}

		// Primitive of each placement, or INDEX_NONE for a placement whose primitive the scene no longer has or whose eraser index is out of range
		TArray<int32> PlacementPrimitives;
		PlacementPrimitives.SetNum(PlacementPrimitiveIds.Num());

		// Counts the placements of each primitive before turning the counts into where each primitive's placements start
		Starts.SetNumZeroed(InPrimitiveCount);

		for (int32 PlacementIndex = 0; PlacementIndex < PlacementPrimitiveIds.Num(); ++PlacementIndex)
		{
			const int32* const PrimitiveIndex = Ids.IsValidIndex(EraserIndices[PlacementIndex]) ? InPrimitiveIndices.Find(PlacementPrimitiveIds[PlacementIndex]) : nullptr;
			PlacementPrimitives[PlacementIndex] = PrimitiveIndex ? *PrimitiveIndex : INDEX_NONE;

			if (PrimitiveIndex)
			{
				++Starts[*PrimitiveIndex];
			}
		}

		int32 GroupedPlacementCount = 0;
		for (int32& Start : Starts)
		{
			const int32 PlacementCount = Start;
			Start = GroupedPlacementCount;
			GroupedPlacementCount += PlacementCount;
		}

		Indices.SetNum(GroupedPlacementCount);

		TArray<int32> NextPlacementSlots = Starts;
		for (int32 PlacementIndex = 0; PlacementIndex < PlacementPrimitives.Num(); ++PlacementIndex)
		{
			if (PlacementPrimitives[PlacementIndex] != INDEX_NONE)
			{
				Indices[NextPlacementSlots[PlacementPrimitives[PlacementIndex]]++] = PlacementIndex;
			}
		}
	}

	/** Gets the indices of the placements of the primitive at the given index, in the order they were made */
	TConstArrayView<int32> GetIndices(int32 InPrimitiveIndex) const
	{
		return GetSlicedViewSafe(TConstArrayView<int32>(Indices), Starts, InPrimitiveIndex);
	}

	/** Gets the number of placements of the primitive at the given index and the eraser id of the last one */
	FGeometryEraserCount Count(int32 InPrimitiveIndex) const
	{
		const TConstArrayView<int32> PrimitiveIndices = GetIndices(InPrimitiveIndex);
		return FGeometryEraserCount
			{
				.Num = PrimitiveIndices.Num(),
				.LastId = PrimitiveIndices.IsEmpty() ? FGuid() : GetEraserId(PrimitiveIndices.Last()),
			};
	}

	/** Returns whether the placements of the primitive at the given index start with the given earlier ones, and gets the placements after them */
	bool GetNewIndices(int32 InPrimitiveIndex, const FGeometryEraserCount& InEarlier, TConstArrayView<int32>& OutNewIndices) const
	{
		const TConstArrayView<int32> PrimitiveIndices = GetIndices(InPrimitiveIndex);
		if (InEarlier.Num < 0 || InEarlier.Num > PrimitiveIndices.Num())
		{
			return false;
		}

		if (InEarlier.Num > 0 && GetEraserId(PrimitiveIndices[InEarlier.Num - 1]) != InEarlier.LastId)
		{
			return false;
		}

		OutNewIndices = PrimitiveIndices.RightChop(InEarlier.Num);
		return true;
	}

	/** Gets the id of the eraser of the placement at the given index */
	const FGuid& GetEraserId(int32 InPlacementIndex) const
	{
		return Ids[EraserIndices[InPlacementIndex]];
	}

	/** Id of each eraser of the eraser container */
	TConstArrayView<FGuid> Ids;

	/** Index of the eraser of each placement of the eraser container */
	TConstArrayView<int32> EraserIndices;

	/** Indices of the placements of the eraser container, grouped by primitive */
	TArray<int32> Indices;

	/** Start in Indices of the placements of each primitive */
	TArray<int32> Starts;
};

/** Placements of each eraser container, grouped by the primitive they erase */
struct FSceneEraserGroups
{
	FSceneEraserGroups(const FDoodleErasers& InErasers, const TMap<FGuid, int32>& InPrimitiveIndices, int32 InPrimitiveCount)
		: Lines(InErasers.Lines, InPrimitiveIndices, InPrimitiveCount)
		, FreeLines(InErasers.FreeLines, InPrimitiveIndices, InPrimitiveCount)
		, Lassos(InErasers.Lassos, InPrimitiveIndices, InPrimitiveCount)
		, Ellipses(InErasers.Ellipses, InPrimitiveIndices, InPrimitiveCount)
		, Rectangles(InErasers.Rectangles, InPrimitiveIndices, InPrimitiveCount)
		, Triangles(InErasers.Triangles, InPrimitiveIndices, InPrimitiveCount)
	{
	}

	/** Gets the placements of the primitive at the given index */
	FPrimitiveEraserIndices GetIndices(int32 InPrimitiveIndex) const
	{
		return FPrimitiveEraserIndices
			{
				.Lines = Lines.GetIndices(InPrimitiveIndex),
				.FreeLines = FreeLines.GetIndices(InPrimitiveIndex),
				.Lassos = Lassos.GetIndices(InPrimitiveIndex),
				.Ellipses = Ellipses.GetIndices(InPrimitiveIndex),
				.Rectangles = Rectangles.GetIndices(InPrimitiveIndex),
				.Triangles = Triangles.GetIndices(InPrimitiveIndex),
			};
	}

	/** Gets the number of placements of the primitive at the given index in each eraser container, and the eraser id of the last one */
	FGeometryEraserCounts Count(int32 InPrimitiveIndex) const
	{
		return FGeometryEraserCounts
			{
				.Lines = Lines.Count(InPrimitiveIndex),
				.FreeLines = FreeLines.Count(InPrimitiveIndex),
				.Lassos = Lassos.Count(InPrimitiveIndex),
				.Ellipses = Ellipses.Count(InPrimitiveIndex),
				.Rectangles = Rectangles.Count(InPrimitiveIndex),
				.Triangles = Triangles.Count(InPrimitiveIndex),
			};
	}

	/** Returns whether the placements of the primitive at the given index in each eraser container start with the given earlier ones, and gets the placements after them */
	bool GetNewIndices(int32 InPrimitiveIndex, const FGeometryEraserCounts& InEarlier, FPrimitiveEraserIndices& OutNewIndices) const
	{
		return Lines.GetNewIndices(InPrimitiveIndex, InEarlier.Lines, OutNewIndices.Lines)
			&& FreeLines.GetNewIndices(InPrimitiveIndex, InEarlier.FreeLines, OutNewIndices.FreeLines)
			&& Lassos.GetNewIndices(InPrimitiveIndex, InEarlier.Lassos, OutNewIndices.Lassos)
			&& Ellipses.GetNewIndices(InPrimitiveIndex, InEarlier.Ellipses, OutNewIndices.Ellipses)
			&& Rectangles.GetNewIndices(InPrimitiveIndex, InEarlier.Rectangles, OutNewIndices.Rectangles)
			&& Triangles.GetNewIndices(InPrimitiveIndex, InEarlier.Triangles, OutNewIndices.Triangles);
	}

	FEraserGroups Lines;
	FEraserGroups FreeLines;
	FEraserGroups Lassos;
	FEraserGroups Ellipses;
	FEraserGroups Rectangles;
	FEraserGroups Triangles;
};

} // Anonymous namespace
} // Private

FGeometrySize GetSceneGeometrySize(const FDoodleScene& InScene, const FGeometryOptions& InOptions)
{
	FGeometrySize GeometrySize;
	GeometrySize.Accumulate(GetGeometrySize(InScene.Lines, InOptions));
	GeometrySize.Accumulate(GetGeometrySize(InScene.FreeLines, InOptions));
	GeometrySize.Accumulate(GetGeometrySize(InScene.Lassos, InOptions));
	GeometrySize.Accumulate(GetGeometrySize(InScene.Ellipses, InOptions));
	GeometrySize.Accumulate(GetGeometrySize(InScene.Rectangles, InOptions));
	GeometrySize.Accumulate(GetGeometrySize(InScene.Triangles, InOptions));
	GeometrySize.Accumulate(GetGeometrySize(InScene.Arrows, InOptions));
	return GeometrySize;
}

void GatherGeometryScenePrimitives(FGeometryPrimitives& OutPrimitives, const FDoodleScene& InScene)
{
	const int32 PrimitiveCount = GetPrimitiveCount(InScene);

	OutPrimitives.Indices.Reset(PrimitiveCount);
	OutPrimitives.Ids.Reset(PrimitiveCount);
	OutPrimitives.DrawOrders.Reset(PrimitiveCount);
	OutPrimitives.Types.Reset(PrimitiveCount);

	Private::FPrimitiveRuns Runs;

	static_assert(static_cast<uint32>(EGeometryPrimitiveType::MAX) == 7, "Add the new primitive type below");
	Private::AddPrimitives<&FDoodleScene::Lines>     (OutPrimitives, Runs, EGeometryPrimitiveType::Lines     , InScene);
	Private::AddPrimitives<&FDoodleScene::FreeLines> (OutPrimitives, Runs, EGeometryPrimitiveType::FreeLines , InScene);
	Private::AddPrimitives<&FDoodleScene::Lassos>    (OutPrimitives, Runs, EGeometryPrimitiveType::Lassos    , InScene);
	Private::AddPrimitives<&FDoodleScene::Ellipses>  (OutPrimitives, Runs, EGeometryPrimitiveType::Ellipses  , InScene);
	Private::AddPrimitives<&FDoodleScene::Rectangles>(OutPrimitives, Runs, EGeometryPrimitiveType::Rectangles, InScene);
	Private::AddPrimitives<&FDoodleScene::Triangles> (OutPrimitives, Runs, EGeometryPrimitiveType::Triangles , InScene);
	Private::AddPrimitives<&FDoodleScene::Arrows>    (OutPrimitives, Runs, EGeometryPrimitiveType::Arrows    , InScene);

	// Merges the runs into draw order. Among equal draw orders, the run added first goes first.
	while (!Runs.IsEmpty())
	{
		int32 RunIndex = 0;
		for (int32 Index = 1; Index < Runs.Num(); ++Index)
		{
			if (Runs[Index].GetNextDrawOrder() < Runs[RunIndex].GetNextDrawOrder())
			{
				RunIndex = Index;
			}
		}

		Private::FPrimitiveRun& Run = Runs[RunIndex];
		const int32 SourceIndex = Run.GetSourceIndex(Run.Next++);

		OutPrimitives.Indices.Add(SourceIndex);
		OutPrimitives.Ids.Add(Run.Ids[SourceIndex]);
		OutPrimitives.DrawOrders.Add(Run.DrawOrders[SourceIndex]);
		OutPrimitives.Types.Add(Run.Type);

		if (Run.IsDone())
		{
			Runs.RemoveAt(RunIndex);
		}
	}
}

void BuildGeometryScene(FGeometryScene& OutGeometryScene, const FGeometryPrimitives& InPrimitives, const FDoodleScene& InScene, const FGeometryOptions& InOptions)
{
	FGeometryCache Cache;
	BuildGeometryScene(OutGeometryScene, Cache, InPrimitives, InScene, InOptions);
}

void BuildGeometryScene(FGeometryScene& OutGeometryScene, FGeometryCache& InOutCache, const FGeometryPrimitives& InPrimitives, const FDoodleScene& InScene, const FGeometryOptions& InOptions)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UE::Doodle::BuildGeometryScene);

	const int32 PrimitiveCount = InPrimitives.Num();

	if (!ensure(InPrimitives.Ids.Num() == PrimitiveCount && InPrimitives.Types.Num() == PrimitiveCount))
	{
		return;
	}

	// Options was changed. Invalidate the entire geometry cache.
	if (!InOutCache.Options.Equals(InOptions))
	{
		InOutCache.Ids.Reset();
		InOutCache.Entries.Reset();
		InOutCache.Chunks.Reset();
		InOutCache.Options = InOptions;
	}

	// Anything the scene no longer draws is never looked up below, and goes away with the previous entries
	const TArray<FGuid> PreviousIds = MoveTemp(InOutCache.Ids);
	TArray<FGeometryPrimitiveCache> PreviousEntries = MoveTemp(InOutCache.Entries);

	InOutCache.Ids = InPrimitives.Ids;

	TArray<int32> PreviousIndices;
	Private::FindPreviousIndices(PreviousIds, InPrimitives.Ids, PreviousIndices);

	TArray<uint32> GeometryHashes;
	GeometryHashes.SetNum(PrimitiveCount);

	TArray<FVertexColors> PrimitiveColors;
	PrimitiveColors.SetNum(PrimitiveCount);

	// Balanced ParallelFor as Hashing functions should be relatively fast and have roughly similar computation times.
	// The colors are read here too, so that the single-threaded loops below don't read them.
	ParallelFor(TEXT("UE::Doodle::ReadPrimitiveHashesAndColors"), PrimitiveCount, /*MinBatchSize*/32,
		[&GeometryHashes, &PrimitiveColors, &InPrimitives, &InScene](int32 InPrimitiveIndex)
		{
			const int32 SourceIndex = InPrimitives.Indices[InPrimitiveIndex];
			GeometryHashes[InPrimitiveIndex] = Invoke(InPrimitives.GetHashGeometryFunction(InPrimitiveIndex), InScene, SourceIndex);
			PrimitiveColors[InPrimitiveIndex] = Invoke(InPrimitives.GetVertexColorsFunction(InPrimitiveIndex), InScene, SourceIndex);
		});

	// Only primitives whose geometry is unchanged keep a previous entry to reuse
	TArray<int32> RebuildIndices;
	RebuildIndices.Reserve(PrimitiveCount);

	for (int32 PrimitiveIndex = 0; PrimitiveIndex < PrimitiveCount; ++PrimitiveIndex)
	{
		int32& PreviousIndex = PreviousIndices[PrimitiveIndex];
		if (PreviousIndex == INDEX_NONE || PreviousEntries[PreviousIndex].GeometryHash != GeometryHashes[PrimitiveIndex])
		{
			PreviousIndex = INDEX_NONE;
			RebuildIndices.Add(PrimitiveIndex);
		}
	}

	TArray<FGeometryPrimitiveMesh> RebuiltMeshes;
	RebuiltMeshes.SetNum(RebuildIndices.Num());

	// Rebuild Geometry Scene in parallel. Unbalanced as geometry builds have highly variable computation times.
	ParallelFor(TEXT("UE::Doodle::BuildGeometryPrimitives"), RebuildIndices.Num(), /*MinBatchSize*/1,
		[&RebuiltMeshes, &RebuildIndices, &InPrimitives, &InScene, &InOptions](int32 InRebuildIndex)
		{
			const int32 PrimitiveIndex = RebuildIndices[InRebuildIndex];
			const int32 SourceIndex = InPrimitives.Indices[PrimitiveIndex];
			Private::BuildPrimitiveGeometry(RebuiltMeshes[InRebuildIndex], InPrimitives.GetBuildGeometryFunction(PrimitiveIndex), InScene, SourceIndex, InOptions);
		}
		, EParallelForFlags::Unbalanced);

	InOutCache.Entries.Reserve(PrimitiveCount);

	int32 RebuiltIndex = 0;
	for (int32 PrimitiveIndex = 0; PrimitiveIndex < PrimitiveCount; ++PrimitiveIndex)
	{
		const int32 PreviousIndex = PreviousIndices[PrimitiveIndex];
		if (PreviousIndex != INDEX_NONE)
		{
			InOutCache.Entries.Add(MoveTemp(PreviousEntries[PreviousIndex]));
		}
		else
		{
			InOutCache.Entries.Emplace(GeometryHashes[PrimitiveIndex], MoveTemp(RebuiltMeshes[RebuiltIndex++]));
		}
	}

	const Private::FChunkPrimitives ChunkPrimitives
		{
			.Ids = InPrimitives.Ids,
			.GeometryHashes = GeometryHashes,
			.Colors = PrimitiveColors,
			.Entries = InOutCache.Entries,
		};

	TArray<Private::FChunkDefinition> ChunkDefinitions = Private::DefineChunks(InOutCache.Chunks, ChunkPrimitives);

	// Chunks differ a lot in size, so the work is unbalanced
	ParallelFor(TEXT("UE::Doodle::BuildGeometrySceneChunks"), ChunkDefinitions.Num(), /*MinBatchSize*/1,
		[&ChunkDefinitions, &ChunkPrimitives](int32 InChunkIndex)
		{
			Private::FChunkDefinition& Definition = ChunkDefinitions[InChunkIndex];
			if (!Definition.Chunk.IsValid())
			{
				Definition.Chunk = Private::BuildChunk(Definition, ChunkPrimitives);
			}
		}
		, EParallelForFlags::Unbalanced);

	OutGeometryScene.Chunks.Reset(ChunkDefinitions.Num());
	OutGeometryScene.ChunkPrimitiveStarts.Reset(ChunkDefinitions.Num());
	OutGeometryScene.PrimitiveCount = PrimitiveCount;
	OutGeometryScene.VertexCount = 0;
	OutGeometryScene.TriangleCount = 0;

	for (Private::FChunkDefinition& Definition : ChunkDefinitions)
	{
		const TSharedRef<const FGeometrySceneChunk> Chunk = MoveTemp(Definition.Chunk).ToSharedRef();
		OutGeometryScene.ChunkPrimitiveStarts.Add(Definition.PrimitiveStart);
		OutGeometryScene.VertexCount += Chunk->Vertices.Num();
		OutGeometryScene.TriangleCount += Chunk->Triangles.Num();
		OutGeometryScene.Chunks.Add(Chunk);
	}

	InOutCache.Chunks = OutGeometryScene.Chunks;
}

void BuildGeometrySceneErase(FGeometrySceneErase& OutErase, FGeometryCache& InOutCache, const FGeometryPrimitives& InPrimitives, const FDoodleScene& InScene)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UE::Doodle::BuildGeometrySceneErase);

	OutErase = FGeometrySceneErase();

	const int32 PrimitiveCount = InPrimitives.Num();
	if (!ensure(InPrimitives.Ids.Num() == PrimitiveCount && InOutCache.Entries.Num() == PrimitiveCount))
	{
		return;
	}

	// Without erasers nothing is erased, and no entry holds erase data that needs clearing
	if (InScene.Erasers.Num() == 0 && !InOutCache.bHasEraseData)
	{
		return;
	}

	// The scene keeps the placements in the order they were made rather than by primitive, so they are grouped by primitive first
	TMap<FGuid, int32> PrimitiveIndices;
	PrimitiveIndices.Reserve(PrimitiveCount);
	for (int32 PrimitiveIndex = 0; PrimitiveIndex < PrimitiveCount; ++PrimitiveIndex)
	{
		PrimitiveIndices.Add(InPrimitives.Ids[PrimitiveIndex], PrimitiveIndex);
	}

	const Private::FSceneEraserGroups EraserGroups(InScene.Erasers, PrimitiveIndices, PrimitiveCount);

	// A primitive's placements are only added or removed at the end of each eraser container, and all the erasers of one drag share a new id.
	// The number of placements in each eraser container and the eraser id of the last one then show whether they changed. A rebuilt entry has no erase data, so it is built again too.
	TArray<int32> RebuildIndices;
	RebuildIndices.Reserve(PrimitiveCount);
	for (int32 PrimitiveIndex = 0; PrimitiveIndex < PrimitiveCount; ++PrimitiveIndex)
	{
		if (InOutCache.Entries[PrimitiveIndex].EraseEraserCounts != EraserGroups.Count(PrimitiveIndex))
		{
			RebuildIndices.Add(PrimitiveIndex);
		}
	}

	// If a primitive has erase data and all the placements it was built from are still in place, only the new placements are added to it. Other primitives are built from all their placements.
	TArray<FPrimitiveEraserIndices> NewErasers;
	NewErasers.SetNum(RebuildIndices.Num());
	TBitArray<> IsOnlyAdded(false, RebuildIndices.Num());
	for (int32 RebuildIndex = 0; RebuildIndex < RebuildIndices.Num(); ++RebuildIndex)
	{
		const int32 PrimitiveIndex = RebuildIndices[RebuildIndex];
		const FGeometryPrimitiveCache& Entry = InOutCache.Entries[PrimitiveIndex];
		IsOnlyAdded[RebuildIndex] = Entry.Erase.IsValid() && EraserGroups.GetNewIndices(PrimitiveIndex, Entry.EraseEraserCounts, NewErasers[RebuildIndex]);
		if (!IsOnlyAdded[RebuildIndex])
		{
			NewErasers[RebuildIndex] = EraserGroups.GetIndices(PrimitiveIndex);
		}
	}

	// Each eraser's shape is built once for all the primitives it is placed on
	FSharedEraserMeshes SharedMeshes;
	BuildSharedEraserMeshes(SharedMeshes, InScene.Erasers, NewErasers);

	ParallelFor(TEXT("UE::Doodle::BuildGeometrySceneErase"), RebuildIndices.Num(), /*MinBatchSize*/1,
		[&InOutCache, &RebuildIndices, &InScene, &EraserGroups, &NewErasers, &IsOnlyAdded, &SharedMeshes](int32 InRebuildIndex)
		{
			const int32 PrimitiveIndex = RebuildIndices[InRebuildIndex];
			FGeometryPrimitiveCache& Entry = InOutCache.Entries[PrimitiveIndex];
			const bool bOnlyAdded = IsOnlyAdded[InRebuildIndex];

			Entry.EraseEraserCounts = EraserGroups.Count(PrimitiveIndex);

			// Built as new data, as drawing may still read the old data
			const TSharedPtr<const FGeometryPrimitiveErase> Earlier = bOnlyAdded ? Entry.Erase : nullptr;
			Entry.Erase = BuildPrimitiveErase(Entry.Mesh.Bounds, InScene.Erasers, EraserGroups.GetIndices(PrimitiveIndex), SharedMeshes, Earlier, NewErasers[InRebuildIndex]);

			// Adding erasers only erases more, so geometry that was all erased stays so
			const bool bSameState = bOnlyAdded && (Entry.Erase == Earlier || Entry.EraseState == EGeometryEraseState::Erased);
			if (!bSameState)
			{
				Private::UpdateEraseStates(Entry, Earlier.Get());
			}
		}
		, EParallelForFlags::Unbalanced);

	// The primitives share their erase data with the cache, so no data is copied
	OutErase.Primitives.Reserve(PrimitiveCount);
	OutErase.PrimitiveEraseStates.Reserve(PrimitiveCount);
	bool bHasEraseData = false;
	for (const FGeometryPrimitiveCache& Entry : InOutCache.Entries)
	{
		OutErase.Primitives.Add(Entry.Erase);
		OutErase.PrimitiveEraseStates.Add(Entry.EraseState);
		bHasEraseData |= Entry.Erase.IsValid();
	}
	InOutCache.bHasEraseData = bHasEraseData;

	// Matches the early return above, so that a scene with nothing erased always gives the same result
	if (!bHasEraseData)
	{
		OutErase = FGeometrySceneErase();
	}
}

void ResetGeometryCacheErase(FGeometryCache& InOutCache)
{
	for (FGeometryPrimitiveCache& Entry : InOutCache.Entries)
	{
		// No eraser count matches this, so every entry is built again
		Entry.EraseEraserCounts.FreeLines.Num = INDEX_NONE;
	}
}

bool IsErased(const FGeometrySceneErase& InErase, int32 InPrimitiveIndex, FVector2f InPoint)
{
	const FGeometryPrimitiveErase* const Erase = Private::GetPrimitiveErase(InErase, InPrimitiveIndex);
	return Erase && IsPointErased(*Erase, InPoint);
}

float GetEraseVisibility(const FGeometrySceneErase& InErase, int32 InPrimitiveIndex, FVector2f InPoint)
{
	const FGeometryPrimitiveErase* const Erase = Private::GetPrimitiveErase(InErase, InPrimitiveIndex);
	if (!Erase)
	{
		return 1.f;
	}
	return IsPointErased(*Erase, InPoint) ? 0.f : GetPointVisibility(*Erase, InPoint);
}

void PlaceGeometryScenePrimitives(FGeometryScenePlacement& OutPlacement, const FGeometryScene& InGeometryScene, const FGeometryPrimitives& InPrimitives, const FDoodleScene& InScene)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UE::Doodle::PlaceGeometryScenePrimitives);

	const int32 PrimitiveCount = InPrimitives.Num();

	OutPlacement.PrimitiveTransforms.Reset();
	OutPlacement.PrimitiveBoundingBoxes.Reset();

	if (!ensure(InGeometryScene.PrimitiveCount == PrimitiveCount))
	{
		return;
	}

	TStaticArray<const FDoodleSceneTransforms*, static_cast<uint32>(EGeometryPrimitiveType::MAX)> SceneTransforms{};
	for (int32 TypeIndex = 0; TypeIndex < SceneTransforms.Num(); ++TypeIndex)
	{
		if (const FGeometryPrimitives::FGetSceneTransforms GetSceneTransforms = InPrimitives.GetSceneTransformsFunctions[TypeIndex])
		{
			SceneTransforms[TypeIndex] = &GetSceneTransforms(InScene);
		}
	}

	OutPlacement.PrimitiveTransforms.SetNum(PrimitiveCount);
	OutPlacement.PrimitiveBoundingBoxes.SetNum(PrimitiveCount);

	// Each chunk writes only the placement of its own primitives
	ParallelFor(InGeometryScene.Chunks.Num(),
		[&OutPlacement, &InGeometryScene, &InPrimitives, &SceneTransforms](int32 InChunkIndex)
		{
			const FGeometrySceneChunk& Chunk = *InGeometryScene.Chunks[InChunkIndex];
			const int32 PrimitiveStart = InGeometryScene.ChunkPrimitiveStarts[InChunkIndex];

			for (int32 ChunkPrimitiveIndex = 0; ChunkPrimitiveIndex < Chunk.Num(); ++ChunkPrimitiveIndex)
			{
				const int32 PrimitiveIndex = PrimitiveStart + ChunkPrimitiveIndex;
				const FDoodleSceneTransforms& TypeSceneTransforms = *SceneTransforms[static_cast<uint32>(InPrimitives.Types[PrimitiveIndex])];
				const FPrimitiveSceneTransform SceneTransform = TypeSceneTransforms.GetSceneTransform(InPrimitives.Indices[PrimitiveIndex]);

				OutPlacement.PrimitiveTransforms[PrimitiveIndex] = SceneTransform.ToTransform2f();
				OutPlacement.PrimitiveBoundingBoxes[PrimitiveIndex] = SceneTransform.TransformBox(Chunk.PrimitiveBounds[ChunkPrimitiveIndex]);
			}
		});
}

void ForEachOverlappingPrimitive(const FGeometryScene& InGeometryScene, const FGeometrySceneErase& InErase, const FGeometryScenePlacement& InPlacement, const FGeometryPrimitives& InPrimitives, const FBox2f& InBox, TFunctionRef<bool(const FGuid&)> InFunc, const FGeometryOverlapOptions& InOptions)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UE::Doodle::ForEachOverlappingPrimitive);

	if (!InBox.bIsValid)
	{
		return;
	}

	const TConstArrayView<FBox2f> BoundingBoxes = InPlacement.PrimitiveBoundingBoxes;
	const TConstArrayView<FTransform2f> Transforms = InPlacement.PrimitiveTransforms;

	// BoundingBoxes, Transforms, the scene's primitives and Ids should have matching count (as each index corresponds to a primitive)
	if (!ensure(BoundingBoxes.Num() == InPrimitives.Ids.Num() && Transforms.Num() == InPrimitives.Ids.Num() && InGeometryScene.PrimitiveCount == InPrimitives.Ids.Num()))
	{
		return;
	}

	UE::Geometry::FIntrTriangle2AxisAlignedBox2f Intersection;
	Intersection.SetBox(UE::Geometry::FAxisAlignedBox2f(InBox));
	Intersection.SetTriangleOriented(false);

	for (int32 PrimitiveIndex = BoundingBoxes.Num() - 1; PrimitiveIndex >= 0; --PrimitiveIndex)
	{
		// Skip primitives whose bounding box is invalid or outside the given test box
		const FBox2f& BoundingBox = BoundingBoxes[PrimitiveIndex];
		if (!BoundingBox.bIsValid || !BoundingBox.Intersect(InBox))
		{
			continue;
		}

		const FTransform2f& Transform = Transforms[PrimitiveIndex];
		const int32 ChunkIndex = InGeometryScene.FindChunk(PrimitiveIndex);
		const FGeometrySceneChunk& Chunk = *InGeometryScene.Chunks[ChunkIndex];
		const TConstArrayView<FGeometryPrimitiveMesh::FTriangle> Triangles = Chunk.GetPrimitiveTriangles(PrimitiveIndex - InGeometryScene.ChunkPrimitiveStarts[ChunkIndex]);
		if (Triangles.IsEmpty())
		{
			continue;
		}

		// Only a primitive with geometry in the asked state can overlap the box with it
		const EGeometryEraseState PrimitiveState = InErase.PrimitiveEraseStates.IsValidIndex(PrimitiveIndex) ? InErase.PrimitiveEraseStates[PrimitiveIndex] : EGeometryEraseState::Shown;
		if (!Private::HasEraseState(PrimitiveState, InOptions.EraseState))
		{
			continue;
		}

		// A box around all of the primitive overlaps all of its geometry
		if (InBox.IsInside(BoundingBox))
		{
			if (!InFunc(InPrimitives.Ids[PrimitiveIndex]))
			{
				return;
			}
			continue;
		}

		// Unless the primitive is both shown and erased and only one is asked for, any overlap of its geometry counts
		const EGeometryEraseState TriangleState = PrimitiveState == EGeometryEraseState::Any ? InOptions.EraseState : EGeometryEraseState::Any;
		const FTransform2f InverseTransform = Transform.Inverse();
		const FBox2f LocalBox = Private::TransformBox(InverseTransform, InBox);

		// The erase data under the box can show that nothing there is in the asked state. Then no triangle needs testing.
		if (TriangleState != EGeometryEraseState::Any && !Private::DoesBoxHaveEraseState(InErase, PrimitiveIndex, LocalBox, TriangleState))
		{
			continue;
		}

		for (const FGeometryPrimitiveMesh::FTriangle& Triangle : Triangles)
		{
			const FVector2f& VertexA = Chunk.Vertices[Triangle.A];
			const FVector2f& VertexB = Chunk.Vertices[Triangle.B];
			const FVector2f& VertexC = Chunk.Vertices[Triangle.C];

			// Most triangles of a large primitive are far from the box. This is the cheapest way to skip them.
			if (FMath::Max3(VertexA.X, VertexB.X, VertexC.X) < LocalBox.Min.X || FMath::Min3(VertexA.X, VertexB.X, VertexC.X) > LocalBox.Max.X
				|| FMath::Max3(VertexA.Y, VertexB.Y, VertexC.Y) < LocalBox.Min.Y || FMath::Min3(VertexA.Y, VertexB.Y, VertexC.Y) > LocalBox.Max.Y)
			{
				continue;
			}

			const UE::Geometry::FTriangle2f PlacedTriangle(Transform.TransformPoint(VertexA), Transform.TransformPoint(VertexB), Transform.TransformPoint(VertexC));
			Intersection.SetTriangle(PlacedTriangle);

			if (Intersection.Test() && Private::DoesTriangleHaveEraseState(InErase, PrimitiveIndex, PlacedTriangle, InBox, InverseTransform, TriangleState))
			{
				if (!InFunc(InPrimitives.Ids[PrimitiveIndex]))
				{
					return;
				}
				break; // found one overlapping triangle. Move to the next primitive
			}
		}
	}
}

} // UE::Doodle
