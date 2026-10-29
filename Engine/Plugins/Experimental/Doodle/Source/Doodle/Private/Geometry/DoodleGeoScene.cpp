// Copyright Epic Games, Inc. All Rights Reserved.

#include "Geometry/DoodleGeoScene.h"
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
#include "Misc/Zip.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Templates/Function.h"
#include "Templates/TypeHash.h"
#include "Templates/UnrealTemplate.h"

namespace UE::Doodle
{
namespace Private
{
namespace
{

/** Builds one primitive's geometry into a cache entry, indexed from zero rather than from where it lands in a scene */
void BuildPrimitiveGeometry(FGeometryPrimitiveCache& OutEntry, FGeometryPrimitives::FBuildGeometry InBuildGeometry, const FDoodleScene& InScene, int32 InPrimitiveIndex, const FGeometryOptions& InOptions)
{
	OutEntry.Vertices.Reset();
	OutEntry.Triangles.Reset();

	// A single boundary splits the vertices while there are only two groups. A third would need a start of its own.
	static_assert(static_cast<uint8>(EVertexGroup::MAX) == 2, "FGeometryPrimitiveCache::FillVertexStart only splits a Stroke run from a Fill run");

	EVertexGroup CurrentGroup = EVertexGroup::Stroke;
	int32 FillVertexStart = INDEX_NONE;

	auto AddVertex = [&OutEntry](FVector2f InPoint)->int32
		{
			return OutEntry.Vertices.Add(InPoint);
		};

	auto SetVertexGroup = [&OutEntry, &CurrentGroup, &FillVertexStart](EVertexGroup InGroup)
		{
			if (!ensureMsgf(InGroup >= CurrentGroup && InGroup < EVertexGroup::MAX, TEXT("Primitive wrongly went back to an earlier vertex group. Fix it so that groups are selected in EVertexGroup order. See FGeometryBuilder::SetVertexGroup.")))
			{
				return;
			}

			CurrentGroup = InGroup;
			if (InGroup == EVertexGroup::Fill && FillVertexStart == INDEX_NONE)
			{
				FillVertexStart = OutEntry.Vertices.Num();
			}
		};

	auto AddTriangle = [&OutEntry](int32 Index0, int32 Index1, int32 Index2)
		{
			OutEntry.Triangles.Add(FGeometryScene::FTriangle
				{
					.A = Index0,
					.B = Index1,
					.C = Index2,
				});
		};

	const FGeometryBuilder GeometryBuilder
		{
			.AddVertex = AddVertex,
			.SetVertexGroup = SetVertexGroup,
			.AddTriangle = AddTriangle,
		};

	Invoke(InBuildGeometry, GeometryBuilder, InScene, InPrimitiveIndex, InOptions);
	OutEntry.FillVertexStart = FillVertexStart == INDEX_NONE ? OutEntry.Vertices.Num() : FillVertexStart; //-V547
	OutEntry.Vertices.Shrink();
	OutEntry.Triangles.Shrink();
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
 * Shown parts are found exactly. A part in a cell that lists segments counts as having erased parts.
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

	// The cell lists segments, so the piece can have erased parts. That is enough, as it only decides whether drawing and hit tests check the erase data.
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
 * Shown parts are found exactly. A part in a cell that lists segments counts as having erased parts.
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
			// An erased cell shows nothing. A cell that lists segments can have both states.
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
		for (const FGeometryScene::FTriangle& Triangle : InOutEntry.Triangles)
		{
			FConvexPolygon Polygon;
			for (const int32 VertexIndex : { Triangle.A, Triangle.B, Triangle.C })
			{
				Polygon.Add((InOutEntry.Vertices[VertexIndex] - Erase->Origin) / Erase->CellSize);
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

/**
 * Registers the geometry functions of one primitive type and appends every primitive that type holds.
 * @tparam InPrimitives the FDoodleScene member holding the primitives of this type. Picks the geometry function overloads the type uses.
 */
template<auto InPrimitives>
void AddPrimitives(FGeometryPrimitives& OutPrimitives, EGeometryPrimitiveType InType, const FDoodleScene& InScene)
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

	OutPrimitives.GetSceneTransformFunctions[TypeIndex] =
		[](const FDoodleScene& InScene, int32 InIndex)
		{
			return (InScene.*InPrimitives).GetSceneTransform(InIndex);
		};

	OutPrimitives.GetVertexColorsFunctions[TypeIndex] =
		[](const FDoodleScene& InScene, int32 InIndex)
		{
			return GetVertexColors(InScene.*InPrimitives, InIndex);
		};

	const FDoodlePrimitiveDescs& Descs = (InScene.*InPrimitives).GetDescs();
	OutPrimitives.DrawOrders.Append(Descs.GetDrawOrders());
	OutPrimitives.Ids.Append(Descs.GetPrimitiveIds());

	for (int32 PrimitiveIndex = 0; PrimitiveIndex < Descs.Num(); ++PrimitiveIndex)
	{
		OutPrimitives.Indices.Add(PrimitiveIndex);
		OutPrimitives.Types.Add(InType);
	}
}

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

	OutPrimitives.Indices.Empty(PrimitiveCount);
	OutPrimitives.Ids.Empty(PrimitiveCount);
	OutPrimitives.DrawOrders.Empty(PrimitiveCount);
	OutPrimitives.Types.Empty(PrimitiveCount);

	static_assert(static_cast<uint32>(EGeometryPrimitiveType::MAX) == 7, "Add the new primitive type below");
	Private::AddPrimitives<&FDoodleScene::Lines>     (OutPrimitives, EGeometryPrimitiveType::Lines     , InScene);
	Private::AddPrimitives<&FDoodleScene::FreeLines> (OutPrimitives, EGeometryPrimitiveType::FreeLines , InScene);
	Private::AddPrimitives<&FDoodleScene::Lassos>    (OutPrimitives, EGeometryPrimitiveType::Lassos    , InScene);
	Private::AddPrimitives<&FDoodleScene::Ellipses>  (OutPrimitives, EGeometryPrimitiveType::Ellipses  , InScene);
	Private::AddPrimitives<&FDoodleScene::Rectangles>(OutPrimitives, EGeometryPrimitiveType::Rectangles, InScene);
	Private::AddPrimitives<&FDoodleScene::Triangles> (OutPrimitives, EGeometryPrimitiveType::Triangles , InScene);
	Private::AddPrimitives<&FDoodleScene::Arrows>    (OutPrimitives, EGeometryPrimitiveType::Arrows    , InScene);

	TArray<int32> OriginalOrder;
	OriginalOrder.Reserve(PrimitiveCount);
	for (int32 Index = 0; Index < PrimitiveCount; ++Index)
	{
		OriginalOrder.Add(Index);
	}

	// Stable Sort Primitives SOA
	Algo::SortBy(UE::Zip(OutPrimitives.DrawOrders, OriginalOrder, OutPrimitives.Indices, OutPrimitives.Ids, OutPrimitives.Types),
		[](const auto& InZip)
		{
			// Form a subset tuple of only the elements used to sort (in order of sort priority).
			// Sort by DrawOrder then by OriginalOrder to keep sorting stable.
			return MakeTuple(InZip.template Get<0>(), InZip.template Get<1>());
		});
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
		InOutCache.Options = InOptions;
	}

	// Anything the scene no longer draws is never looked up below, and goes away with the previous entries
	const TArray<FGuid> PreviousIds = MoveTemp(InOutCache.Ids);
	TArray<FGeometryPrimitiveCache> PreviousEntries = MoveTemp(InOutCache.Entries);

	InOutCache.Ids = InPrimitives.Ids;
	InOutCache.Entries.SetNum(PrimitiveCount);

	TArray<int32> PreviousIndices;
	PreviousIndices.SetNum(PrimitiveCount);
	{
		int32 SearchStart = 0;
		for (int32 PrimitiveIndex = 0; PrimitiveIndex < PrimitiveCount; ++PrimitiveIndex)
		{
			PreviousIndices[PrimitiveIndex] = Private::FindIndexWithId(PreviousIds, InPrimitives.Ids[PrimitiveIndex], SearchStart);
		}
	}

	TArray<uint32> GeometryHashes;
	GeometryHashes.SetNum(PrimitiveCount);

	// Balanced ParallelFor as Hashing functions should be relatively fast and have roughly similar computation times
	ParallelFor(TEXT("UE::Doodle::HashGeometryScene"), PrimitiveCount, /*MinBatchSize*/32,
		[&GeometryHashes, &InPrimitives, &InScene](int32 InPrimitiveIndex)
		{
			const int32 SourceIndex = InPrimitives.Indices[InPrimitiveIndex];
			GeometryHashes[InPrimitiveIndex] = Invoke(InPrimitives.GetHashGeometryFunction(InPrimitiveIndex), InScene, SourceIndex);
		});

	TArray<int32> RebuildIndices;
	RebuildIndices.Reserve(PrimitiveCount);

	for (int32 PrimitiveIndex = 0; PrimitiveIndex < PrimitiveCount; ++PrimitiveIndex)
	{
		FGeometryPrimitiveCache& Entry = InOutCache.Entries[PrimitiveIndex];
		const uint32 GeometryHash = GeometryHashes[PrimitiveIndex];
		const int32 PreviousIndex = PreviousIndices[PrimitiveIndex];

		if (PreviousIndex != INDEX_NONE && PreviousEntries[PreviousIndex].GeometryHash == GeometryHash)
		{
			Entry = MoveTemp(PreviousEntries[PreviousIndex]);
		}
		else
		{
			Entry.GeometryHash = GeometryHash;
			RebuildIndices.Add(PrimitiveIndex);
		}
	}

	// Rebuild Geometry Scene in parallel. Unbalanced as geometry builds have highly variable computation times.
	ParallelFor(TEXT("UE::Doodle::BuildGeometryPrimitives"), RebuildIndices.Num(), /*MinBatchSize*/1,
		[&InOutCache, &RebuildIndices, &InPrimitives, &InScene, &InOptions](int32 InRebuildIndex)
		{
			const int32 PrimitiveIndex = RebuildIndices[InRebuildIndex];
			const int32 SourceIndex = InPrimitives.Indices[PrimitiveIndex];
			Private::BuildPrimitiveGeometry(InOutCache.Entries[PrimitiveIndex], InPrimitives.GetBuildGeometryFunction(PrimitiveIndex), InScene, SourceIndex, InOptions);
		}
		, EParallelForFlags::Unbalanced);

	int32 TotalVertexCount = 0;
	int32 TotalTriangleCount = 0;
	for (const FGeometryPrimitiveCache& Entry : InOutCache.Entries)
	{
		TotalVertexCount += Entry.Vertices.Num();
		TotalTriangleCount += Entry.Triangles.Num();
	}

	OutGeometryScene.Vertices.Reset(TotalVertexCount);
	OutGeometryScene.VertexColors.Reset(TotalVertexCount);
	OutGeometryScene.Triangles.Reset(TotalTriangleCount);
	OutGeometryScene.PrimitiveTriangleStarts.SetNum(PrimitiveCount, EAllowShrinking::Yes);
	OutGeometryScene.PrimitiveVertexStarts.SetNum(PrimitiveCount, EAllowShrinking::Yes);
	OutGeometryScene.PrimitiveLocalBoundingBoxes.SetNum(PrimitiveCount, EAllowShrinking::Yes);

	// Pass 1: Add the vertices to the geometry scene, resolving their group ranges and colors
	for (int32 PrimitiveIndex = 0; PrimitiveIndex < PrimitiveCount; ++PrimitiveIndex)
	{
		const FGeometryPrimitiveCache& Entry = InOutCache.Entries[PrimitiveIndex];
		const int32 VertexStart = OutGeometryScene.Vertices.Num();
		OutGeometryScene.PrimitiveVertexStarts[PrimitiveIndex] = VertexStart;

		const int32 SourceIndex = InPrimitives.Indices[PrimitiveIndex];

		OutGeometryScene.Vertices.Append(Entry.Vertices);

		// Vertex Groups
		{
			// An entry that was never built has no fill run rather than a fill run at INDEX_NONE.
			const int32 FillVertexStart = Entry.FillVertexStart == INDEX_NONE
				? Entry.Vertices.Num()
				: FMath::Clamp(Entry.FillVertexStart, 0, Entry.Vertices.Num());

			const FVertexColors VertexColors = Invoke(InPrimitives.GetVertexColorsFunction(PrimitiveIndex), InScene, SourceIndex);

			for (int32 VertexIndex = 0; VertexIndex < FillVertexStart; ++VertexIndex)
			{
				OutGeometryScene.VertexColors.Add(VertexColors.Stroke);
			}
			for (int32 VertexIndex = FillVertexStart; VertexIndex < Entry.Vertices.Num(); ++VertexIndex)
			{
				OutGeometryScene.VertexColors.Add(VertexColors.Fill);
			}
		}
	}

	// Pass 2: Build bounding boxes from the vertices
	int32 VertexOffset = 0;
	for (const auto& [Entry, BoundingBox] : UE::Zip(AsConst(InOutCache.Entries), OutGeometryScene.PrimitiveLocalBoundingBoxes))
	{
		BoundingBox = FBox2f(ForceInit);
		const int32 VertexEnd = VertexOffset + Entry.Vertices.Num();
		for (int32 VertexIndex = VertexOffset; VertexIndex < VertexEnd; ++VertexIndex)
		{
			BoundingBox += OutGeometryScene.Vertices[VertexIndex];
		}
		VertexOffset = VertexEnd;
	}

	// Pass 3: Append the triangles, offsetting their indices to where the primitive's vertices landed
	VertexOffset = 0;
	for (const auto& [Entry, TriangleStart] : UE::Zip(AsConst(InOutCache.Entries), OutGeometryScene.PrimitiveTriangleStarts))
	{
		TriangleStart = OutGeometryScene.Triangles.Num();
		for (const FGeometryScene::FTriangle& Triangle : Entry.Triangles)
		{
			OutGeometryScene.Triangles.Add(FGeometryScene::FTriangle
				{
					.A = Triangle.A + VertexOffset,
					.B = Triangle.B + VertexOffset,
					.C = Triangle.C + VertexOffset,
				});
		}
		VertexOffset += Entry.Vertices.Num();
	}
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

	// The scene keeps the erasers in the order they were made rather than by primitive, so they are grouped by primitive first
	TMap<FGuid, int32> PrimitiveIndices;
	PrimitiveIndices.Reserve(PrimitiveCount);
	for (int32 PrimitiveIndex = 0; PrimitiveIndex < PrimitiveCount; ++PrimitiveIndex)
	{
		PrimitiveIndices.Add(InPrimitives.Ids[PrimitiveIndex], PrimitiveIndex);
	}

	const TConstArrayView<FGuid> EraserPrimitiveIds = InScene.Erasers.GetPrimitiveIds();

	// Primitive of each eraser, or INDEX_NONE for an eraser of a primitive the scene no longer has
	TArray<int32> EraserPrimitives;
	EraserPrimitives.SetNum(EraserPrimitiveIds.Num());

	// Counts the erasers of each primitive before turning the counts into where each primitive's erasers start
	TArray<int32> PrimitiveEraserStarts;
	PrimitiveEraserStarts.SetNumZeroed(PrimitiveCount);

	for (int32 EraserIndex = 0; EraserIndex < EraserPrimitiveIds.Num(); ++EraserIndex)
	{
		const int32* const PrimitiveIndex = PrimitiveIndices.Find(EraserPrimitiveIds[EraserIndex]);
		EraserPrimitives[EraserIndex] = PrimitiveIndex ? *PrimitiveIndex : INDEX_NONE;

		if (PrimitiveIndex)
		{
			++PrimitiveEraserStarts[*PrimitiveIndex];
		}
	}

	int32 GroupedEraserCount = 0;
	for (int32& PrimitiveEraserStart : PrimitiveEraserStarts)
	{
		const int32 EraserCount = PrimitiveEraserStart;
		PrimitiveEraserStart = GroupedEraserCount;
		GroupedEraserCount += EraserCount;
	}

	TArray<int32> GroupedEraserIndices;
	GroupedEraserIndices.SetNum(GroupedEraserCount);

	TArray<int32> NextEraserSlots = PrimitiveEraserStarts;
	for (int32 EraserIndex = 0; EraserIndex < EraserPrimitives.Num(); ++EraserIndex)
	{
		if (EraserPrimitives[EraserIndex] != INDEX_NONE)
		{
			GroupedEraserIndices[NextEraserSlots[EraserPrimitives[EraserIndex]]++] = EraserIndex;
		}
	}

	auto GetEraserIndices = [&GroupedEraserIndices, &PrimitiveEraserStarts](int32 InPrimitiveIndex)->TConstArrayView<int32>
		{
			return GetSlicedViewSafe(TConstArrayView<int32>(GroupedEraserIndices), PrimitiveEraserStarts, InPrimitiveIndex);
		};

	// A primitive's erasers are only added or removed at the end, and each stroke has its own id.
	// So their number and the last one's id tell whether they changed. A rebuilt entry has no erase data, so it is built again too.
	const TConstArrayView<FGuid> EraserIds = InScene.Erasers.GetIds();
	TArray<int32> RebuildIndices;
	RebuildIndices.Reserve(PrimitiveCount);
	for (int32 PrimitiveIndex = 0; PrimitiveIndex < PrimitiveCount; ++PrimitiveIndex)
	{
		const TConstArrayView<int32> EraserIndices = GetEraserIndices(PrimitiveIndex);
		const FGuid LastEraserId = EraserIndices.IsEmpty() ? FGuid() : EraserIds[EraserIndices.Last()];
		const FGeometryPrimitiveCache& Entry = InOutCache.Entries[PrimitiveIndex];
		if (Entry.EraseEraserCount != EraserIndices.Num() || Entry.EraseLastEraserId != LastEraserId)
		{
			RebuildIndices.Add(PrimitiveIndex);
		}
	}

	ParallelFor(TEXT("UE::Doodle::BuildGeometrySceneErase"), RebuildIndices.Num(), /*MinBatchSize*/1,
		[&InOutCache, &RebuildIndices, &InScene, &EraserIds, &GetEraserIndices](int32 InRebuildIndex)
		{
			const int32 PrimitiveIndex = RebuildIndices[InRebuildIndex];
			FGeometryPrimitiveCache& Entry = InOutCache.Entries[PrimitiveIndex];
			const TConstArrayView<int32> EraserIndices = GetEraserIndices(PrimitiveIndex);

			// When the last eraser of the erase data is still in place, erasers were only added. Then only the new ones are added to the data.
			const int32 EarlierEraserCount = Entry.EraseEraserCount;
			const bool bOnlyAdded = EarlierEraserCount > 0
				&& EarlierEraserCount < EraserIndices.Num()
				&& EraserIds[EraserIndices[EarlierEraserCount - 1]] == Entry.EraseLastEraserId;

			Entry.EraseEraserCount = EraserIndices.Num();
			Entry.EraseLastEraserId = EraserIndices.IsEmpty() ? FGuid() : EraserIds[EraserIndices.Last()];

			FBox2f Bounds(ForceInit);
			for (const FVector2f& Vertex : Entry.Vertices)
			{
				Bounds += Vertex;
			}

			// Built as new data, as drawing may still read the old data
			const TSharedPtr<const FGeometryPrimitiveErase> Earlier = bOnlyAdded ? Entry.Erase : nullptr;
			Entry.Erase = BuildPrimitiveErase(Bounds, InScene.Erasers, EraserIndices, Earlier, bOnlyAdded ? EarlierEraserCount : 0);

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
	for (const FGeometryPrimitiveCache& Entry : InOutCache.Entries)
	{
		OutErase.Primitives.Add(Entry.Erase);
		OutErase.PrimitiveEraseStates.Add(Entry.EraseState);
	}
}

void ResetGeometryCacheErase(FGeometryCache& InOutCache)
{
	for (FGeometryPrimitiveCache& Entry : InOutCache.Entries)
	{
		// No eraser count matches this, so every entry is built again
		Entry.EraseEraserCount = INDEX_NONE;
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

	OutPlacement.PrimitiveTransforms.Reset(PrimitiveCount);
	OutPlacement.PrimitiveBoundingBoxes.Reset(PrimitiveCount);

	if (!ensure(InGeometryScene.PrimitiveLocalBoundingBoxes.Num() == PrimitiveCount))
	{
		return;
	}

	for (int32 PrimitiveIndex = 0; PrimitiveIndex < PrimitiveCount; ++PrimitiveIndex)
	{
		const int32 SourceIndex = InPrimitives.Indices[PrimitiveIndex];
		const FTransform2f Transform = Invoke(InPrimitives.GetSceneTransformFunction(PrimitiveIndex), InScene, SourceIndex).ToTransform2f();

		OutPlacement.PrimitiveTransforms.Add(Transform);
		OutPlacement.PrimitiveBoundingBoxes.Add(Private::TransformBox(Transform, InGeometryScene.PrimitiveLocalBoundingBoxes[PrimitiveIndex]));
	}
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
	const TConstArrayView<int32> TriangleStarts = InGeometryScene.PrimitiveTriangleStarts;
	const TConstArrayView<FVector2f> Vertices = InGeometryScene.Vertices;
	const TConstArrayView<FGeometryScene::FTriangle> Triangles = InGeometryScene.Triangles;

	// BoundingBoxes, Transforms, TriangleStarts and Ids should have matching count (as each index corresponds to a primitive)
	if (!ensure(BoundingBoxes.Num() == InPrimitives.Ids.Num() && Transforms.Num() == InPrimitives.Ids.Num() && TriangleStarts.Num() == InPrimitives.Ids.Num()))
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
		const int32 TriangleStart = TriangleStarts[PrimitiveIndex];
		const int32 TriangleEnd = TriangleStarts.IsValidIndex(PrimitiveIndex + 1) ? TriangleStarts[PrimitiveIndex + 1] : Triangles.Num();
		if (TriangleStart >= TriangleEnd)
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

		for (const FGeometryScene::FTriangle& Triangle : Triangles.Slice(TriangleStart, TriangleEnd - TriangleStart))
		{
			const FVector2f& VertexA = Vertices[Triangle.A];
			const FVector2f& VertexB = Vertices[Triangle.B];
			const FVector2f& VertexC = Vertices[Triangle.C];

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
