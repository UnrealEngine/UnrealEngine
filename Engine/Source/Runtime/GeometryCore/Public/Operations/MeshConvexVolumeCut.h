// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Async/ParallelFor.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/StaticArray.h"
#include "IndexTypes.h"
#include "MathUtil.h"
#include "Math/NumericLimits.h"
#include "OrientedBoxTypes.h"
#include "PlaneTypes.h"
#include "Templates/Function.h"
#include "Util/ProgressCancel.h"
#include "VectorTypes.h"

namespace UE
{
namespace Geometry
{

class FDynamicMesh3;

/** Which side of the volume TMeshConvexVolumeCut keeps */
enum class EMeshConvexVolumeCutSide
{
	/** Keep the geometry inside the volume, i.e. clip the mesh to the volume */
	KeepInside,
	/** Keep the geometry outside the volume, i.e. cut a volume-shaped hole out of the mesh */
	KeepOutside
};

/**
 * The mesh-editing callbacks a convex-volume cut uses to apply its result.
 */
struct FConvexVolumeCutEditFunctions
{
	/**
	 * Create a new vertex at the given barycentric coordinates inside the (still existing) source triangle,
	 * interpolating all vertex attributes. Returns the new vertex ID.
	 * Called serially *before* RemoveTriangle is called on the source triangle.
	 */
	TFunction<int32(int32 SourceTriangleID, const FVector3d& BaryCoords)> AppendVertex;

	/**
	 * Append a triangle with the given vertex IDs and return the new triangle ID, or a negative value if the append failed.
	 * Called serially.
	 * Called *immediately after* a RemoveTriangle call for the corresponding source/clipped triangle. Safe to use shared state set by the RemoveTriangle call.
	 * Must not invalidate other IDs.
	 */
	TFunction<int32(const FIndex3i& TriVertices, int32 SourceTriangleID)> AppendTriangle;

	/**
	 * Remove a triangle. Must not invalidate other triangle IDs, or any vertex IDs.
	 * Called serially.
	 * If bReplacingTriangle is true, vertices must be left in the mesh for possible re-use; otherwise, unused vertices can/should be discarded as well.
	 */
	TFunction<void(int32 TriangleID, bool bReplacingTriangle)> RemoveTriangle;

	/**
	 * Optional. Removes a vertex if it is not used by any triangles.
	 * Called to remove unused vertices along clip boundary; may be called more than once for the same vertex.
	 * If unset, Cut may leave orphaned vertices in the mesh.
	 */
	TFunction<void(int32 VertexID)> RemoveVertexIfUnused;

	/** @return true if the required callbacks are set */
	bool IsValid() const { return (bool)AppendVertex && (bool)AppendTriangle && (bool)RemoveTriangle; }
};

/**
 * Cut a triangle mesh with a volume defined by a set of planes, keeping the geometry on one side of the planes.
 *
 * Works on any mesh that
 * (1) supports the TTriangleMeshAdapter interface (MaxVertexID/IsVertex/GetVertex/MaxTriangleID/IsTriangle/GetTriangle), and parallel vertex/tri reads,
 * (2) provides the remove/append callbacks in FConvexVolumeCutEditFunctions, and
 * (3) supports *sparse* vertex/triangle removal with stable IDs; i.e. a removed tri/vert should be set as invalid, and should not change other tri/vert IDs.
 *
 * New vertices on original mesh edges are shared between the two adjacent triangles, so the cut is crack-free.
 * KeepOutside *can* introduce T-Junctions, but KeepInside cannot.
 *
 * Triangles lying in a bounding plane (within PlaneTolerance) count as inside.
 */
template<typename TriangleMeshType>
class TMeshConvexVolumeCut
{
public:
	//
	// Inputs
	//

	/** The mesh to cut. Read through this pointer; only modified through the Edit callbacks. */
	const TriangleMeshType* Mesh = nullptr;

	/** Which side of the volume surface to keep */
	EMeshConvexVolumeCutSide Side = EMeshConvexVolumeCutSide::KeepInside;

	/** Vertices within this distance of a bounding plane are treated as exactly on it, and are never split away from it */
	double PlaneTolerance = FMathf::ZeroTolerance * 10.0;

	/** Edge crossings within this fraction of an endpoint reuse the endpoint instead of creating a near-duplicate vertex */
	double SnapTolerance = 1e-6;

	/** Callbacks that apply the cut's edits to the mesh; must be set before Cut()/CutWithBox() */
	FConvexVolumeCutEditFunctions Edit;

	/** Set this to be able to cancel the running operation. Cancelling mid-cut leaves a valid but partially cut mesh. */
	FProgressCancel* Progress = nullptr;

	//
	// Outputs
	//

	int32 NumTrianglesRemoved = 0;
	int32 NumTrianglesInserted = 0;
	/**
	 * Vertices created along the cut, e.g. for a later weld or simplify pass. A few may have been
	 * freed again if all their pieces were degenerate or rejected.
	 */
	TArray<int32> NewVertices;

	explicit TMeshConvexVolumeCut(const TriangleMeshType* MeshIn)
		: Mesh(MeshIn)
	{
	}

	/**
	 * Cut with the given bounding planes, in the mesh's coordinate space.
	 * @param Planes Cutting planes defining the volume
	 * @param bNormalsPointOutward Whether plane normals point outside the cut volume; if true, KeepInside keeps the negative side of the planes
	 * @return true on success, false on invalid setup or cancellation. Note if cancelled, mesh can have a partially-applied cut.
	 */
	bool Cut(TConstArrayView<FPlane3d> Planes, bool bNormalsPointOutward = true)
	{
		if (Mesh == nullptr || Planes.Num() == 0 || !Edit.IsValid())
		{
			return false;
		}
		NumTrianglesRemoved = 0;
		NumTrianglesInserted = 0;
		NewVertices.Reset();
		const FVolume Volume{ Planes, bNormalsPointOutward };

		// Classify every vertex against the planes once, so the two triangles sharing an edge always agree which side its endpoints are on.
		// On-plane vertices set no bit and count as inside.
		// Outside-plane bits span as many 32-bit words as the plane count needs.
		const int32 NumWords = FMath::DivideAndRoundUp(Volume.Num(), 32);
		const int32 MaxVertexID = Mesh->MaxVertexID();
		// An enormous mesh combined with a very large plane count could overflow the mask indexing
		if (!ensure(int64(MaxVertexID) * NumWords <= MAX_int32))
		{
			return false;
		}
		TArray<uint32> OutsideMasks;
		OutsideMasks.SetNumZeroed(MaxVertexID * NumWords);
		ParallelFor(MaxVertexID, [this, &Volume, &OutsideMasks, NumWords](int32 VertexID)
		{
			if (!Mesh->IsVertex(VertexID))
			{
				return;
			}
			const FVector3d Position = Mesh->GetVertex(VertexID);
			uint32* Words = OutsideMasks.GetData() + VertexID * NumWords;
			for (int32 PlaneIndex = 0; PlaneIndex < Volume.Num(); ++PlaneIndex)
			{
				if (EffectivePlaneDistance(Volume, Position, PlaneIndex) > 0)
				{
					Words[PlaneIndex >> 5] |= uint32(1) << (PlaneIndex & 31);
				}
			}
		});
		if (Cancelled())
		{
			return false;
		}

		// Classify triangles: A triangle with all vertices beyond one plane is fully outside,
		// one with all vertices inside every plane is fully inside, otherwise clipping will be applied
		enum class ETriangleClass : uint8 { Untouched = 0, Discard, Crossing };
		const int32 MaxTriangleID = Mesh->MaxTriangleID();
		TArray<ETriangleClass> TriangleClasses;
		TriangleClasses.SetNumZeroed(MaxTriangleID);
		ParallelFor(MaxTriangleID, [this, &OutsideMasks, &TriangleClasses, NumWords](int32 TriangleID)
		{
			if (!Mesh->IsTriangle(TriangleID))
			{
				return;
			}
			const FIndex3i Tri = Mesh->GetTriangle(TriangleID);
			const uint32* MaskA = OutsideMasks.GetData() + Tri.A * NumWords;
			const uint32* MaskB = OutsideMasks.GetData() + Tri.B * NumWords;
			const uint32* MaskC = OutsideMasks.GetData() + Tri.C * NumWords;
			bool bFullyOutside = false;
			bool bAnyOutsideBit = false;
			for (int32 Word = 0; Word < NumWords; ++Word)
			{
				bFullyOutside |= (MaskA[Word] & MaskB[Word] & MaskC[Word]) != 0;
				bAnyOutsideBit |= (MaskA[Word] | MaskB[Word] | MaskC[Word]) != 0;
			}
			const bool bFullyInside = !bAnyOutsideBit;
			ETriangleClass Class = ETriangleClass::Crossing;
			if (bFullyOutside || bFullyInside)
			{
				const bool bKeep = bFullyOutside == (Side == EMeshConvexVolumeCutSide::KeepOutside);
				Class = bKeep ? ETriangleClass::Untouched : ETriangleClass::Discard;
			}
			TriangleClasses[TriangleID] = Class;
		});
		if (Cancelled())
		{
			return false;
		}

		TArray<int32> DiscardTriangles;
		TArray<int32> CrossingTriangles;
		for (int32 TriangleID = 0; TriangleID < MaxTriangleID; ++TriangleID)
		{
			if (TriangleClasses[TriangleID] == ETriangleClass::Discard)
			{
				DiscardTriangles.Add(TriangleID);
			}
			else if (TriangleClasses[TriangleID] == ETriangleClass::Crossing)
			{
				CrossingTriangles.Add(TriangleID);
			}
		}

		// Clip the crossing triangles in parallel; this is pure computation, edits happen below
		TArray<FTriangleClipResult> ClipResults;
		ClipResults.SetNum(CrossingTriangles.Num());
		ParallelFor(CrossingTriangles.Num(), [this, &Volume, &CrossingTriangles, &ClipResults](int32 Index)
		{
			ClipTriangle(Volume, CrossingTriangles[Index], ClipResults[Index]);
		});
		if (Cancelled())
		{
			return false;
		}

		constexpr int32 CancelCheckInterval = 4096;
		for (int32 Index = 0; Index < DiscardTriangles.Num(); ++Index)
		{
			if ((Index % CancelCheckInterval) == 0 && Cancelled())
			{
				return false;
			}
			Edit.RemoveTriangle(DiscardTriangles[Index], /*bReplacingTriangle*/ false);
			++NumTrianglesRemoved;
		}

		// Vertices a crossing removal may orphan; not freed at RemoveTriangle time because pieces
		// of later crossing triangles can still reuse them
		const bool bTrackUnusedVertices = (bool)Edit.RemoveVertexIfUnused;
		TArray<int32> PossiblyUnusedVertices;

		// New vertices on an original mesh edge are shared by both adjacent triangles via this map;
		// the crossing of an edge with a bounding plane is unique, so (edge, plane) identifies them
		TMap<FIndex3i, int32> EdgeVertexMap;
		TArray<int32, TInlineAllocator<16>> ResolvedVertexIDs;
		for (int32 ResultIndex = 0; ResultIndex < ClipResults.Num(); ++ResultIndex)
		{
			const FTriangleClipResult& Result = ClipResults[ResultIndex];
			if ((ResultIndex % CancelCheckInterval) == 0 && Cancelled())
			{
				return false;
			}
			if (Result.bUntouched)
			{
				continue;
			}
			const int32 TriangleID = Result.TriangleID;
			const FIndex3i Tri = Mesh->GetTriangle(TriangleID);

			ResolvedVertexIDs.Init(INDEX_NONE, Result.Pool.Num());
			for (const FIndexPolygon& Polygon : Result.Polygons)
			{
				for (int32 PoolIndex : Polygon)
				{
					if (ResolvedVertexIDs[PoolIndex] == INDEX_NONE)
					{
						ResolvedVertexIDs[PoolIndex] = ResolveVertex(Result.Pool[PoolIndex], TriangleID, Tri, EdgeVertexMap);
					}
				}
			}

			// A crossing that clipped to nothing has no replacement pieces, so it is a plain discard
			const bool bReplacingTriangle = Result.Polygons.Num() > 0;
			Edit.RemoveTriangle(TriangleID, bReplacingTriangle);
			++NumTrianglesRemoved;
			if (bTrackUnusedVertices && bReplacingTriangle)
			{
				PossiblyUnusedVertices.Add(Tri.A);
				PossiblyUnusedVertices.Add(Tri.B);
				PossiblyUnusedVertices.Add(Tri.C);
			}

			for (int32 PolygonIndex = 0; PolygonIndex < Result.Polygons.Num(); ++PolygonIndex)
			{
				const FIndexPolygon& Polygon = Result.Polygons[PolygonIndex];
				const int32 NumVerts = Polygon.Num();
				const int32 Apex = Result.FanApexes[PolygonIndex];
				const int32 ApexVertexID = ResolvedVertexIDs[Polygon[Apex]];
				for (int32 Offset = 1; Offset + 1 < NumVerts; ++Offset)
				{
					const int32 VertexID1 = ResolvedVertexIDs[Polygon[(Apex + Offset) % NumVerts]];
					const int32 VertexID2 = ResolvedVertexIDs[Polygon[(Apex + Offset + 1) % NumVerts]];
					const bool bDegenerate = (ApexVertexID == VertexID1 || VertexID1 == VertexID2 || VertexID2 == ApexVertexID);
					if (!bDegenerate && Edit.AppendTriangle(FIndex3i(ApexVertexID, VertexID1, VertexID2), TriangleID) >= 0)
					{
						++NumTrianglesInserted;
					}
					else if (bTrackUnusedVertices)
					{
						// A skipped or rejected piece can leave even a new cut vertex unreferenced
						PossiblyUnusedVertices.Add(ApexVertexID);
						PossiblyUnusedVertices.Add(VertexID1);
						PossiblyUnusedVertices.Add(VertexID2);
					}
				}
			}
		}

		for (int32 VertexID : PossiblyUnusedVertices)
		{
			Edit.RemoveVertexIfUnused(VertexID);
		}

		return true;
	}

	/**
	 * Cut with an oriented box: TMeshConvexVolumeCut over the box's six face planes.
	 * @return true on success, false on an invalid box or the failures Cut() reports
	 */
	bool CutWithBox(const FOrientedBox3d& Box)
	{
		if (!Box.IsValid())
		{
			return false;
		}
		TStaticArray<FPlane3d, 6> BoxPlanes;
		const FVector3d Center = Box.Center();
		for (int32 AxisIndex = 0; AxisIndex < 3; ++AxisIndex)
		{
			const FVector3d Axis = Box.GetAxis(AxisIndex);
			const FVector3d Offset = Axis * Box.Extents[AxisIndex];
			BoxPlanes[2 * AxisIndex] = FPlane3d(Axis, Center + Offset);
			BoxPlanes[2 * AxisIndex + 1] = FPlane3d(-Axis, Center - Offset);
		}
		return Cut(MakeArrayView(BoxPlanes.GetData(), BoxPlanes.Num()), /*bNormalsPointOutward*/ true);
	}

private:
	// The bounding planes plus their normal orientation
	struct FVolume
	{
		TConstArrayView<FPlane3d> Planes;
		bool bNormalsPointOutward = true;

		int32 Num() const { return Planes.Num(); }

		// Positive distance is outside the volume
		double OutsideDistance(const FVector3d& Point, int32 PlaneIndex) const
		{
			const double Dist = Planes[PlaneIndex].DistanceTo(Point);
			return bNormalsPointOutward ? Dist : -Dist;
		}

		const FVector3d& Normal(int32 PlaneIndex) const { return Planes[PlaneIndex].Normal; }
	};

	// Distance with on-plane points clamped to exactly zero, so near-plane points classify as on
	// the plane and never produce splits a hair away from themselves
	double EffectivePlaneDistance(const FVolume& Volume, const FVector3d& Point, int32 PlaneIndex) const
	{
		const double Dist = Volume.OutsideDistance(Point, PlaneIndex);
		return (FMathd::Abs(Dist) <= PlaneTolerance) ? 0.0 : Dist;
	}

	bool Cancelled() const
	{
		return Progress != nullptr && Progress->Cancelled();
	}

	struct FClipVertex
	{
		FVector3d Position;
		// Barycentric coords in the source triangle. Note for edge cuts, one coordinate will be exactly 0.
		FVector3d BaryCoords;
		int32 OriginalVertex = INDEX_NONE;
		// Bounding plane that created this crossing; part of the shared-edge dedup key
		int32 CutPlane = INDEX_NONE;
	};

	using FIndexPolygon = TArray<int32, TInlineAllocator<12>>;
	using FClipVertexPool = TArray<FClipVertex, TInlineAllocator<16>>;

	struct FTriangleClipResult
	{
		int32 TriangleID = INDEX_NONE;
		FClipVertexPool Pool;
		// Convex output polygons as indices into Pool: the kept piece (KeepInside) or the pieces outside each bounding plane (KeepOutside)
		TArray<FIndexPolygon, TInlineAllocator<6>> Polygons;
		TArray<int32, TInlineAllocator<6>> FanApexes;
		// True if the original triangle should be left as-is (e.g. it only grazes the volume)
		bool bUntouched = false;
	};

	static void AddPolygonVertex(FIndexPolygon& Polygon, int32 PoolIndex)
	{
		if (Polygon.Num() == 0 || Polygon.Last() != PoolIndex)
		{
			Polygon.Add(PoolIndex);
		}
	}

	static void RemoveWrapAroundDuplicate(FIndexPolygon& Polygon)
	{
		while (Polygon.Num() > 1 && Polygon.Last() == Polygon[0])
		{
			Polygon.Pop();
		}
	}

	// Split segment (IndexA, IndexB) at its crossing with the bounding plane, returning a pool index.
	int32 MakeCrossingVertex(const FVolume& Volume, FClipVertexPool& Pool, int32 IndexA, int32 IndexB, int32 PlaneIndex) const
	{
		const FVector3d& PlaneNormal = Volume.Normal(PlaneIndex);
		int32 FromIndex = IndexA;
		int32 ToIndex = IndexB;
		// Orient edge based on plane normal before cutting, so we'll make identical decisions
		// for edges shared by two tris regardless of traversal direction
		if (PlaneNormal.Dot(Pool[ToIndex].Position) < PlaneNormal.Dot(Pool[FromIndex].Position))
		{
			Swap(FromIndex, ToIndex);
		}
		const FClipVertex& From = Pool[FromIndex];
		const FClipVertex& To = Pool[ToIndex];
		const double DistFrom = EffectivePlaneDistance(Volume, From.Position, PlaneIndex);
		const double DistTo = EffectivePlaneDistance(Volume, To.Position, PlaneIndex);
		const double T = DistFrom / (DistFrom - DistTo);
		// Snap a near-endpoint crossing onto the endpoint instead of making a near-duplicate
		if (T <= SnapTolerance)
		{
			return FromIndex;
		}
		if (T >= 1.0 - SnapTolerance)
		{
			return ToIndex;
		}
		FClipVertex Crossing;
		Crossing.Position = From.Position + (To.Position - From.Position) * T;
		Crossing.BaryCoords = From.BaryCoords + (To.BaryCoords - From.BaryCoords) * T;
		Crossing.CutPlane = PlaneIndex;
		return Pool.Add(Crossing);
	}

	// Fan apex maximizing the smallest fan-triangle area, avoiding slivers on collinear runs
	int32 ChooseFanApex(const FClipVertexPool& Pool, const FIndexPolygon& Polygon) const
	{
		const int32 NumVerts = Polygon.Num();
		if (NumVerts == 3)
		{
			return 0;
		}
		int32 BestApex = 0;
		double BestMinArea = -1.0;
		for (int32 Apex = 0; Apex < NumVerts; ++Apex)
		{
			const FVector3d& ApexPosition = Pool[Polygon[Apex]].Position;
			double MinArea = TNumericLimits<double>::Max();
			for (int32 Offset = 1; Offset + 1 < NumVerts; ++Offset)
			{
				const FVector3d& PositionA = Pool[Polygon[(Apex + Offset) % NumVerts]].Position;
				const FVector3d& PositionB = Pool[Polygon[(Apex + Offset + 1) % NumVerts]].Position;
				MinArea = FMathd::Min(MinArea, (PositionA - ApexPosition).Cross(PositionB - ApexPosition).SquaredLength());
			}
			if (MinArea > BestMinArea)
			{
				BestMinArea = MinArea;
				BestApex = Apex;
			}
		}
		return BestApex;
	}

	// Sutherland-Hodgman clip of one triangle against the bounding planes
	void ClipTriangle(const FVolume& Volume, int32 TriangleID, FTriangleClipResult& Result) const
	{
		Result.TriangleID = TriangleID;
		const FIndex3i Tri = Mesh->GetTriangle(TriangleID);
		for (int32 Corner = 0; Corner < 3; ++Corner)
		{
			FClipVertex Vertex;
			Vertex.Position = Mesh->GetVertex(Tri[Corner]);
			Vertex.BaryCoords = FVector3d::Zero();
			Vertex.BaryCoords[Corner] = 1.0;
			Vertex.OriginalVertex = Tri[Corner];
			Result.Pool.Add(Vertex);
		}

		FIndexPolygon Current;
		Current.Add(0);
		Current.Add(1);
		Current.Add(2);

		TArray<double, TInlineAllocator<12>> Distances;
		FIndexPolygon Next, Wedge;
		for (int32 PlaneIndex = 0; PlaneIndex < Volume.Num() && Current.Num() >= 3; ++PlaneIndex)
		{
			const int32 NumVerts = Current.Num();
			Distances.SetNumUninitialized(NumVerts);
			bool bAnyOutside = false;
			for (int32 Index = 0; Index < NumVerts; ++Index)
			{
				Distances[Index] = EffectivePlaneDistance(Volume, Result.Pool[Current[Index]].Position, PlaneIndex);
				bAnyOutside |= Distances[Index] > 0;
			}
			if (!bAnyOutside)
			{
				continue;
			}

			Next.Reset();
			Wedge.Reset();
			for (int32 Index = 0; Index < NumVerts; ++Index)
			{
				const int32 CurIndex = Current[Index];
				const int32 NextIndex = Current[(Index + 1) % NumVerts];
				const double DistCur = Distances[Index];
				const double DistNext = Distances[(Index + 1) % NumVerts];
				if (DistCur <= 0)
				{
					AddPolygonVertex(Next, CurIndex);
				}
				if (Side == EMeshConvexVolumeCutSide::KeepOutside && DistCur >= 0)
				{
					AddPolygonVertex(Wedge, CurIndex);
				}
				// Edge crossing case
				if ((DistCur < 0 && DistNext > 0) || (DistCur > 0 && DistNext < 0))
				{
					const int32 CrossingIndex = MakeCrossingVertex(Volume, Result.Pool, CurIndex, NextIndex, PlaneIndex);
					AddPolygonVertex(Next, CrossingIndex);
					if (Side == EMeshConvexVolumeCutSide::KeepOutside)
					{
						AddPolygonVertex(Wedge, CrossingIndex);
					}
				}
			}
			RemoveWrapAroundDuplicate(Next);
			RemoveWrapAroundDuplicate(Wedge);

			if (Side == EMeshConvexVolumeCutSide::KeepOutside && Wedge.Num() >= 3)
			{
				Result.Polygons.Add(Wedge);
			}
			if (Next.Num() >= 3)
			{
				Swap(Current, Next);
			}
			else
			{
				Current.Reset();
			}
		}

		if (Side == EMeshConvexVolumeCutSide::KeepInside)
		{
			// The kept piece is the part inside the volume; empty means full discard. Endpoint
			// snapping can hand back the full original triangle (pool entries 0-2); keep it as-is
			// rather than removing and reinserting it.
			if (Current.Num() == 3 && Current[0] < 3 && Current[1] < 3 && Current[2] < 3)
			{
				Result.bUntouched = true;
			}
			else if (Current.Num() >= 3)
			{
				Result.Polygons.Add(Current);
			}
		}
		else
		{
			// An empty inside piece means the triangle does not actually overlap the volume (it
			// only wraps around an edge or grazes the surface), so keep it whole and drop the wedges
			if (Current.Num() < 3)
			{
				Result.bUntouched = true;
				Result.Polygons.Reset();
			}
		}

		for (const FIndexPolygon& Polygon : Result.Polygons)
		{
			Result.FanApexes.Add(ChooseFanApex(Result.Pool, Polygon));
		}
	}

	int32 ResolveVertex(const FClipVertex& Vertex, int32 TriangleID, const FIndex3i& Tri, TMap<FIndex3i, int32>& EdgeVertexMap)
	{
		if (Vertex.OriginalVertex != INDEX_NONE)
		{
			return Vertex.OriginalVertex;
		}
		// A crossing on an original edge keeps an exactly-zero barycentric coordinate for the opposite corner
		// share it with the neighboring triangle through the (edge, plane) map
		for (int32 Corner = 0; Corner < 3; ++Corner)
		{
			if (Vertex.BaryCoords[Corner] == 0.0)
			{
				int32 EdgeVertexA = Tri[(Corner + 1) % 3];
				int32 EdgeVertexB = Tri[(Corner + 2) % 3];
				if (EdgeVertexB < EdgeVertexA)
				{
					Swap(EdgeVertexA, EdgeVertexB);
				}
				const FIndex3i Key(EdgeVertexA, EdgeVertexB, Vertex.CutPlane);
				if (const int32* Found = EdgeVertexMap.Find(Key))
				{
					return *Found;
				}
				const int32 NewVertexID = Edit.AppendVertex(TriangleID, Vertex.BaryCoords);
				EdgeVertexMap.Add(Key, NewVertexID);
				NewVertices.Add(NewVertexID);
				return NewVertexID;
			}
		}
		// Interior to the triangle face (a volume edge or corner crossing); not shared with neighbors
		const int32 NewVertexID = Edit.AppendVertex(TriangleID, Vertex.BaryCoords);
		NewVertices.Add(NewVertexID);
		return NewVertexID;
	}
};

/**
 * Build the edit callbacks that apply a convex-volume cut to an FDynamicMesh3.
 *
 * Interpolates standard dynamic mesh attribute set data. Generic attached attributes get default values.
 *
 * @param Mesh The mesh to cut, edited in place when the cut runs; must outlive the returned callbacks
 * @param ElementWeldTolerance Tolerance for welding overlay elements (normals/tangents, UVs, colors) with similar values
 */
GEOMETRYCORE_API FConvexVolumeCutEditFunctions MakeConvexVolumeCutEditFunctionsForDynamicMesh(FDynamicMesh3& Mesh, float ElementWeldTolerance = 1e-4f);

} // end namespace UE::Geometry
} // end namespace UE
