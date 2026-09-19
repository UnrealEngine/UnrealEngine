// Copyright Epic Games, Inc. All Rights Reserved.

#include "Selection/DynamicMeshSelectableVisibilityPass.h"

#include "GlobalShader.h"
#include "MeshModelingToolsetShaders/Selection/DynamicMeshSelectableShaders.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"

namespace UE::Geometry
{

void AddDynamicMeshSelectablePointVisibilityPass(
	FRDGBuilder& GraphBuilder,
	const FDynamicMeshSelectableVisibilityInputs& Inputs,
	const FDynamicMeshSelectionVisibilityBuffer& VisibilityBuffer,
	FRDGBufferRef RenderablePositions,
	FRDGBufferRef SelectablePerRenderable,
	FRDGBufferRef OutputBuffer)
{
	check(IsInRenderingThread());

	check(VisibilityBuffer.IsValid());
	check(RenderablePositions != nullptr);
	check(SelectablePerRenderable != nullptr);

	const FIntRect& RegionRect = Inputs.RegionRect;

	const uint32 NumRenderables = SelectablePerRenderable->Desc.NumElements;
	if (RegionRect.Width() <= 0 || RegionRect.Height() <= 0 || Inputs.NumSelectables == 0 || NumRenderables == 0)
	{
		return;
	}

	check(RenderablePositions->GetSize() == NumRenderables * sizeof(FVector3f));

	FDynamicMeshSelectableVisibilityCS::FParameters* Parameters =
		GraphBuilder.AllocParameters<FDynamicMeshSelectableVisibilityCS::FParameters>();
	Parameters->Occlusion = GetDynamicMeshSelectableOcclusionParameters(GraphBuilder, VisibilityBuffer);

	Parameters->NumRenderables = NumRenderables;
	Parameters->NumSelectables = (uint32)Inputs.NumSelectables;

	Parameters->RegionMin = RegionRect.Min;
	Parameters->RegionSize = RegionRect.Size();

	Parameters->RenderablePositions = GraphBuilder.CreateSRV(RenderablePositions, PF_R32_FLOAT);
	Parameters->SelectablePerRenderable = GraphBuilder.CreateSRV(SelectablePerRenderable, PF_R32_UINT);

	Parameters->VisibilityTriangleIndex = VisibilityBuffer.TriangleIndex;

	Parameters->OutVisibleSelectableMask = GraphBuilder.CreateUAV(OutputBuffer);

	TShaderMapRef<FDynamicMeshSelectableVisibilityCS> ComputeShader(GetGlobalShaderMap(GMaxRHIShaderPlatform));

	FComputeShaderUtils::AddPass(
		GraphBuilder,
		RDG_EVENT_NAME("DynamicMeshSelection.SelectableVisibility"),
		ComputeShader,
		Parameters,
		FComputeShaderUtils::GetGroupCount((int32)NumRenderables, (int32)FDynamicMeshSelectableVisibilityCS::ThreadGroupSize));
}

}
