// Copyright Epic Games, Inc. All Rights Reserved.

#include "Selection/DynamicMeshSelectables.h"

#include "DynamicMesh/DynamicMesh3.h"
#include "GlobalShader.h"
#include "MeshModelingToolsetShaders/Selection/DynamicMeshSelectableShaders.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "RHI.h"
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

} // namespace DynamicMeshSelectablesLocals

using namespace DynamicMeshSelectablesLocals;

bool IsDeformationOnlyChange(const FDynamicMeshChangeInfo& ChangeInfo)
{
	return ChangeInfo.Type == EDynamicMeshChangeType::MeshVertexChange
		|| ChangeInfo.Type == EDynamicMeshChangeType::DeformationEdit;
}

void FDynamicMeshSelectableModeRenderData::UploadModeData_RenderThread(
	FRDGBuilder& GraphBuilder, TConstArrayView<uint32> InVertexIDPerRenderableVertex,
	TConstArrayView<uint32> InSelectablePerRenderable)
{
	VertexIDPerRenderableVertex = GraphBuilder.ConvertToExternalBuffer(UploadBuffer(
		GraphBuilder, InVertexIDPerRenderableVertex, TEXT("DynamicMeshSelectables.VertexIDPerRenderableVertex")));
	SelectablePerRenderable = GraphBuilder.ConvertToExternalBuffer(UploadBuffer(
		GraphBuilder, InSelectablePerRenderable, TEXT("DynamicMeshSelectables.SelectablePerRenderable")));
}

void FDynamicMeshSelectableModeRenderData::DerivePositions_RenderThread(
	FRDGBuilder& GraphBuilder, FRDGBufferRef PositionPerVertexID)
{
	if (ensure(VertexIDPerRenderableVertex.IsValid()) == false)
	{
		return;
	}

	const int32 NumRenderableVerts = NumRenderables * (int32)NumMeshVertsPerRenderable;

	FRDGBufferRef Positions = nullptr;
	if (PositionPerRenderableVertex.IsValid())
	{
		Positions = GraphBuilder.RegisterExternalBuffer(PositionPerRenderableVertex);
	}
	else
	{
		Positions = GraphBuilder.CreateBuffer(
			FRDGBufferDesc::CreateBufferDesc(sizeof(float), NumRenderableVerts * 3),
			TEXT("DynamicMeshSelectables.PositionPerRenderableVertex"));
		PositionPerRenderableVertex = GraphBuilder.ConvertToExternalBuffer(Positions);
	}

	TShaderMapRef<FDynamicMeshSelectableDeriveRenderablePositionsCS> DeriveCS(
		GetGlobalShaderMap(GMaxRHIShaderPlatform));

	FDynamicMeshSelectableDeriveRenderablePositionsCS::FParameters* Parameters =
		GraphBuilder.AllocParameters<FDynamicMeshSelectableDeriveRenderablePositionsCS::FParameters>();
	Parameters->NumRenderableVerts = (uint32)NumRenderableVerts;
	Parameters->MeshPositions = GraphBuilder.CreateSRV(PositionPerVertexID, PF_R32_FLOAT);
	Parameters->VertexIDPerRenderable = GraphBuilder.CreateSRV(
		GraphBuilder.RegisterExternalBuffer(VertexIDPerRenderableVertex), PF_R32_UINT);
	Parameters->OutRenderablePositions = GraphBuilder.CreateUAV(Positions, PF_R32_FLOAT);

	FComputeShaderUtils::AddPass(
		GraphBuilder,
		RDG_EVENT_NAME("DynamicMeshSelectables.DerivePositions"),
		DeriveCS,
		Parameters,
		FComputeShaderUtils::GetGroupCount(
			NumRenderableVerts, FDynamicMeshSelectableDeriveRenderablePositionsCS::ThreadGroupSize));
}

FRDGBufferRef FDynamicMeshSelectableModeRenderData::RegisterPositionPerRenderableVertex_RenderThread(
	FRDGBuilder& GraphBuilder) const
{
	return GraphBuilder.RegisterExternalBuffer(PositionPerRenderableVertex);
}

FRDGBufferRef FDynamicMeshSelectableModeRenderData::RegisterSelectablePerRenderable_RenderThread(
	FRDGBuilder& GraphBuilder) const
{
	return GraphBuilder.RegisterExternalBuffer(SelectablePerRenderable);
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
	return Mode.TopologyType == EGeometryTopologyType::Triangle && Mode.ElementType == EGeometryElementType::Vertex;
}

FDynamicMeshSelectables::FDynamicMeshSelectables(TUniqueFunction<const FDynamicMesh3*()> InGetMeshFunc)
	: GetMeshFunc(MoveTemp(InGetMeshFunc))
{
}

void FDynamicMeshSelectables::HandleMeshChanged(const FDynamicMeshChangeInfo& ChangeInfo)
{
	if (IsDeformationOnlyChange(ChangeInfo) == false)
	{
		ModeDatas.Reset();
		ModeRenderDatas.Reset();
	}

	Changed.Broadcast(ChangeInfo, *this);
}

void FDynamicMeshSelectables::UploadPositions()
{
	TArray<FDynamicMeshSelectableModeRenderDataRef> LiveModeRenderData;
	for (const TPair<FSelectionMode, FDynamicMeshSelectableModeRenderDataRef>& Entry : ModeRenderDatas)
	{
		if (Entry.Value->NumRenderables > 0)
		{
			LiveModeRenderData.Add(Entry.Value);
		}
	}
	if (LiveModeRenderData.IsEmpty())
	{
		return;
	}

	ENQUEUE_RENDER_COMMAND(DynamicMeshSelectablesUploadPositions)(
		[LiveModeRenderData = MoveTemp(LiveModeRenderData), Positions = BuildPositionPerVertexID()](
			FRHICommandListImmediate& RHICmdList)
		{
			FRDGBuilder GraphBuilder(RHICmdList);
			FRDGBufferRef PositionPerVertexID = UploadBuffer(
				GraphBuilder, MakeConstArrayView(Positions), TEXT("DynamicMeshSelectables.PositionPerVertexID"));
			for (const FDynamicMeshSelectableModeRenderDataRef& Entry : LiveModeRenderData)
			{
				Entry->DerivePositions_RenderThread(GraphBuilder, PositionPerVertexID);
			}
			GraphBuilder.Execute();
		});
}

FDynamicMeshSelectableModeRenderDataRef FDynamicMeshSelectables::GetModeRenderData(const FSelectionMode& Mode)
{
	if (const FDynamicMeshSelectableModeRenderDataRef* Existing = ModeRenderDatas.Find(Mode))
	{
		return *Existing;
	}

	const FDynamicMeshSelectableModeData& ModeData = BuildModeData(Mode);
	FDynamicMeshSelectableModeRenderDataRef Created =
		MakeShared<FDynamicMeshSelectableModeRenderData, ESPMode::ThreadSafe>(ModeData);
	ModeRenderDatas.Add(Mode, Created);

	if (ModeData.NumRenderables > 0)
	{
		ENQUEUE_RENDER_COMMAND(DynamicMeshSelectablesUploadModeData)(
			[Created, VertexIDs = ModeData.VertexIDPerRenderableVertex,
				SelectablePerRenderable = ModeData.SelectablePerRenderable,
				Positions = BuildPositionPerVertexID()](FRHICommandListImmediate& RHICmdList)
			{
				FRDGBuilder GraphBuilder(RHICmdList);
				Created->UploadModeData_RenderThread(
					GraphBuilder, MakeConstArrayView(VertexIDs), MakeConstArrayView(SelectablePerRenderable));
				FRDGBufferRef PositionPerVertexID = UploadBuffer(
					GraphBuilder, MakeConstArrayView(Positions), TEXT("DynamicMeshSelectables.PositionPerVertexID"));
				Created->DerivePositions_RenderThread(GraphBuilder, PositionPerVertexID);
				GraphBuilder.Execute();
			});
	}

	return Created;
}

FDynamicMeshSelectableBitMaskGPURef FDynamicMeshSelectables::MakeMask(const FGeometrySelection& Selection)
{
	const FDynamicMeshSelectableModeData& ModeData = BuildModeData(FSelectionMode(Selection));
	FDynamicMeshSelectableBitMaskGPURef Mask = MakeShared<FDynamicMeshSelectableBitMaskGPU, ESPMode::ThreadSafe>(
		ModeData.SelectionTopologyType, ModeData.SelectionElementType, ModeData.NumSelectables);
	TArray<uint32> Words = BuildMaskWords(ModeData, Selection, Mask->NumWords());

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

const FDynamicMeshSelectableModeData& FDynamicMeshSelectables::BuildModeData(const FSelectionMode& Mode)
{
	checkf(IsModeSupported(Mode), TEXT("Check IsModeSupported before requesting mode data"));

	TUniquePtr<FDynamicMeshSelectableModeData>& Entry = ModeDatas.FindOrAdd(Mode);
	if (Entry.IsValid() == false)
	{
		const FDynamicMesh3* Mesh = GetMeshFunc();
		if (Mesh != nullptr)
		{
			Entry = MakeUnique<FDynamicMeshSelectableModeData>(BuildTriangleVertexModeData(*Mesh));
		}
		else
		{
			Entry = MakeUnique<FDynamicMeshSelectableModeData>();
		}
	}
	return *Entry;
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

TArray<uint32> FDynamicMeshSelectables::BuildMaskWords(
	const FDynamicMeshSelectableModeData& ModeData, const FGeometrySelection& Selection, int32 NumWords)
{
	TArray<uint32> Words;
	Words.Init(0u, NumWords);
	if (Selection.TopologyType != ModeData.SelectionTopologyType
		|| Selection.ElementType != ModeData.SelectionElementType)
	{
		return Words;
	}

	for (const uint64 Encoded : Selection.Selection)
	{
		const int32 MeshID = (int32)FGeoSelectionID(Encoded).GeometryID;
		if (ModeData.SelectablePerMeshID.IsValidIndex(MeshID) == false)
		{
			continue;
		}
		const int32 SelectableIndex = ModeData.SelectablePerMeshID[MeshID];
		if (SelectableIndex != INDEX_NONE)
		{
			Words[SelectableIndex >> 5] |= 1u << (SelectableIndex & 31);
		}
	}
	return Words;
}

FDynamicMeshSelectableModeData FDynamicMeshSelectables::BuildTriangleVertexModeData(const FDynamicMesh3& Mesh)
{
	FDynamicMeshSelectableModeData Data;
	Data.SelectionTopologyType = EGeometryTopologyType::Triangle;
	Data.SelectionElementType = EGeometryElementType::Vertex;
	Data.NumSelectables = Mesh.VertexCount();
	Data.NumRenderables = Data.NumSelectables;
	Data.NumMeshVertsPerRenderable = 1;

	Data.VertexIDPerRenderableVertex.Reserve(Data.NumRenderables);
	Data.SelectablePerRenderable.Reserve(Data.NumRenderables);
	Data.SelectablePerMeshID.Init(INDEX_NONE, Mesh.MaxVertexID());
	for (int32 VertexID : Mesh.VertexIndicesItr())
	{
		const int32 SelectableIndex = Data.VertexIDPerRenderableVertex.Num();
		Data.VertexIDPerRenderableVertex.Add((uint32)VertexID);
		Data.SelectablePerRenderable.Add((uint32)SelectableIndex);
		Data.SelectablePerMeshID[VertexID] = SelectableIndex;
	}
	return Data;
}

} // namespace UE::Geometry
