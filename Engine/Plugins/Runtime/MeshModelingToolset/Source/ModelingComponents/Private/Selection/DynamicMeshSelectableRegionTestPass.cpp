// Copyright Epic Games, Inc. All Rights Reserved.

#include "Selection/DynamicMeshSelectableRegionTestPass.h"

#include "GlobalShader.h"
#include "MeshModelingToolsetShaders/Selection/DynamicMeshSelectableShaders.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"

namespace UE::Geometry
{

void AddDynamicMeshSelectableVertexRegionTestPass(
	FRDGBuilder& InOutGraphBuilder,
	const FDynamicMeshSelectableRegionTestInputs& InRegionTestInputs,
	const FDynamicMeshSelectionVisibilityBuffer& InVisibilityBuffer,
	FRDGBufferRef OutSelectableInRegionMask)
{
	check(IsInRenderingThread());

	check(InVisibilityBuffer.IsValid());
	check(InVisibilityBuffer.VertexPositionPerPoint != nullptr);

	const FIntRect& RegionBounds = InRegionTestInputs.RegionBounds;

	const uint32 NumPoints = (uint32)(InVisibilityBuffer.VertexPositionPerPoint->GetSize() / sizeof(FVector3f));
	if (RegionBounds.Width() <= 0 || RegionBounds.Height() <= 0 || InRegionTestInputs.NumSelectables == 0 || NumPoints == 0)
	{
		return;
	}

	FDynamicMeshSelectableVertexRegionTestCS::FParameters* Parameters =
		InOutGraphBuilder.AllocParameters<FDynamicMeshSelectableVertexRegionTestCS::FParameters>();
	Parameters->Occlusion = GetDynamicMeshSelectableOcclusionParameters(InOutGraphBuilder, InVisibilityBuffer);
	Parameters->Region.Min = RegionBounds.Min;
	Parameters->Region.Size = RegionBounds.Size();

	Parameters->NumPoints = NumPoints;
	Parameters->NumSelectables = (uint32)InRegionTestInputs.NumSelectables;
	Parameters->bIncludeOccluded = InRegionTestInputs.bIncludeOccluded ? 1u : 0u;

	Parameters->VertexPositionPerPoint = InOutGraphBuilder.CreateSRV(InVisibilityBuffer.VertexPositionPerPoint, PF_R32_FLOAT);

	Parameters->VisibilityTriangleIndex = InVisibilityBuffer.TriangleIndex;

	Parameters->OutSelectableInRegionMask = InOutGraphBuilder.CreateUAV(OutSelectableInRegionMask);

	TShaderMapRef<FDynamicMeshSelectableVertexRegionTestCS> ComputeShader(GetGlobalShaderMap(GMaxRHIShaderPlatform));

	FComputeShaderUtils::AddPass(
		InOutGraphBuilder,
		RDG_EVENT_NAME("DynamicMeshSelection.SelectableVertexRegionTest"),
		ComputeShader,
		Parameters,
		FComputeShaderUtils::GetGroupCount((int32)NumPoints, (int32)FDynamicMeshSelectableVertexRegionTestCS::ThreadGroupSize));
}

}
