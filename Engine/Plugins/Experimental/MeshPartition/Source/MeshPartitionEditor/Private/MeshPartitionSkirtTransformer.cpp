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

		TArray<FName> WeightLayerNames = MeshData.GetWeightLayerNames();
		auto AddVertexFn = [this, &WeightLayerNames, &MeshData](FIndex2i PrevNextVert, FIndex2i PrevNextTri, int32 SourceVID) -> int32
		{
			FVector3d SourcePos = MeshData.GetVertex(SourceVID);
			FVector3d PrevPos = MeshData.GetVertex(PrevNextVert.A);
			FVector3d NextPos = MeshData.GetVertex(PrevNextVert.B);
			FVector3d SourceN = (FVector3d)MeshData.GetVertexNormal(SourceVID);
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
			FVector3d NewPos = SourcePos + OffDir * Width + UsePushDirection * PushDown;
			int32 NewVID = MeshData.AppendVertex(NewPos);
			// Copy attribute values from source to the new vertex
			for (const FName& LayerName : WeightLayerNames)
			{
				MeshData.SetWeightLayerValue(LayerName, NewVID, MeshData.GetWeightLayerValue(LayerName, SourceVID));
			}
			MeshData.SetChannelUV(NewVID, MeshData.GetChannelUV(SourceVID));
			for (int32 ChannelIdx = 0; ChannelIdx < MeshData.GetNumSourceUVChannels(); ++ChannelIdx)
			{
				MeshData.SetVertexUV(NewVID, MeshData.GetVertexUV(SourceVID, ChannelIdx), ChannelIdx);
			}
			// We directly copy the source vertex normal also (to keep skirt geometry shading consistent, regardless of the skirt geometry)
			MeshData.SetVertexNormal(NewVID, MeshData.GetVertexNormal(SourceVID));

			return NewVID;
		};
		auto AddTriFn = [&MeshData](const FIndex3i& Tri, int32 SourceTID)
		{
			int32 NewTID = MeshData.AppendTriangle(Tri);
			if (ensure(NewTID >= 0))
			{
				MeshData.SetBaseID(NewTID, MeshData.GetBaseID(SourceTID));
			}
		};
		MeshBoundaries::ExtrudeBoundaryLoopEdges(MeshData, BoundaryVertLoops, BoundaryTriLoops, AddVertexFn, AddTriFn);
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
