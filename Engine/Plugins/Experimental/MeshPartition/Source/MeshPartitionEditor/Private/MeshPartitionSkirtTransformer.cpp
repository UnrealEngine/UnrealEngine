// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshPartitionSkirtTransformer.h"

#include "MeshPartitionDependencyInterface.h"

#include "IndexTypes.h"
#include "MeshAdapter/MeshBoundaries.h"

namespace UE::MeshPartition
{

bool FMeshSkirtTransformer::Execute(MeshPartition::FTransformerContext& InTransformerContext) const
{
	// Helper to add a mesh skirt to a given MeshData
	auto AddMeshSkirt = [this](FMeshData &MeshData) -> void
	{
		using namespace UE::Geometry;

		MeshBoundaries::FBoundaryFilterOptions FilterOptions;
		FilterOptions.MinPerimeter = BoundaryMinPerimeter;

		TArray<int32> BoundaryVertLoops, BoundaryTriLoops;
		TArray<int32> WeldMap = MeshBoundaries::ComputeVertexWeldMapping(MeshData, VertexSnapTolerance);
		MeshBoundaries::ComputeBoundaryLoops(MeshData, BoundaryVertLoops, &BoundaryTriLoops, [&WeldMap](int32 VID) { return WeldMap[VID]; }, FilterOptions);

		const TArray<FName> WeightLayerNames = MeshData.GetWeightLayerNames();
		const int32 NumSourceUVChannels = MeshData.GetNumSourceUVChannels();

		// Map welded VID index to the corresponding (non-welded) VID on the given triangle
		// (used to make sure we copy UVs from the actual vertex on a given boundary edge, accounting for UV seams)
		auto GetTriCornerAtWeldedPos = [&MeshData, &WeldMap](int32 TID, int32 WeldedVID) -> int32
		{
			const FIndex3i Tri = MeshData.GetTriangle(TID);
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
		auto ComputeSkirtPos = [this, &MeshData](int32 WeldedCur, int32 WeldedPrev, int32 WeldedNext) -> FVector3d
		{
			FVector3d SourcePos = MeshData.GetVertex(WeldedCur);
			FVector3d PrevPos = MeshData.GetVertex(WeldedPrev);
			FVector3d NextPos = MeshData.GetVertex(WeldedNext);
			FVector3d SourceN = (FVector3d)MeshData.GetVertexNormal(WeldedCur);
			FVector3d PrevEdgeOffDir = SourceN ^ (SourcePos - PrevPos);
			FVector3d NextEdgeOffDir = SourceN ^ (NextPos - SourcePos);
			PrevEdgeOffDir.Normalize();
			NextEdgeOffDir.Normalize();
			FVector3d OffDir = PrevEdgeOffDir + NextEdgeOffDir;
			OffDir.Normalize();
			FVector3d UsePushDirection = PushDirection;
			if (PushMethod == EMeshSkirtDirectionMethod::VertexNormal)
			{
				UsePushDirection = -SourceN;
			}
			return SourcePos + OffDir * Width + UsePushDirection * PushDown;
		};

		// Create a skirt vertex and copy per-vertex attributes from the specified source VID
		auto CreateSkirtVertex = [&MeshData, &WeightLayerNames, NumSourceUVChannels](const FVector3d& NewPos, int32 SourceVID) -> int32
		{
			const int32 NewVID = MeshData.AppendVertex(NewPos);
			// Copy attribute values from source to the new vertex
			for (const FName& LayerName : WeightLayerNames)
			{
				MeshData.SetWeightLayerValue(LayerName, NewVID, MeshData.GetWeightLayerValue(LayerName, SourceVID));
			}
			MeshData.SetChannelUV(NewVID, MeshData.GetChannelUV(SourceVID));
			for (int32 ChannelIdx = 0; ChannelIdx < NumSourceUVChannels; ++ChannelIdx)
			{
				MeshData.SetVertexUV(NewVID, MeshData.GetVertexUV(SourceVID, ChannelIdx), ChannelIdx);
			}
			// We directly copy the source vertex normal also (to keep skirt geometry shading consistent, regardless of the skirt geometry)
			MeshData.SetVertexNormal(NewVID, MeshData.GetVertexNormal(SourceVID));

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
			const FVector3d SkirtPos = ComputeSkirtPos(Ctx.WeldedVID, Ctx.WeldedPrev, Ctx.WeldedNext);
			const int32 NewSkirtVID = CreateSkirtVertex(SkirtPos, NonWeldedBoundaryVID);
			BoundaryToSkirtVID.Add(NonWeldedBoundaryVID, NewSkirtVID);
			return { NonWeldedBoundaryVID, NewSkirtVID };
		};

		auto AddTri = [&MeshData](const FIndex3i& Tri, int32 SourceTID)
		{
			if (Tri.A == INDEX_NONE || Tri.B == INDEX_NONE || Tri.C == INDEX_NONE)
			{
				return;
			}
			int32 NewTID = MeshData.AppendTriangle(Tri);
			if (ensure(NewTID >= 0))
			{
				MeshData.SetBaseID(NewTID, MeshData.GetBaseID(SourceTID));
			}
		};
		MeshBoundaries::ExtrudeBoundaryLoopEdges(MeshData, BoundaryVertLoops, BoundaryTriLoops, GetOrCreateOffsetVert, AddTri);
	};

	TArray<MeshPartition::FTransformerUnit> Results;
	Results.SetNum(InTransformerContext.TransformerUnits.Num());
	ParallelFor(Results.Num(), [&Results, this, &AddMeshSkirt, &InTransformerContext](int32 TransformerIdx)
	{
		const MeshPartition::FTransformerUnit& InTransformerUnit = InTransformerContext.TransformerUnits[TransformerIdx];
		MeshPartition::FMeshData ToSkirt;
		// TODO: Is there a way to edit the meshes in-place rather than doing a full copy? Maybe a reason to do this on the static mesh transformer rather than here?
		ToSkirt.Copy(*InTransformerUnit.MeshData);
		AddMeshSkirt(ToSkirt);

		MeshPartition::FTransformerUnit& NewEntry = Results[TransformerIdx];
		NewEntry.Section = InTransformerUnit.Section;
		NewEntry.MeshData = MakeShared<const MeshPartition::FMeshData>(MoveTemp(ToSkirt));
		NewEntry.bShouldRecomputeNormals = InTransformerUnit.bShouldRecomputeNormals;
		NewEntry.bShouldRecomputeTangents = InTransformerUnit.bShouldRecomputeTangents;
	});
	InTransformerContext.TransformerUnits = MoveTemp(Results);

	return true;
}

void FMeshSkirtTransformer::GatherDependencies(MeshPartition::IDependencyInterface& InDependencies) const
{
	InDependencies += Width;
	InDependencies += PushDown;
	InDependencies += PushMethod;
	InDependencies += PushDirection;
	InDependencies += VertexSnapTolerance;
	InDependencies += BoundaryMinPerimeter;
}

} // namespace UE::MeshPartition
