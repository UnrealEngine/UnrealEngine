// Copyright Epic Games, Inc. All Rights Reserved.

#include "Selection/DynamicMeshSelectables.h"

#include "DynamicMesh/DynamicMesh3.h"
#include "GlobalShader.h"
#include "GroupTopology.h"
#include "MeshModelingToolsetShaders/Selection/DynamicMeshSelectableShaders.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "RHI.h"
#include "Selection/DynamicMeshSelectableOverlayPass.h"
#include "Selection/DynamicMeshSelectableVisibilityPass.h"
#include "UDynamicMesh.h"

namespace UE::Geometry
{

namespace DynamicMeshSelectablesLocals
{

template<typename ElementType>
static FRDGBufferRef UploadBuffer(
	FRDGBuilder& GraphBuilder, TConstArrayView<ElementType> Data, const TCHAR* Name)
{
	check(Data.Num() > 0);

	FRDGBufferRef Buffer = GraphBuilder.CreateBuffer(
		FRDGBufferDesc::CreateBufferDesc(sizeof(ElementType), Data.Num()), Name);

	GraphBuilder.QueueBufferUpload(Buffer, Data);

	return Buffer;
}

static void UploadBuffer(
	FRDGBuilder& GraphBuilder,
	TConstArrayView<uint32> Data,
	TRefCountPtr<FRDGPooledBuffer>& OutBuffer,
	const TCHAR* Name)
{
	check(IsInRenderingThread());
	check(OutBuffer.IsValid() == false);

	if (Data.IsEmpty() == false)
	{
		OutBuffer = GraphBuilder.ConvertToExternalBuffer(UploadBuffer(GraphBuilder, Data, Name));
	}
}

static void DerivePositions(
	FRDGBuilder& GraphBuilder,
	FRDGBufferRef MeshPositions,
	const TRefCountPtr<FRDGPooledBuffer>& VertexIDs,
	TRefCountPtr<FRDGPooledBuffer>& DerivedPositions,
	const TCHAR* Name)
{
	check(IsInRenderingThread());

	if (VertexIDs.IsValid() == false)
	{
		return;
	}

	FRDGBufferRef VertexIDBuffer = GraphBuilder.RegisterExternalBuffer(VertexIDs);
	const int32 NumVertices = (int32)VertexIDBuffer->Desc.NumElements;

	FRDGBufferRef Positions = nullptr;
	if (DerivedPositions.IsValid())
	{
		Positions = GraphBuilder.RegisterExternalBuffer(DerivedPositions);
	}
	else
	{
		Positions = GraphBuilder.CreateBuffer(
			FRDGBufferDesc::CreateBufferDesc(sizeof(float), NumVertices * 3), Name);
		DerivedPositions = GraphBuilder.ConvertToExternalBuffer(Positions);
	}

	TShaderMapRef<FDynamicMeshSelectableDeriveRenderablePositionsCS> ComputeShader(
		GetGlobalShaderMap(GMaxRHIShaderPlatform));

	FDynamicMeshSelectableDeriveRenderablePositionsCS::FParameters* Parameters =
		GraphBuilder.AllocParameters<FDynamicMeshSelectableDeriveRenderablePositionsCS::FParameters>();
	Parameters->NumRenderableVertices = (uint32)NumVertices;

	Parameters->MeshPositions = GraphBuilder.CreateSRV(MeshPositions, PF_R32_FLOAT);
	Parameters->MeshVertexIDPerRenderableVertex = GraphBuilder.CreateSRV(VertexIDBuffer, PF_R32_UINT);

	Parameters->OutRenderablePositions = GraphBuilder.CreateUAV(Positions, PF_R32_FLOAT);

	FComputeShaderUtils::AddPass(
		GraphBuilder,
		RDG_EVENT_NAME("DynamicMeshSelectables.DerivePositions"),
		ComputeShader,
		Parameters,
		FComputeShaderUtils::GetGroupCount(
			NumVertices, FDynamicMeshSelectableDeriveRenderablePositionsCS::ThreadGroupSize));
}

static TArray<uint32> BuildSelectablePerTriangleCorner(
	const FDynamicMesh3& Mesh, TConstArrayView<int32> SelectablePerVertexID)
{
	TArray<uint32> SelectablePerTriangleCorner;
	SelectablePerTriangleCorner.Reserve(Mesh.TriangleCount() * 3);

	for (int32 TriangleID : Mesh.TriangleIndicesItr())
	{
		const FIndex3i Triangle = Mesh.GetTriangle(TriangleID);
		SelectablePerTriangleCorner.Add((uint32)SelectablePerVertexID[Triangle.A]);
		SelectablePerTriangleCorner.Add((uint32)SelectablePerVertexID[Triangle.B]);
		SelectablePerTriangleCorner.Add((uint32)SelectablePerVertexID[Triangle.C]);
	}

	return SelectablePerTriangleCorner;
}

static TArray<uint32> BuildSelectablePerTriangleEdge(
	const FDynamicMesh3& Mesh, TConstArrayView<int32> SelectablePerEdgeID)
{
	TArray<uint32> SelectablePerTriangleEdge;
	SelectablePerTriangleEdge.Reserve(Mesh.TriangleCount() * 3);

	for (int32 TriangleID : Mesh.TriangleIndicesItr())
	{
		const FIndex3i TriangleEdges = Mesh.GetTriEdges(TriangleID);
		SelectablePerTriangleEdge.Add((uint32)SelectablePerEdgeID[TriangleEdges.A]);
		SelectablePerTriangleEdge.Add((uint32)SelectablePerEdgeID[TriangleEdges.B]);
		SelectablePerTriangleEdge.Add((uint32)SelectablePerEdgeID[TriangleEdges.C]);
	}

	return SelectablePerTriangleEdge;
}

} // namespace DynamicMeshSelectablesLocals

using namespace DynamicMeshSelectablesLocals;

bool IsDeformationOnlyChange(const FDynamicMeshChangeInfo& ChangeInfo)
{
	return ChangeInfo.Type == EDynamicMeshChangeType::MeshVertexChange
		|| ChangeInfo.Type == EDynamicMeshChangeType::DeformationEdit;
}

void FDynamicMeshSelectables::FMeshData::FRenderData::UploadTopology_RenderThread(
	FRDGBuilder& GraphBuilder, TConstArrayView<uint32> MeshVertexIDs)
{
	check(IsInRenderingThread());
	check(MeshVertexIDs.Num() % 3 == 0);

	UploadBuffer(GraphBuilder, MeshVertexIDs, MeshIndexBuffer, TEXT("DynamicMeshSelectables.MeshIndexBuffer"));
}

void FDynamicMeshSelectables::FMeshData::FRenderData::UploadPositions_RenderThread(
	FRDGBuilder& GraphBuilder, TConstArrayView<float> Positions)
{
	check(IsInRenderingThread());

	FRDGBufferRef MeshPositions = nullptr;
	if (PositionPerVertexID.IsValid())
	{
		MeshPositions = GraphBuilder.RegisterExternalBuffer(PositionPerVertexID);
		check(MeshPositions->Desc.NumElements == static_cast<uint32>(Positions.Num()));

		GraphBuilder.QueueBufferUpload(MeshPositions, Positions);
	}
	else
	{
		MeshPositions = UploadBuffer(GraphBuilder, Positions, TEXT("DynamicMeshSelectables.PositionPerVertexID"));
		PositionPerVertexID = GraphBuilder.ConvertToExternalBuffer(MeshPositions);
	}

	DerivePositions(
		GraphBuilder, MeshPositions, MeshIndexBuffer,
		VertexPositionsPerTriangleCorner, TEXT("DynamicMeshSelectables.VertexPositionsPerTriangleCorner"));

	DerivePositions(
		GraphBuilder, MeshPositions, VertexIDPerSelectableVertex,
		VertexPositionsPerSelectableVertex, TEXT("DynamicMeshSelectables.VertexPositionsPerSelectableVertex"));

	DerivePositions(
		GraphBuilder, MeshPositions, VertexIDPairPerSelectableEdge,
		VertexPositionsPerSelectableEdge, TEXT("DynamicMeshSelectables.VertexPositionsPerSelectableEdge"));

	DerivePositions(
		GraphBuilder, MeshPositions, VertexIDPerSelectablePolygroupCorner,
		VertexPositionsPerSelectablePolygroupCorner, TEXT("DynamicMeshSelectables.VertexPositionsPerSelectablePolygroupCorner"));

	DerivePositions(
		GraphBuilder, MeshPositions, VertexIDPairPerPolygroupEdgeSegment,
		VertexPositionsPerPolygroupEdgeSegment, TEXT("DynamicMeshSelectables.VertexPositionsPerPolygroupEdgeSegment"));
}

FRDGBufferRef FDynamicMeshSelectables::FMeshData::FRenderData::RegisterPositions_RenderThread(FRDGBuilder& GraphBuilder) const
{
	check(IsInRenderingThread());

	return GraphBuilder.RegisterExternalBuffer(PositionPerVertexID);
}

FRDGBufferRef FDynamicMeshSelectableBitMaskGPU::AllocateForFill_RenderThread(FRDGBuilder& GraphBuilder)
{
	check(Buffer.IsValid() == false);

	FRDGBufferRef Allocated = GraphBuilder.CreateBuffer(
		FRDGBufferDesc::CreateStructuredDesc(sizeof(uint32), NumWords()),
		TEXT("DynamicMeshSelectables.SelectableBitMask"));

	Buffer = GraphBuilder.ConvertToExternalBuffer(Allocated);

	return Allocated;
}

FRDGBufferRef FDynamicMeshSelectableBitMaskGPU::Register_RenderThread(FRDGBuilder& GraphBuilder) const
{
	if (ensure(Buffer.IsValid()) == false)
	{
		return nullptr;
	}

	return GraphBuilder.RegisterExternalBuffer(Buffer);
}

bool FDynamicMeshSelectables::IsGPUSupported()
{
	return GUsingNullRHI == false && GMaxRHIFeatureLevel >= ERHIFeatureLevel::ES3_1;
}

bool FDynamicMeshSelectables::IsModeSupported(const FSelectionMode& Mode)
{
	return (Mode.TopologyType == EGeometryTopologyType::Triangle || Mode.TopologyType == EGeometryTopologyType::Polygroup)
		&& (Mode.ElementType == EGeometryElementType::Vertex || Mode.ElementType == EGeometryElementType::Edge
			|| Mode.ElementType == EGeometryElementType::Face);
}

FDynamicMeshSelectables::FDynamicMeshSelectables(
	TUniqueFunction<const FDynamicMesh3*()> InGetMeshFunc,
	TUniqueFunction<const FGroupTopology*()> InGetGroupTopologyFunc)
	: GetMeshFunc(MoveTemp(InGetMeshFunc))
	, GetGroupTopologyFunc(MoveTemp(InGetGroupTopologyFunc))
{
}

void FDynamicMeshSelectables::HandleMeshChanged(const FDynamicMeshChangeInfo& ChangeInfo)
{
	check(IsInGameThread());

	if (IsDeformationOnlyChange(ChangeInfo))
	{
		UploadPositions();
	}
	else
	{
		MeshData = FMeshData();
	}

	Changed.Broadcast(ChangeInfo, *this);
}

void FDynamicMeshSelectables::UploadPositions()
{
	check(IsInGameThread());

	if (MeshData.RenderData.IsValid() == false)
	{
		return;
	}

	ENQUEUE_RENDER_COMMAND(DynamicMeshSelectablesUploadPositions)(
		[MeshRenderData = MeshData.RenderData, Positions = BuildPositionPerVertexID()](FRHICommandListImmediate& CommandList)
		{
			FRDGBuilder GraphBuilder(CommandList);
			MeshRenderData->UploadPositions_RenderThread(GraphBuilder, MakeConstArrayView(Positions));
			GraphBuilder.Execute();
		});
}

FDynamicMeshSelectableBitMaskGPURef FDynamicMeshSelectables::MakeMask(const FGeometrySelection& Selection)
{
	check(IsInGameThread());

	const FSelectionMode Mode(Selection);
	const FDynamicMeshSelectableModeData& ModeData = GetModeData(Mode);
	const FDynamicMesh3* Mesh = GetMeshFunc();

	TArray<uint32> Words;
	Words.Init(0u, FMath::Max(1, FMath::DivideAndRoundUp(ModeData.NumSelectables, 32)));

	for (const uint64 Encoded : Selection.Selection)
	{
		const int32 SelectableIndex = MeshData.ConvertGeoSelectionIDToSelectable(Mode, FGeoSelectionID(Encoded), Mesh);
		if (SelectableIndex >= 0 && SelectableIndex < ModeData.NumSelectables)
		{
			Words[SelectableIndex >> 5] |= 1u << (SelectableIndex & 31);
		}
	}

	FDynamicMeshSelectableBitMaskGPURef Mask =
		MakeShared<FDynamicMeshSelectableBitMaskGPU, ESPMode::ThreadSafe>(Words.Num());

	ENQUEUE_RENDER_COMMAND(DynamicMeshSelectablesUploadMask)(
		[Mask, Words = MoveTemp(Words)](FRHICommandListImmediate& RHICmdList)
		{
			FRDGBuilder GraphBuilder(RHICmdList);
			FRDGBufferRef Buffer = Mask->AllocateForFill_RenderThread(GraphBuilder);
			GraphBuilder.QueueBufferUpload(Buffer, MakeConstArrayView(Words));
			GraphBuilder.Execute();
		});

	return Mask;
}

FDynamicMeshSelectables::FMeshData::FRenderDataRef FDynamicMeshSelectables::GetMeshRenderData()
{
	if (MeshData.RenderData.IsValid())
	{
		return MeshData.RenderData.ToSharedRef();
	}

	TArray<uint32> VertexIDs;
	const FDynamicMesh3* Mesh = GetMeshFunc();
	if (Mesh != nullptr)
	{
		VertexIDs.Reserve(Mesh->TriangleCount() * 3);
		for (int32 TriangleID : Mesh->TriangleIndicesItr())
		{
			const FIndex3i Triangle = Mesh->GetTriangle(TriangleID);
			VertexIDs.Add((uint32)Triangle.A);
			VertexIDs.Add((uint32)Triangle.B);
			VertexIDs.Add((uint32)Triangle.C);
		}
	}

	FMeshData::FRenderDataRef Created =
		MakeShared<FMeshData::FRenderData, ESPMode::ThreadSafe>();

	MeshData.RenderData = Created;

	ENQUEUE_RENDER_COMMAND(DynamicMeshSelectablesUploadMeshData)(
		[Created, VertexIDs = MoveTemp(VertexIDs), Positions = BuildPositionPerVertexID()](
			FRHICommandListImmediate& CommandList)
		{
			FRDGBuilder GraphBuilder(CommandList);
			Created->UploadTopology_RenderThread(GraphBuilder, MakeConstArrayView(VertexIDs));
			Created->UploadPositions_RenderThread(GraphBuilder, MakeConstArrayView(Positions));
			GraphBuilder.Execute();
		});

	return Created;
}

const FDynamicMeshSelectableModeData& FDynamicMeshSelectables::GetModeData(const FSelectionMode& Mode)
{
	check(IsInGameThread());
	checkf(IsModeSupported(Mode), TEXT("Check IsModeSupported before requesting mode data"));

	if (const TUniquePtr<FDynamicMeshSelectableModeData>* Existing = MeshData.ModeDatas.Find(Mode))
	{
		return **Existing;
	}

	const FDynamicMesh3* Mesh = GetMeshFunc();
	check(Mesh != nullptr);

	TUniquePtr<FDynamicMeshSelectableModeData> ModeData;

	if (Mode.TopologyType == EGeometryTopologyType::Triangle)
	{
		switch (Mode.ElementType)
		{
		case EGeometryElementType::Vertex:
			ModeData = BuildTriangleVertexModeData(*Mesh);
			break;
		case EGeometryElementType::Edge:
			ModeData = BuildTriangleEdgeModeData(*Mesh);
			break;
		case EGeometryElementType::Face:
			ModeData = BuildTriangleFaceModeData(*Mesh);
			break;
		default:
			checkNoEntry();
			break;
		}
	}
	else
	{
		const FGroupTopology* Topology = GetGroupTopologyFunc();
		check(Topology != nullptr && Topology->GetMesh() == Mesh);

		switch (Mode.ElementType)
		{
		case EGeometryElementType::Vertex:
			ModeData = BuildPolygroupVertexModeData(*Mesh, *Topology);
			break;
		case EGeometryElementType::Edge:
			ModeData = BuildPolygroupEdgeModeData(*Mesh, *Topology);
			break;
		case EGeometryElementType::Face:
			ModeData = BuildPolygroupFaceModeData(*Mesh, *Topology);
			break;
		default:
			checkNoEntry();
			break;
		}
	}

	ENQUEUE_RENDER_COMMAND(DynamicMeshSelectablesSetTrianglePositions)(
		[MeshRenderData = GetMeshRenderData(), ModeRenderData = ModeData->RenderData](FRHICommandListImmediate&)
		{
			check(IsInRenderingThread());

			ModeRenderData->TrianglePositions = MeshRenderData->VertexPositionsPerTriangleCorner;
		});

	return *MeshData.ModeDatas.Add(Mode, MoveTemp(ModeData));
}

TArray<float> FDynamicMeshSelectables::BuildPositionPerVertexID() const
{
	TArray<float> Positions;
	const FDynamicMesh3* Mesh = GetMeshFunc();
	if (Mesh == nullptr)
	{
		Positions.SetNumZeroed(3);

		return Positions;
	}

	Positions.SetNumZeroed(FMath::Max(1, Mesh->MaxVertexID()) * 3);

	for (int32 VertexID : Mesh->VertexIndicesItr())
	{
		const FVector3d Position = Mesh->GetVertex(VertexID);
		Positions[VertexID * 3 + 0] = (float)Position.X;
		Positions[VertexID * 3 + 1] = (float)Position.Y;
		Positions[VertexID * 3 + 2] = (float)Position.Z;
	}

	return Positions;
}

int32 FDynamicMeshSelectables::FMeshData::ConvertGeoSelectionIDToSelectable(
	const FSelectionMode& Mode, FGeoSelectionID SelectionIdentifier, const FDynamicMesh3* Mesh) const
{
	check(IsInGameThread());

	if (Mode.TopologyType == EGeometryTopologyType::Triangle)
	{
		const int32 GeometryIdentifier = static_cast<int32>(SelectionIdentifier.GeometryID);
		switch (Mode.ElementType)
		{
		case EGeometryElementType::Vertex:
			return SelectableVertexPerMeshID.IsValidIndex(GeometryIdentifier)
				? SelectableVertexPerMeshID[GeometryIdentifier]
				: INDEX_NONE;
		case EGeometryElementType::Edge:
		{
			const FMeshTriEdgeID TriangleEdgeIdentifier(SelectionIdentifier.GeometryID);
			if (Mesh == nullptr || Mesh->IsTriangle(TriangleEdgeIdentifier.TriangleID) == false
				|| TriangleEdgeIdentifier.TriEdgeIndex >= 3)
			{
				return INDEX_NONE;
			}

			const int32 MeshEdgeIdentifier = Mesh->GetTriEdge(
				TriangleEdgeIdentifier.TriangleID, TriangleEdgeIdentifier.TriEdgeIndex);
			return SelectableEdgePerMeshID.IsValidIndex(MeshEdgeIdentifier)
				? SelectableEdgePerMeshID[MeshEdgeIdentifier]
				: INDEX_NONE;
		}
		case EGeometryElementType::Face:
			return SelectableFacePerMeshID.IsValidIndex(GeometryIdentifier)
				? SelectableFacePerMeshID[GeometryIdentifier]
				: INDEX_NONE;
		default:
			break;
		}
	}
	else if (Mode.TopologyType == EGeometryTopologyType::Polygroup)
	{
		const int32 TopologyIdentifier = static_cast<int32>(SelectionIdentifier.TopologyID);
		switch (Mode.ElementType)
		{
		case EGeometryElementType::Vertex:
			return SelectablePerCornerID.IsValidIndex(TopologyIdentifier)
				? SelectablePerCornerID[TopologyIdentifier]
				: INDEX_NONE;
		case EGeometryElementType::Edge:
			return SelectablePerGroupEdgeID.IsValidIndex(TopologyIdentifier)
				? SelectablePerGroupEdgeID[TopologyIdentifier]
				: INDEX_NONE;
		case EGeometryElementType::Face:
		{
			const int32* SelectableIndex = GroupIDToSelectable.Find(TopologyIdentifier);
			return SelectableIndex != nullptr ? *SelectableIndex : INDEX_NONE;
		}
		default:
			break;
		}
	}

	return INDEX_NONE;
}

TUniquePtr<FDynamicMeshSelectableModeData> FDynamicMeshSelectables::BuildTriangleVertexModeData(const FDynamicMesh3& Mesh)
{
	FMeshData::FRenderDataRef MeshRenderData = GetMeshRenderData();

	TUniquePtr<FDynamicMeshSelectableModeData> ModeData = MakeUnique<FDynamicMeshSelectableModeData>(
		EGeometryTopologyType::Triangle, EGeometryElementType::Vertex, Mesh.VertexCount());
	const FDynamicMeshSelectableModeData& Data = *ModeData;

	TArray<uint32> MeshVertexIDs;
	MeshVertexIDs.Reserve(Data.NumSelectables);

	TArray<uint32> SelectablePerRenderable;
	SelectablePerRenderable.Reserve(Data.NumSelectables);

	TArray<int32>& SelectablePerMeshID = MeshData.SelectableVertexPerMeshID;
	SelectablePerMeshID.Init(INDEX_NONE, Mesh.MaxVertexID());

	for (int32 VertexID : Mesh.VertexIndicesItr())
	{
		const int32 SelectableIndex = MeshVertexIDs.Num();
		MeshVertexIDs.Add((uint32)VertexID);
		SelectablePerRenderable.Add((uint32)SelectableIndex);
		SelectablePerMeshID[VertexID] = SelectableIndex;
	}

	TArray<uint32> SelectablePerTriangleCorner = BuildSelectablePerTriangleCorner(Mesh, SelectablePerMeshID);

	ENQUEUE_RENDER_COMMAND(DynamicMeshSelectablesUploadMappings)(
		[MeshRenderData, ModeRenderData = Data.RenderData,
			MeshVertexIDs = MoveTemp(MeshVertexIDs),
			SelectablePerRenderable = MoveTemp(SelectablePerRenderable),
			SelectablePerTriangleCorner = MoveTemp(SelectablePerTriangleCorner)](FRHICommandListImmediate& CommandList)
		{
			FRDGBuilder GraphBuilder(CommandList);

			UploadBuffer(
				GraphBuilder, MakeConstArrayView(MeshVertexIDs),
				MeshRenderData->VertexIDPerSelectableVertex, TEXT("DynamicMeshSelectables.VertexIDPerSelectableVertex"));

			DerivePositions(
				GraphBuilder, MeshRenderData->RegisterPositions_RenderThread(GraphBuilder), MeshRenderData->VertexIDPerSelectableVertex,
				MeshRenderData->VertexPositionsPerSelectableVertex, TEXT("DynamicMeshSelectables.VertexPositionsPerSelectableVertex"));

			UploadBuffer(
				GraphBuilder, MakeConstArrayView(SelectablePerRenderable),
				MeshRenderData->SelectableVertexPerRenderable, TEXT("DynamicMeshSelectables.SelectableVertexPerRenderable"));

			UploadBuffer(
				GraphBuilder, MakeConstArrayView(SelectablePerTriangleCorner),
				MeshRenderData->SelectableVertexPerTriangleCorner, TEXT("DynamicMeshSelectables.SelectableVertexPerTriangleCorner"));

			GraphBuilder.Execute();

			if (MeshRenderData->SelectableVertexPerTriangleCorner.IsValid())
			{
				ModeRenderData->AddSelectableVisibilityPassesFunc =
					[MeshPositions = MeshRenderData->PositionPerVertexID,
						TriangleVertices = MeshRenderData->MeshIndexBuffer,
						SelectablePerTriangleCorner = MeshRenderData->SelectableVertexPerTriangleCorner](
						FRDGBuilder& GraphBuilder,
						const FDynamicMeshSelectableVisibilityInputs& Inputs,
						const FDynamicMeshSelectionVisibilityBuffer& VisibilityBuffer,
						FRDGBufferRef OutputBuffer)
					{
						check(IsInRenderingThread());

						AddDynamicMeshSelectableTriangleCornerVisibilityPass(
							GraphBuilder, Inputs, VisibilityBuffer,
							GraphBuilder.RegisterExternalBuffer(MeshPositions),
							GraphBuilder.RegisterExternalBuffer(TriangleVertices),
							GraphBuilder.RegisterExternalBuffer(SelectablePerTriangleCorner), OutputBuffer);
					};
			}

			if (MeshRenderData->VertexPositionsPerSelectableVertex.IsValid() && MeshRenderData->SelectableVertexPerRenderable.IsValid())
			{
				ModeRenderData->AddOverlayPassesFunc =
					[RenderablePositions = MeshRenderData->VertexPositionsPerSelectableVertex,
						SelectablePerRenderable = MeshRenderData->SelectableVertexPerRenderable](
						FRDGBuilder& GraphBuilder,
						const FSceneView& View,
						const FDynamicMeshSelectableOverlayInputs& Inputs)
					{
						check(IsInRenderingThread());

						AddDynamicMeshSelectablePointOverlayPass(
							GraphBuilder, View, Inputs,
							GraphBuilder.RegisterExternalBuffer(RenderablePositions),
							GraphBuilder.RegisterExternalBuffer(SelectablePerRenderable));
					};
			}
		});

	return ModeData;
}

TUniquePtr<FDynamicMeshSelectableModeData> FDynamicMeshSelectables::BuildTriangleEdgeModeData(const FDynamicMesh3& Mesh)
{
	FMeshData::FRenderDataRef MeshRenderData = GetMeshRenderData();

	TUniquePtr<FDynamicMeshSelectableModeData> ModeData = MakeUnique<FDynamicMeshSelectableModeData>(
		EGeometryTopologyType::Triangle, EGeometryElementType::Edge, Mesh.EdgeCount());
	const FDynamicMeshSelectableModeData& Data = *ModeData;

	TArray<uint32> MeshVertexIDs;
	MeshVertexIDs.Reserve(Data.NumSelectables * 2);

	TArray<uint32> SelectablePerRenderable;
	SelectablePerRenderable.Reserve(Data.NumSelectables);

	TArray<int32>& SelectablePerMeshID = MeshData.SelectableEdgePerMeshID;
	SelectablePerMeshID.Init(INDEX_NONE, Mesh.MaxEdgeID());

	for (int32 EdgeID : Mesh.EdgeIndicesItr())
	{
		const int32 SelectableIndex = SelectablePerRenderable.Num();
		const FIndex2i EdgeVertices = Mesh.GetEdgeV(EdgeID);
		MeshVertexIDs.Add((uint32)EdgeVertices.A);
		MeshVertexIDs.Add((uint32)EdgeVertices.B);
		SelectablePerRenderable.Add((uint32)SelectableIndex);
		SelectablePerMeshID[EdgeID] = SelectableIndex;
	}

	TArray<uint32> SelectablePerTriangleEdge = BuildSelectablePerTriangleEdge(Mesh, SelectablePerMeshID);

	ENQUEUE_RENDER_COMMAND(DynamicMeshSelectablesUploadMappings)(
		[MeshRenderData,
			MeshVertexIDs = MoveTemp(MeshVertexIDs),
			SelectablePerRenderable = MoveTemp(SelectablePerRenderable),
			SelectablePerTriangleEdge = MoveTemp(SelectablePerTriangleEdge)](FRHICommandListImmediate& CommandList)
		{
			FRDGBuilder GraphBuilder(CommandList);

			UploadBuffer(
				GraphBuilder, MakeConstArrayView(MeshVertexIDs),
				MeshRenderData->VertexIDPairPerSelectableEdge, TEXT("DynamicMeshSelectables.VertexIDPairPerSelectableEdge"));

			DerivePositions(
				GraphBuilder, MeshRenderData->RegisterPositions_RenderThread(GraphBuilder), MeshRenderData->VertexIDPairPerSelectableEdge,
				MeshRenderData->VertexPositionsPerSelectableEdge, TEXT("DynamicMeshSelectables.VertexPositionsPerSelectableEdge"));

			UploadBuffer(
				GraphBuilder, MakeConstArrayView(SelectablePerRenderable),
				MeshRenderData->SelectableEdgePerRenderable, TEXT("DynamicMeshSelectables.SelectableEdgePerRenderable"));

			UploadBuffer(
				GraphBuilder, MakeConstArrayView(SelectablePerTriangleEdge),
				MeshRenderData->SelectableEdgePerTriangleEdge, TEXT("DynamicMeshSelectables.SelectableEdgePerTriangleEdge"));

			GraphBuilder.Execute();
		});

	return ModeData;
}

TUniquePtr<FDynamicMeshSelectableModeData> FDynamicMeshSelectables::BuildTriangleFaceModeData(const FDynamicMesh3& Mesh)
{
	FMeshData::FRenderDataRef MeshRenderData = GetMeshRenderData();

	TUniquePtr<FDynamicMeshSelectableModeData> ModeData = MakeUnique<FDynamicMeshSelectableModeData>(
		EGeometryTopologyType::Triangle, EGeometryElementType::Face, Mesh.TriangleCount());
	const FDynamicMeshSelectableModeData& Data = *ModeData;

	TArray<uint32> SelectablePerRenderable;
	SelectablePerRenderable.Reserve(Data.NumSelectables);

	TArray<int32>& SelectablePerMeshID = MeshData.SelectableFacePerMeshID;
	SelectablePerMeshID.Init(INDEX_NONE, Mesh.MaxTriangleID());

	for (int32 TriangleID : Mesh.TriangleIndicesItr())
	{
		const int32 SelectableIndex = SelectablePerRenderable.Num();
		SelectablePerRenderable.Add((uint32)SelectableIndex);
		SelectablePerMeshID[TriangleID] = SelectableIndex;
	}

	ENQUEUE_RENDER_COMMAND(DynamicMeshSelectablesUploadMappings)(
		[MeshRenderData,
			SelectablePerRenderable = MoveTemp(SelectablePerRenderable)](FRHICommandListImmediate& CommandList)
		{
			FRDGBuilder GraphBuilder(CommandList);

			UploadBuffer(
				GraphBuilder, MakeConstArrayView(SelectablePerRenderable),
				MeshRenderData->SelectableFacePerTriangle, TEXT("DynamicMeshSelectables.SelectableFacePerTriangle"));

			GraphBuilder.Execute();
		});

	return ModeData;
}

TUniquePtr<FDynamicMeshSelectableModeData> FDynamicMeshSelectables::BuildPolygroupVertexModeData(
	const FDynamicMesh3& Mesh, const FGroupTopology& Topology)
{
	FMeshData::FRenderDataRef MeshRenderData = GetMeshRenderData();

	TUniquePtr<FDynamicMeshSelectableModeData> ModeData = MakeUnique<FDynamicMeshSelectableModeData>(
		EGeometryTopologyType::Polygroup, EGeometryElementType::Vertex, Topology.Corners.Num());
	const FDynamicMeshSelectableModeData& Data = *ModeData;

	TArray<uint32> MeshVertexIDs;
	MeshVertexIDs.Reserve(Data.NumSelectables);

	TArray<uint32> SelectablePerRenderable;
	SelectablePerRenderable.Reserve(Data.NumSelectables);

	TArray<int32> SelectablePerMeshID;
	SelectablePerMeshID.Init(INDEX_NONE, Mesh.MaxVertexID());
	MeshData.SelectablePerCornerID.SetNumUninitialized(Data.NumSelectables);

	for (int32 CornerIndex = 0; CornerIndex < Topology.Corners.Num(); ++CornerIndex)
	{
		const int32 MeshVertexID = Topology.Corners[CornerIndex].VertexID;
		MeshVertexIDs.Add((uint32)MeshVertexID);
		SelectablePerRenderable.Add((uint32)CornerIndex);
		SelectablePerMeshID[MeshVertexID] = CornerIndex;
		MeshData.SelectablePerCornerID[CornerIndex] = CornerIndex;
	}

	TArray<uint32> SelectablePerTriangleCorner = BuildSelectablePerTriangleCorner(Mesh, SelectablePerMeshID);

	ENQUEUE_RENDER_COMMAND(DynamicMeshSelectablesUploadMappings)(
		[MeshRenderData,
			MeshVertexIDs = MoveTemp(MeshVertexIDs),
			SelectablePerRenderable = MoveTemp(SelectablePerRenderable),
			SelectablePerTriangleCorner = MoveTemp(SelectablePerTriangleCorner)](FRHICommandListImmediate& CommandList)
		{
			FRDGBuilder GraphBuilder(CommandList);

			UploadBuffer(
				GraphBuilder, MakeConstArrayView(MeshVertexIDs),
				MeshRenderData->VertexIDPerSelectablePolygroupCorner, TEXT("DynamicMeshSelectables.VertexIDPerSelectablePolygroupCorner"));

			DerivePositions(
				GraphBuilder, MeshRenderData->RegisterPositions_RenderThread(GraphBuilder), MeshRenderData->VertexIDPerSelectablePolygroupCorner,
				MeshRenderData->VertexPositionsPerSelectablePolygroupCorner, TEXT("DynamicMeshSelectables.VertexPositionsPerSelectablePolygroupCorner"));

			UploadBuffer(
				GraphBuilder, MakeConstArrayView(SelectablePerRenderable),
				MeshRenderData->SelectablePolygroupCornerPerRenderable, TEXT("DynamicMeshSelectables.SelectablePolygroupCornerPerRenderable"));

			UploadBuffer(
				GraphBuilder, MakeConstArrayView(SelectablePerTriangleCorner),
				MeshRenderData->SelectablePolygroupCornerPerTriangleCorner, TEXT("DynamicMeshSelectables.SelectablePolygroupCornerPerTriangleCorner"));

			GraphBuilder.Execute();
		});

	return ModeData;
}

TUniquePtr<FDynamicMeshSelectableModeData> FDynamicMeshSelectables::BuildPolygroupEdgeModeData(
	const FDynamicMesh3& Mesh, const FGroupTopology& Topology)
{
	FMeshData::FRenderDataRef MeshRenderData = GetMeshRenderData();

	TUniquePtr<FDynamicMeshSelectableModeData> ModeData = MakeUnique<FDynamicMeshSelectableModeData>(
		EGeometryTopologyType::Polygroup, EGeometryElementType::Edge, Topology.Edges.Num());
	const FDynamicMeshSelectableModeData& Data = *ModeData;

	TArray<uint32> MeshVertexIDs;

	TArray<uint32> SelectablePerRenderable;

	TArray<int32> SelectablePerMeshID;
	SelectablePerMeshID.Init(INDEX_NONE, Mesh.MaxEdgeID());
	MeshData.SelectablePerGroupEdgeID.SetNumUninitialized(Data.NumSelectables);

	for (int32 GroupEdgeIndex = 0; GroupEdgeIndex < Topology.Edges.Num(); ++GroupEdgeIndex)
	{
		MeshData.SelectablePerGroupEdgeID[GroupEdgeIndex] = GroupEdgeIndex;

		for (int32 MeshEdgeID : Topology.Edges[GroupEdgeIndex].Span.Edges)
		{
			const FIndex2i EdgeVertices = Mesh.GetEdgeV(MeshEdgeID);
			MeshVertexIDs.Add((uint32)EdgeVertices.A);
			MeshVertexIDs.Add((uint32)EdgeVertices.B);
			SelectablePerRenderable.Add((uint32)GroupEdgeIndex);
			SelectablePerMeshID[MeshEdgeID] = GroupEdgeIndex;
		}
	}

	TArray<uint32> SelectablePerTriangleEdge = BuildSelectablePerTriangleEdge(Mesh, SelectablePerMeshID);

	ENQUEUE_RENDER_COMMAND(DynamicMeshSelectablesUploadMappings)(
		[MeshRenderData,
			MeshVertexIDs = MoveTemp(MeshVertexIDs),
			SelectablePerRenderable = MoveTemp(SelectablePerRenderable),
			SelectablePerTriangleEdge = MoveTemp(SelectablePerTriangleEdge)](FRHICommandListImmediate& CommandList)
		{
			FRDGBuilder GraphBuilder(CommandList);

			UploadBuffer(
				GraphBuilder, MakeConstArrayView(MeshVertexIDs),
				MeshRenderData->VertexIDPairPerPolygroupEdgeSegment, TEXT("DynamicMeshSelectables.VertexIDPairPerPolygroupEdgeSegment"));

			DerivePositions(
				GraphBuilder, MeshRenderData->RegisterPositions_RenderThread(GraphBuilder), MeshRenderData->VertexIDPairPerPolygroupEdgeSegment,
				MeshRenderData->VertexPositionsPerPolygroupEdgeSegment, TEXT("DynamicMeshSelectables.VertexPositionsPerPolygroupEdgeSegment"));

			UploadBuffer(
				GraphBuilder, MakeConstArrayView(SelectablePerRenderable),
				MeshRenderData->SelectablePolygroupEdgePerSegment, TEXT("DynamicMeshSelectables.SelectablePolygroupEdgePerSegment"));

			UploadBuffer(
				GraphBuilder, MakeConstArrayView(SelectablePerTriangleEdge),
				MeshRenderData->SelectablePolygroupEdgePerTriangleEdge, TEXT("DynamicMeshSelectables.SelectablePolygroupEdgePerTriangleEdge"));

			GraphBuilder.Execute();
		});

	return ModeData;
}

TUniquePtr<FDynamicMeshSelectableModeData> FDynamicMeshSelectables::BuildPolygroupFaceModeData(
	const FDynamicMesh3& Mesh, const FGroupTopology& Topology)
{
	FMeshData::FRenderDataRef MeshRenderData = GetMeshRenderData();

	TUniquePtr<FDynamicMeshSelectableModeData> ModeData = MakeUnique<FDynamicMeshSelectableModeData>(
		EGeometryTopologyType::Polygroup, EGeometryElementType::Face, Topology.Groups.Num());

	for (int32 GroupIndex = 0; GroupIndex < Topology.Groups.Num(); ++GroupIndex)
	{
		MeshData.GroupIDToSelectable.Add(Topology.Groups[GroupIndex].GroupID, GroupIndex);
	}

	TArray<uint32> SelectablePerRenderable;
	SelectablePerRenderable.Reserve(Mesh.TriangleCount());

	for (int32 TriangleID : Mesh.TriangleIndicesItr())
	{
		SelectablePerRenderable.Add((uint32)MeshData.GroupIDToSelectable.FindChecked(Topology.GetGroupID(TriangleID)));
	}

	ENQUEUE_RENDER_COMMAND(DynamicMeshSelectablesUploadMappings)(
		[MeshRenderData,
			SelectablePerRenderable = MoveTemp(SelectablePerRenderable)](FRHICommandListImmediate& CommandList)
		{
			FRDGBuilder GraphBuilder(CommandList);

			UploadBuffer(
				GraphBuilder, MakeConstArrayView(SelectablePerRenderable),
				MeshRenderData->SelectablePolygroupFacePerTriangle, TEXT("DynamicMeshSelectables.SelectablePolygroupFacePerTriangle"));

			GraphBuilder.Execute();
		});

	return ModeData;
}

} // namespace UE::Geometry
