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
	FRDGBuilder& InOutGraphBuilder,
	const FDynamicMeshSelectableVisibilityInputs& InVisibilityInputs,
	const FDynamicMeshSelectionVisibilityBuffer& InVisibilityBuffer,
	FRDGBufferRef OutVisibleSelectableMask)
{
	check(IsInRenderingThread());

	check(InVisibilityBuffer.IsValid());
	check(InVisibilityBuffer.VertexPositionPerPoint != nullptr);

	const FIntRect& RegionBounds = InVisibilityInputs.RegionBounds;

	const uint32 NumPoints = (uint32)(InVisibilityBuffer.VertexPositionPerPoint->GetSize() / sizeof(FVector3f));
	if (RegionBounds.Width() <= 0 || RegionBounds.Height() <= 0 || InVisibilityInputs.NumSelectables == 0 || NumPoints == 0)
	{
		return;
	}

	FDynamicMeshSelectableVertexVisibilityCS::FParameters* Parameters =
		InOutGraphBuilder.AllocParameters<FDynamicMeshSelectableVertexVisibilityCS::FParameters>();
	Parameters->Occlusion = GetDynamicMeshSelectableOcclusionParameters(InOutGraphBuilder, InVisibilityBuffer);
	Parameters->Region.Min = RegionBounds.Min;
	Parameters->Region.Size = RegionBounds.Size();

	Parameters->NumPoints = NumPoints;
	Parameters->NumSelectables = (uint32)InVisibilityInputs.NumSelectables;
	Parameters->bIncludeOccluded = InVisibilityInputs.bIncludeOccluded ? 1u : 0u;

	Parameters->VertexPositionPerPoint = InOutGraphBuilder.CreateSRV(InVisibilityBuffer.VertexPositionPerPoint, PF_R32_FLOAT);

	Parameters->VisibilityTriangleIndex = InVisibilityBuffer.TriangleIndex;

	Parameters->OutVisibleSelectableMask = InOutGraphBuilder.CreateUAV(OutVisibleSelectableMask);

	TShaderMapRef<FDynamicMeshSelectableVertexVisibilityCS> ComputeShader(GetGlobalShaderMap(GMaxRHIShaderPlatform));

	FComputeShaderUtils::AddPass(
		InOutGraphBuilder,
		RDG_EVENT_NAME("DynamicMeshSelection.SelectableVertexVisibility"),
		ComputeShader,
		Parameters,
		FComputeShaderUtils::GetGroupCount((int32)NumPoints, (int32)FDynamicMeshSelectableVertexVisibilityCS::ThreadGroupSize));
}

}
