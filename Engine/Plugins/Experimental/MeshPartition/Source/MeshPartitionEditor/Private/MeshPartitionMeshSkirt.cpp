// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshPartitionMeshSkirt.h"

#include "MeshPartitionMeshData.h"

#include "IndexTypes.h"
#include "MeshAdapter/MeshBoundaries.h"
#include "VectorUtil.h"

namespace UE::MeshPartition
{

void AddMeshSkirt(FMeshData& InOutMeshData, const FMeshSkirtSettings& InSettings, bool bInExtrapolateUVs, TArray<int32>* OutSkirtTriangleIDs)
{
	using namespace UE::Geometry;

	MeshBoundaries::FBoundaryFilterOptions FilterOptions;
	FilterOptions.MinPerimeter = InSettings.BoundaryMinPerimeter;

	TArray<int32> BoundaryVertLoops, BoundaryTriLoops;
	TArray<int32> WeldMap = MeshBoundaries::ComputeVertexWeldMapping(InOutMeshData, InSettings.VertexSnapTolerance);
	MeshBoundaries::ComputeBoundaryLoops(InOutMeshData, BoundaryVertLoops, &BoundaryTriLoops, [&WeldMap](int32 VID) { return WeldMap[VID]; }, FilterOptions);

	const TArray<FName> WeightLayerNames = InOutMeshData.GetWeightLayerNames();
	const int32 NumSourceUVChannels = InOutMeshData.GetNumSourceUVChannels();

	// Map welded VID index to the corresponding (non-welded) VID on the given triangle
	// (used to make sure we copy UVs from the actual vertex on a given boundary edge, accounting for UV seams)
	auto GetTriCornerAtWeldedPos = [&InOutMeshData, &WeldMap](int32 TID, int32 WeldedVID) -> int32
	{
		const FIndex3i Tri = InOutMeshData.GetTriangle(TID);
		for (int32 I = 0; I < 3; ++I)
		{
			if (WeldMap[Tri[I]] == WeldedVID)
			{
				return Tri[I];
			}
		}
		return INDEX_NONE;
	};

	// Compute the extruded position for a boundary vertex using its neighbours
	auto ComputeSkirtPos = [&InOutMeshData, &InSettings](int32 WeldedCur, int32 WeldedPrev, int32 WeldedNext) -> FVector3d
	{
		FVector3d SourcePos = InOutMeshData.GetVertex(WeldedCur);
		FVector3d PrevPos = InOutMeshData.GetVertex(WeldedPrev);
		FVector3d NextPos = InOutMeshData.GetVertex(WeldedNext);
		FVector3d SourceN = (FVector3d)InOutMeshData.GetVertexNormal(WeldedCur);
		FVector3d PrevEdgeOffDir = SourceN ^ (SourcePos - PrevPos);
		FVector3d NextEdgeOffDir = SourceN ^ (NextPos - SourcePos);
		PrevEdgeOffDir.Normalize();
		NextEdgeOffDir.Normalize();
		FVector3d OffDir = PrevEdgeOffDir + NextEdgeOffDir;
		OffDir.Normalize();
		FVector3d UsePushDirection = InSettings.PushDirection;
		if (InSettings.PushMethod == EMeshSkirtDirectionMethod::VertexNormal)
		{
			UsePushDirection = -SourceN;
		}
		return SourcePos + OffDir * InSettings.Width + UsePushDirection * InSettings.PushDown;
	};

	// Create a skirt vertex for boundary vertex SourceVID, a corner of boundary triangle TID with boundary edge (SourceVID, EdgeOtherVID).
	// Normal and weights are copied. UVs (all channels) are copied, or if bInExtrapolateUVs, extrapolated through the boundary triangle's
	// position->UV map at the skirt position unfolded (hinged about the boundary edge) into the triangle's plane. Unfolding, rather than
	// projecting, preserves the full offset length, so push-down-only skirts still get non-degenerate UVs.
	auto CreateSkirtVertex = [&InOutMeshData, &WeightLayerNames, NumSourceUVChannels, bInExtrapolateUVs](const FVector3d& NewPos, int32 SourceVID, int32 EdgeOtherVID, int32 TID) -> int32
	{
		auto InterpolateUV = [](const FVector3d& Bary, const FVector2f& A, const FVector2f& B, const FVector2f& C)
		{
			return FVector2f(Bary.X * FVector2d(A) + Bary.Y * FVector2d(B) + Bary.Z * FVector2d(C));
		};

		const FIndex3i Tri = InOutMeshData.GetTriangle(TID);
		bool bCopyUVs = true;
		FVector3d Bary;
		const int32 SourceCorner = Tri.IndexOf(SourceVID);
		const int32 OtherCorner = Tri.IndexOf(EdgeOtherVID);
		if (bInExtrapolateUVs && SourceCorner != INDEX_NONE && OtherCorner != INDEX_NONE && SourceCorner != OtherCorner)
		{
			const FVector3d P0 = InOutMeshData.GetVertex(SourceVID);
			const FVector3d P1 = InOutMeshData.GetVertex(EdgeOtherVID);
			const FVector3d P2 = InOutMeshData.GetVertex(Tri[3 - SourceCorner - OtherCorner]);

			FVector3d EdgeDir = P1 - P0;
			FVector3d TriNormal = EdgeDir ^ (P2 - P0);
			if (EdgeDir.Normalize() && TriNormal.Normalize())
			{
				// In-plane direction perpendicular to the boundary edge, pointing away from the triangle
				FVector3d OutDir = EdgeDir ^ TriNormal;
				if (OutDir.Dot(P2 - P0) > 0.)
				{
					OutDir = -OutDir;
				}
				// Rotate the offset about the boundary edge into the plane: keep the along-edge component, swing the rest to OutDir
				const FVector3d Offset = NewPos - P0;
				const double AlongEdge = Offset.Dot(EdgeDir);
				const double AcrossLength = (Offset - AlongEdge * EdgeDir).Length();
				const FVector3d UnfoldedPos = P0 + AlongEdge * EdgeDir + AcrossLength * OutDir;

				Bary = VectorUtil::BarycentricCoords(UnfoldedPos, InOutMeshData.GetVertex(Tri.A), InOutMeshData.GetVertex(Tri.B), InOutMeshData.GetVertex(Tri.C), /*bOutDegenerate*/ bCopyUVs);
			}
		}

		if (bCopyUVs) // not extrapolating, or degenerate boundary triangle
		{
			Bary = FVector3d::Zero();
			Bary[SourceCorner] = 1.; // copy the boundary vertex UVs
		}

		const int32 NewVID = InOutMeshData.AppendVertex(NewPos);
		for (const FName& LayerName : WeightLayerNames)
		{
			InOutMeshData.SetWeightLayerValue(LayerName, NewVID, InOutMeshData.GetWeightLayerValue(LayerName, SourceVID));
		}
		InOutMeshData.SetChannelUV(NewVID, InterpolateUV(Bary, InOutMeshData.GetChannelUV(Tri.A), InOutMeshData.GetChannelUV(Tri.B), InOutMeshData.GetChannelUV(Tri.C)));
		for (int32 ChannelIdx = 0; ChannelIdx < NumSourceUVChannels; ++ChannelIdx)
		{
			InOutMeshData.SetVertexUV(NewVID, InterpolateUV(Bary,
				InOutMeshData.GetVertexUV(Tri.A, ChannelIdx), InOutMeshData.GetVertexUV(Tri.B, ChannelIdx), InOutMeshData.GetVertexUV(Tri.C, ChannelIdx)), ChannelIdx);
		}
		// We directly copy the source vertex normal also (to keep skirt geometry shading consistent, regardless of the skirt geometry)
		InOutMeshData.SetVertexNormal(NewVID, InOutMeshData.GetVertexNormal(SourceVID));

		return NewVID;
	};

	// non-welded boundary VID -> skirt VID
	TMap<int32, int32> BoundaryToSkirtVID;

	auto GetOrCreateOffsetVert = [&GetTriCornerAtWeldedPos, &ComputeSkirtPos, &CreateSkirtVertex, &BoundaryToSkirtVID]
		(const MeshBoundaries::FBoundaryVertexContext& Ctx) -> MeshBoundaries::FBoundaryOffsetVert
	{
		const int32 NonWeldedBoundaryVID = GetTriCornerAtWeldedPos(Ctx.EdgeTID, Ctx.WeldedVID);
		if (NonWeldedBoundaryVID == INDEX_NONE)
		{
			return { INDEX_NONE, INDEX_NONE };
		}
		if (int32* Found = BoundaryToSkirtVID.Find(NonWeldedBoundaryVID))
		{
			return { NonWeldedBoundaryVID, *Found };
		}
		// Cached per boundary vertex: where it touches two boundary triangles, the first visited (loop order) provides the UVs
		const FVector3d SkirtPos = ComputeSkirtPos(Ctx.WeldedVID, Ctx.WeldedPrev, Ctx.WeldedNext);
		// EdgeTID's boundary edge joins this vertex to one of its loop neighbours (either is a valid boundary edge if both are on the tri)
		int32 EdgeOtherVID = GetTriCornerAtWeldedPos(Ctx.EdgeTID, Ctx.WeldedPrev);
		if (EdgeOtherVID == INDEX_NONE || EdgeOtherVID == NonWeldedBoundaryVID)
		{
			EdgeOtherVID = GetTriCornerAtWeldedPos(Ctx.EdgeTID, Ctx.WeldedNext);
		}
		const int32 NewSkirtVID = CreateSkirtVertex(SkirtPos, NonWeldedBoundaryVID, EdgeOtherVID, Ctx.EdgeTID);
		BoundaryToSkirtVID.Add(NonWeldedBoundaryVID, NewSkirtVID);
		return { NonWeldedBoundaryVID, NewSkirtVID };
	};

	auto AddTri = [&InOutMeshData, OutSkirtTriangleIDs](const FIndex3i& Tri, int32 SourceTID)
	{
		if (Tri.A == INDEX_NONE || Tri.B == INDEX_NONE || Tri.C == INDEX_NONE)
		{
			return;
		}
		int32 NewTID = InOutMeshData.AppendTriangle(Tri);
		if (ensure(NewTID >= 0))
		{
			InOutMeshData.SetBaseID(NewTID, InOutMeshData.GetBaseID(SourceTID));
			if (OutSkirtTriangleIDs)
			{
				OutSkirtTriangleIDs->Add(NewTID);
			}
		}
	};
	MeshBoundaries::ExtrudeBoundaryLoopEdges(InOutMeshData, BoundaryVertLoops, BoundaryTriLoops, GetOrCreateOffsetVert, AddTri);
}

} // namespace UE::MeshPartition
