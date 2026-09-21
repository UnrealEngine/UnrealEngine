// Copyright Epic Games, Inc. All Rights Reserved.

#include "Selection/DynamicMeshSelectableVisibilityPass.h"

#include "GlobalShader.h"
#include "MeshModelingToolsetShaders/Selection/DynamicMeshSelectableShaders.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"

namespace UE::Geometry
{

void AddDynamicMeshSelectableVertexVisibilityPass(
	FRDGBuilder& GraphBuilder,
	const FDynamicMeshSelectableVisibilityInputs& Inputs,
	const FDynamicMeshSelectionVisibilityBuffer& VisibilityBuffer,
	FRDGBufferRef VertexPositionPerPoint,
	FRDGBufferRef SelectableVertexPerPoint,
	FRDGBufferRef OutputBuffer)
{
	check(IsInRenderingThread());

	check(VisibilityBuffer.IsValid());
	check(VertexPositionPerPoint != nullptr);
	check(SelectableVertexPerPoint != nullptr);

	const FIntRect& RegionRect = Inputs.RegionRect;

	const uint32 NumPoints = SelectableVertexPerPoint->Desc.NumElements;
	if (RegionRect.Width() <= 0 || RegionRect.Height() <= 0 || Inputs.NumSelectables == 0 || NumPoints == 0)
	{
		return;
	}

	check(VertexPositionPerPoint->GetSize() == NumPoints * sizeof(FVector3f));

	FDynamicMeshSelectableVertexVisibilityCS::FParameters* Parameters =
		GraphBuilder.AllocParameters<FDynamicMeshSelectableVertexVisibilityCS::FParameters>();
	Parameters->Occlusion = GetDynamicMeshSelectableOcclusionParameters(GraphBuilder, VisibilityBuffer);

	Parameters->NumPoints = NumPoints;
	Parameters->NumSelectables = (uint32)Inputs.NumSelectables;

	Parameters->RegionMin = RegionRect.Min;
	Parameters->RegionSize = RegionRect.Size();

	Parameters->VertexPositionPerPoint = GraphBuilder.CreateSRV(VertexPositionPerPoint, PF_R32_FLOAT);
	Parameters->SelectableVertexPerPoint = GraphBuilder.CreateSRV(SelectableVertexPerPoint, PF_R32_UINT);

	Parameters->VisibilityTriangleIndex = VisibilityBuffer.TriangleIndex;

	Parameters->OutVisibleSelectableMask = GraphBuilder.CreateUAV(OutputBuffer);

	TShaderMapRef<FDynamicMeshSelectableVertexVisibilityCS> ComputeShader(GetGlobalShaderMap(GMaxRHIShaderPlatform));

	FComputeShaderUtils::AddPass(
		GraphBuilder,
		RDG_EVENT_NAME("DynamicMeshSelection.SelectableVertexVisibility"),
		ComputeShader,
		Parameters,
		FComputeShaderUtils::GetGroupCount((int32)NumPoints, (int32)FDynamicMeshSelectableVertexVisibilityCS::ThreadGroupSize));
}

}
