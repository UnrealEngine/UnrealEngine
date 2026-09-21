// Copyright Epic Games, Inc. All Rights Reserved.

#include "Selection/DynamicMeshSelectables.h"

#include "DynamicMesh/DynamicMesh3.h"
#include "GlobalShader.h"
#include "GroupTopology.h"
#include "Math/Color.h"
#include "MeshModelingToolsetShaders/Selection/DynamicMeshSelectableShaders.h"
#include "PixelFormat.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "RHI.h"
#include "Selection/DynamicMeshSelectableOverlayPass.h"
#include "Selection/DynamicMeshSelectableVisibilityPass.h"
#include "Templates/Function.h"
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

static TArray<uint32> BuildRenderablePerTriangleEdge(
	const FDynamicMesh3& Mesh, TConstArrayView<int32> RenderablePerEdgeID)
{
	TArray<uint32> RenderablePerTriangleEdge;
	RenderablePerTriangleEdge.Reserve(Mesh.TriangleCount() * 3);

	for (int32 TriangleID : Mesh.TriangleIndicesItr())
	{
		const FIndex3i TriangleEdges = Mesh.GetTriEdges(TriangleID);
		RenderablePerTriangleEdge.Add((uint32)RenderablePerEdgeID[TriangleEdges.A]);
		RenderablePerTriangleEdge.Add((uint32)RenderablePerEdgeID[TriangleEdges.B]);
		RenderablePerTriangleEdge.Add((uint32)RenderablePerEdgeID[TriangleEdges.C]);
	}

	return RenderablePerTriangleEdge;
}

using FAddSelectableVisibilityPassesFunc = TFunction<void(
	FRDGBuilder&, const FDynamicMeshSelectableVisibilityInputs&,
	const FDynamicMeshSelectionVisibilityBuffer&, FRDGBufferRef)>;

using FAddOverlayPassesFunc = TFunction<FDynamicMeshSelectableOverlayLayers(
	FRDGBuilder&, const FSceneView&, const FDynamicMeshSelectableOverlayInputs&)>;

[[nodiscard]] static FAddSelectableVisibilityPassesFunc MakePointVisibilityPassesFunc(
	const TRefCountPtr<FRDGPooledBuffer>& RenderablePositions,
	const TRefCountPtr<FRDGPooledBuffer>& SelectablePerRenderable)
{
	check(IsInRenderingThread());

	if (RenderablePositions.IsValid() == false || SelectablePerRenderable.IsValid() == false)
	{
		return {};
	}

	return [RenderablePositions, SelectablePerRenderable](
		FRDGBuilder& GraphBuilder,
		const FDynamicMeshSelectableVisibilityInputs& Inputs,
		const FDynamicMeshSelectionVisibilityBuffer& VisibilityBuffer,
		FRDGBufferRef OutputBuffer)
	{
		check(IsInRenderingThread());

		AddDynamicMeshSelectablePointVisibilityPass(
			GraphBuilder, Inputs, VisibilityBuffer,
			GraphBuilder.RegisterExternalBuffer(RenderablePositions),
			GraphBuilder.RegisterExternalBuffer(SelectablePerRenderable), OutputBuffer);
	};
}

[[nodiscard]] static FRDGTextureRef CreateOverlayLayer(
	FRDGBuilder& GraphBuilder, const FDynamicMeshSelectableOverlayInputs& Inputs, const TCHAR* Name)
{
	FRDGTextureRef OverlayLayer = GraphBuilder.CreateTexture(
		FRDGTextureDesc::Create2D(
			Inputs.VisibilityBuffer.PixelSpace.ViewRect.Size(), PF_FloatRGBA, FClearValueBinding::Transparent,
			TexCreate_RenderTargetable | TexCreate_ShaderResource),
		Name);
	AddClearRenderTargetPass(GraphBuilder, OverlayLayer, FLinearColor::Transparent);
	return OverlayLayer;
}

[[nodiscard]] static FAddOverlayPassesFunc MakePointOverlayPassesFunc(
	const TRefCountPtr<FRDGPooledBuffer>& RenderablePositions,
	const TRefCountPtr<FRDGPooledBuffer>& SelectablePerRenderable,
	const TRefCountPtr<FRDGPooledBuffer>& LineRenderablePositions,
	const TRefCountPtr<FRDGPooledBuffer>& LineSelectablePerRenderable)
{
	check(IsInRenderingThread());

	if (RenderablePositions.IsValid() == false || SelectablePerRenderable.IsValid() == false)
	{
		return {};
	}

	return [RenderablePositions, SelectablePerRenderable, LineRenderablePositions, LineSelectablePerRenderable](
		FRDGBuilder& GraphBuilder,
		const FSceneView& View,
		const FDynamicMeshSelectableOverlayInputs& Inputs)
	{
		check(IsInRenderingThread());

		FDynamicMeshSelectableOverlayLayers OverlayLayers;
		if (LineRenderablePositions.IsValid() && LineSelectablePerRenderable.IsValid())
		{
			OverlayLayers.Add(CreateOverlayLayer(GraphBuilder, Inputs, TEXT("DynamicMeshSelection.LineOverlayLayer")));
			AddDynamicMeshSelectableLineOverlayPass(
				GraphBuilder, View, Inputs, OverlayLayers.Last(),
				GraphBuilder.RegisterExternalBuffer(LineRenderablePositions),
				GraphBuilder.RegisterExternalBuffer(LineSelectablePerRenderable), false);
		}

		OverlayLayers.Add(CreateOverlayLayer(GraphBuilder, Inputs, TEXT("DynamicMeshSelection.PointOverlayLayer")));
		AddDynamicMeshSelectablePointOverlayPass(
			GraphBuilder, View, Inputs, OverlayLayers.Last(),
			GraphBuilder.RegisterExternalBuffer(RenderablePositions),
			GraphBuilder.RegisterExternalBuffer(SelectablePerRenderable));
		return OverlayLayers;
	};
}

[[nodiscard]] static FAddOverlayPassesFunc MakeLineOverlayPassesFunc(
	const TRefCountPtr<FRDGPooledBuffer>& RenderablePositions,
	const TRefCountPtr<FRDGPooledBuffer>& SelectablePerRenderable)
{
	check(IsInRenderingThread());

	if (RenderablePositions.IsValid() == false || SelectablePerRenderable.IsValid() == false)
	{
		return {};
	}

	return [RenderablePositions, SelectablePerRenderable](
		FRDGBuilder& GraphBuilder,
		const FSceneView& View,
		const FDynamicMeshSelectableOverlayInputs& Inputs)
	{
		check(IsInRenderingThread());

		FDynamicMeshSelectableOverlayLayers OverlayLayers;
		OverlayLayers.Add(CreateOverlayLayer(GraphBuilder, Inputs, TEXT("DynamicMeshSelection.LineOverlayLayer")));

		AddDynamicMeshSelectableLineOverlayPass(
			GraphBuilder, View, Inputs, OverlayLayers[0],
			GraphBuilder.RegisterExternalBuffer(RenderablePositions),
			GraphBuilder.RegisterExternalBuffer(SelectablePerRenderable));
		return OverlayLayers;
	};
}

[[nodiscard]] static FAddOverlayPassesFunc MakeFaceOverlayPassesFunc(
	const TRefCountPtr<FRDGPooledBuffer>& RenderablePositions,
	const TRefCountPtr<FRDGPooledBuffer>& SelectablePerRenderable)
{
	check(IsInRenderingThread());

	if (RenderablePositions.IsValid() == false || SelectablePerRenderable.IsValid() == false)
	{
		return {};
	}

	return [RenderablePositions, SelectablePerRenderable](
		FRDGBuilder& GraphBuilder,
		const FSceneView& View,
		const FDynamicMeshSelectableOverlayInputs& Inputs)
	{
		check(IsInRenderingThread());

		FDynamicMeshSelectableOverlayLayers OverlayLayers;
		OverlayLayers.Add(CreateOverlayLayer(GraphBuilder, Inputs, TEXT("DynamicMeshSelection.FaceOverlayLayer")));

		AddDynamicMeshSelectableFaceOverlayPass(
			GraphBuilder, View, Inputs, OverlayLayers.Last(),
			GraphBuilder.RegisterExternalBuffer(RenderablePositions),
			GraphBuilder.RegisterExternalBuffer(SelectablePerRenderable));
		return OverlayLayers;
	};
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
	const FDynamicMeshSelectableModeData& ModeData = GetOrBuildModeData(Mode);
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

FDynamicMeshSelectables::FMeshData::FRenderDataRef FDynamicMeshSelectables::GetOrBuildMeshRenderData()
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

const FDynamicMeshSelectableModeData& FDynamicMeshSelectables::GetOrBuildModeData(const FSelectionMode& Mode)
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
		[MeshRenderData = GetOrBuildMeshRenderData(), ModeRenderData = ModeData->RenderData](FRHICommandListImmediate&)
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
	GetOrBuildModeData(FSelectionMode(EGeometryTopologyType::Triangle, EGeometryElementType::Edge));
	FMeshData::FRenderDataRef MeshRenderData = GetOrBuildMeshRenderData();

	TUniquePtr<FDynamicMeshSelectableModeData> ModeData = MakeUnique<FDynamicMeshSelectableModeData>(Mesh.VertexCount());

	TArray<uint32> MeshVertexIDs;
	MeshVertexIDs.Reserve(ModeData->NumSelectables);

	TArray<uint32> SelectablePerRenderable;
	SelectablePerRenderable.Reserve(ModeData->NumSelectables);

	TArray<int32>& SelectablePerMeshID = MeshData.SelectableVertexPerMeshID;
	SelectablePerMeshID.Init(INDEX_NONE, Mesh.MaxVertexID());

	for (int32 VertexID : Mesh.VertexIndicesItr())
	{
		const int32 SelectableIndex = MeshVertexIDs.Num();
		MeshVertexIDs.Add((uint32)VertexID);
		SelectablePerRenderable.Add((uint32)SelectableIndex);
		SelectablePerMeshID[VertexID] = SelectableIndex;
	}

	ENQUEUE_RENDER_COMMAND(DynamicMeshSelectablesUploadMappings)(
		[MeshRenderData, ModeRenderData = ModeData->RenderData,
			MeshVertexIDs = MoveTemp(MeshVertexIDs),
			SelectablePerRenderable = MoveTemp(SelectablePerRenderable)](FRHICommandListImmediate& CommandList)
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

			GraphBuilder.Execute();

			ModeRenderData->AddSelectableVisibilityPassesFunc = MakePointVisibilityPassesFunc(
				MeshRenderData->VertexPositionsPerSelectableVertex,
				MeshRenderData->SelectableVertexPerRenderable);

			ModeRenderData->AddOverlayPassesFunc = MakePointOverlayPassesFunc(
				MeshRenderData->VertexPositionsPerSelectableVertex,
				MeshRenderData->SelectableVertexPerRenderable,
				MeshRenderData->VertexPositionsPerSelectableEdge,
				MeshRenderData->SelectableEdgePerRenderable);
		});

	return ModeData;
}

TUniquePtr<FDynamicMeshSelectableModeData> FDynamicMeshSelectables::BuildTriangleEdgeModeData(const FDynamicMesh3& Mesh)
{
	FMeshData::FRenderDataRef MeshRenderData = GetOrBuildMeshRenderData();

	TUniquePtr<FDynamicMeshSelectableModeData> ModeData = MakeUnique<FDynamicMeshSelectableModeData>(Mesh.EdgeCount());

	TArray<uint32> MeshVertexIDs;
	MeshVertexIDs.Reserve(ModeData->NumSelectables * FDynamicMeshSelectableOverlayVS::NumVerticesPerLine);

	TArray<uint32> SelectablePerRenderable;
	SelectablePerRenderable.Reserve(ModeData->NumSelectables);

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

	TArray<uint32> RenderablePerTriangleEdge = BuildRenderablePerTriangleEdge(Mesh, SelectablePerMeshID);

	ENQUEUE_RENDER_COMMAND(DynamicMeshSelectablesUploadMappings)(
		[MeshRenderData, ModeRenderData = ModeData->RenderData,
			MeshVertexIDs = MoveTemp(MeshVertexIDs),
			SelectablePerRenderable = MoveTemp(SelectablePerRenderable),
			RenderablePerTriangleEdge = MoveTemp(RenderablePerTriangleEdge)](FRHICommandListImmediate& CommandList)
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
				GraphBuilder, MakeConstArrayView(RenderablePerTriangleEdge),
				MeshRenderData->SelectableEdgePerTriangleEdge, TEXT("DynamicMeshSelectables.SelectableEdgePerTriangleEdge"));

			GraphBuilder.Execute();

			ModeRenderData->AddOverlayPassesFunc = MakeLineOverlayPassesFunc(
				MeshRenderData->VertexPositionsPerSelectableEdge,
				MeshRenderData->SelectableEdgePerRenderable);
		});

	return ModeData;
}

TUniquePtr<FDynamicMeshSelectableModeData> FDynamicMeshSelectables::BuildTriangleFaceModeData(const FDynamicMesh3& Mesh)
{
	FMeshData::FRenderDataRef MeshRenderData = GetOrBuildMeshRenderData();

	TUniquePtr<FDynamicMeshSelectableModeData> ModeData = MakeUnique<FDynamicMeshSelectableModeData>(Mesh.TriangleCount());

	TArray<uint32> SelectablePerRenderable;
	SelectablePerRenderable.Reserve(ModeData->NumSelectables);

	TArray<int32>& SelectablePerMeshID = MeshData.SelectableFacePerMeshID;
	SelectablePerMeshID.Init(INDEX_NONE, Mesh.MaxTriangleID());

	for (int32 TriangleID : Mesh.TriangleIndicesItr())
	{
		const int32 SelectableIndex = SelectablePerRenderable.Num();
		SelectablePerRenderable.Add((uint32)SelectableIndex);
		SelectablePerMeshID[TriangleID] = SelectableIndex;
	}

	ENQUEUE_RENDER_COMMAND(DynamicMeshSelectablesUploadMappings)(
		[MeshRenderData, ModeRenderData = ModeData->RenderData,
			SelectablePerRenderable = MoveTemp(SelectablePerRenderable)](FRHICommandListImmediate& CommandList)
		{
			FRDGBuilder GraphBuilder(CommandList);

			UploadBuffer(
				GraphBuilder, MakeConstArrayView(SelectablePerRenderable),
				MeshRenderData->SelectableFacePerTriangle, TEXT("DynamicMeshSelectables.SelectableFacePerTriangle"));

			GraphBuilder.Execute();

			ModeRenderData->AddOverlayPassesFunc = MakeFaceOverlayPassesFunc(
				MeshRenderData->VertexPositionsPerTriangleCorner, MeshRenderData->SelectableFacePerTriangle);
		});

	return ModeData;
}

TUniquePtr<FDynamicMeshSelectableModeData> FDynamicMeshSelectables::BuildPolygroupVertexModeData(
	const FDynamicMesh3& Mesh, const FGroupTopology& Topology)
{
	GetOrBuildModeData(FSelectionMode(EGeometryTopologyType::Polygroup, EGeometryElementType::Edge));
	FMeshData::FRenderDataRef MeshRenderData = GetOrBuildMeshRenderData();

	TUniquePtr<FDynamicMeshSelectableModeData> ModeData = MakeUnique<FDynamicMeshSelectableModeData>(Topology.Corners.Num());

	TArray<uint32> MeshVertexIDs;
	MeshVertexIDs.Reserve(ModeData->NumSelectables);

	TArray<uint32> SelectablePerRenderable;
	SelectablePerRenderable.Reserve(ModeData->NumSelectables);

	MeshData.SelectablePerCornerID.SetNumUninitialized(ModeData->NumSelectables);

	for (int32 CornerIndex = 0; CornerIndex < Topology.Corners.Num(); ++CornerIndex)
	{
		const int32 MeshVertexID = Topology.Corners[CornerIndex].VertexID;
		MeshVertexIDs.Add((uint32)MeshVertexID);
		SelectablePerRenderable.Add((uint32)CornerIndex);
		MeshData.SelectablePerCornerID[CornerIndex] = CornerIndex;
	}

	ENQUEUE_RENDER_COMMAND(DynamicMeshSelectablesUploadMappings)(
		[MeshRenderData, ModeRenderData = ModeData->RenderData,
			MeshVertexIDs = MoveTemp(MeshVertexIDs),
			SelectablePerRenderable = MoveTemp(SelectablePerRenderable)](FRHICommandListImmediate& CommandList)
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

			GraphBuilder.Execute();

			ModeRenderData->AddSelectableVisibilityPassesFunc = MakePointVisibilityPassesFunc(
				MeshRenderData->VertexPositionsPerSelectablePolygroupCorner,
				MeshRenderData->SelectablePolygroupCornerPerRenderable);

			ModeRenderData->AddOverlayPassesFunc = MakePointOverlayPassesFunc(
				MeshRenderData->VertexPositionsPerSelectablePolygroupCorner,
				MeshRenderData->SelectablePolygroupCornerPerRenderable,
				MeshRenderData->VertexPositionsPerPolygroupEdgeSegment,
				MeshRenderData->SelectablePolygroupEdgePerSegment);
		});

	return ModeData;
}

TUniquePtr<FDynamicMeshSelectableModeData> FDynamicMeshSelectables::BuildPolygroupEdgeModeData(
	const FDynamicMesh3& Mesh, const FGroupTopology& Topology)
{
	FMeshData::FRenderDataRef MeshRenderData = GetOrBuildMeshRenderData();

	TUniquePtr<FDynamicMeshSelectableModeData> ModeData = MakeUnique<FDynamicMeshSelectableModeData>(Topology.Edges.Num());

	TArray<uint32> MeshVertexIDs;

	TArray<uint32> SelectablePerRenderable;
	TArray<int32> RenderablePerEdgeID;
	RenderablePerEdgeID.Init(INDEX_NONE, Mesh.MaxEdgeID());

	MeshData.SelectablePerGroupEdgeID.SetNumUninitialized(ModeData->NumSelectables);

	for (int32 GroupEdgeIndex = 0; GroupEdgeIndex < Topology.Edges.Num(); ++GroupEdgeIndex)
	{
		MeshData.SelectablePerGroupEdgeID[GroupEdgeIndex] = GroupEdgeIndex;

		for (int32 MeshEdgeID : Topology.Edges[GroupEdgeIndex].Span.Edges)
		{
			RenderablePerEdgeID[MeshEdgeID] = SelectablePerRenderable.Num();
			const FIndex2i EdgeVertices = Mesh.GetEdgeV(MeshEdgeID);
			MeshVertexIDs.Add((uint32)EdgeVertices.A);
			MeshVertexIDs.Add((uint32)EdgeVertices.B);
			SelectablePerRenderable.Add((uint32)GroupEdgeIndex);
		}
	}

	TArray<uint32> RenderablePerTriangleEdge = BuildRenderablePerTriangleEdge(Mesh, RenderablePerEdgeID);

	ENQUEUE_RENDER_COMMAND(DynamicMeshSelectablesUploadMappings)(
		[MeshRenderData, ModeRenderData = ModeData->RenderData,
			MeshVertexIDs = MoveTemp(MeshVertexIDs),
			SelectablePerRenderable = MoveTemp(SelectablePerRenderable),
			RenderablePerTriangleEdge = MoveTemp(RenderablePerTriangleEdge)](FRHICommandListImmediate& CommandList)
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
				GraphBuilder, MakeConstArrayView(RenderablePerTriangleEdge),
				MeshRenderData->PolygroupEdgeSegmentPerTriangleEdge, TEXT("DynamicMeshSelectables.PolygroupEdgeSegmentPerTriangleEdge"));

			GraphBuilder.Execute();

			ModeRenderData->AddOverlayPassesFunc = MakeLineOverlayPassesFunc(
				MeshRenderData->VertexPositionsPerPolygroupEdgeSegment,
				MeshRenderData->SelectablePolygroupEdgePerSegment);
		});

	return ModeData;
}

TUniquePtr<FDynamicMeshSelectableModeData> FDynamicMeshSelectables::BuildPolygroupFaceModeData(
	const FDynamicMesh3& Mesh, const FGroupTopology& Topology)
{
	FMeshData::FRenderDataRef MeshRenderData = GetOrBuildMeshRenderData();

	TUniquePtr<FDynamicMeshSelectableModeData> ModeData = MakeUnique<FDynamicMeshSelectableModeData>(Topology.Groups.Num());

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
		[MeshRenderData, ModeRenderData = ModeData->RenderData,
			SelectablePerRenderable = MoveTemp(SelectablePerRenderable)](FRHICommandListImmediate& CommandList)
		{
			FRDGBuilder GraphBuilder(CommandList);

			UploadBuffer(
				GraphBuilder, MakeConstArrayView(SelectablePerRenderable),
				MeshRenderData->SelectablePolygroupFacePerTriangle, TEXT("DynamicMeshSelectables.SelectablePolygroupFacePerTriangle"));

			GraphBuilder.Execute();

			ModeRenderData->AddOverlayPassesFunc = MakeFaceOverlayPassesFunc(
				MeshRenderData->VertexPositionsPerTriangleCorner, MeshRenderData->SelectablePolygroupFacePerTriangle);
		});

	return ModeData;
}

} // namespace UE::Geometry
