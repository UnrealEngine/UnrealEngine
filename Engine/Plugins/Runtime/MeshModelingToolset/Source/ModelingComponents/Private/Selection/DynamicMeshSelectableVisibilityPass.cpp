// Copyright Epic Games, Inc. All Rights Reserved.

#include "Selection/DynamicMeshSelectableVisibilityPass.h"

#include "GlobalShader.h"
#include "Math/Vector2D.h"
#include "MeshModelingToolsetShaders/Selection/DynamicMeshSelectableShaders.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"

namespace UE::Geometry
{

void AddDynamicMeshSelectableTriangleCornerVisibilityPass(
	FRDGBuilder& GraphBuilder,
	const FDynamicMeshSelectableVisibilityInputs& Inputs,
	const FDynamicMeshSelectionVisibilityBuffer& VisibilityBuffer,
	FRDGBufferRef MeshPositions,
	FRDGBufferRef TriangleVertices,
	FRDGBufferRef SelectablePerTriangleCorner,
	FRDGBufferRef OutputBuffer)
{
	check(IsInRenderingThread());

	check(VisibilityBuffer.IsValid());
	check(MeshPositions != nullptr);
	check(TriangleVertices != nullptr);
	check(SelectablePerTriangleCorner != nullptr);

	FIntRect RegionRect = Inputs.RegionRect;
	RegionRect.Clip(FIntRect(FIntPoint::ZeroValue, VisibilityBuffer.PixelSpace.ViewRect.Size()));

	if (RegionRect.Width() <= 0 || RegionRect.Height() <= 0 || Inputs.NumSelectables == 0)
	{
		return;
	}

	const FIntPoint TargetSize = VisibilityBuffer.PixelSpace.ViewRect.Size();
	const FIntPoint UnscaledViewSize = VisibilityBuffer.PixelSpace.UnscaledViewRect.Size();

	FDynamicMeshSelectableVisibilityCS::FParameters* Parameters =
		GraphBuilder.AllocParameters<FDynamicMeshSelectableVisibilityCS::FParameters>();
	Parameters->NumSelectables = (uint32)Inputs.NumSelectables;
	Parameters->bHitBackFaces = Inputs.bHitBackFaces ? 1u : 0u;
	Parameters->VoteRadiusSquared = 1.5f * 1.5f;

	Parameters->LocalToClip = VisibilityBuffer.LocalToClip;
	Parameters->ViewSize = FVector2f((float)TargetSize.X, (float)TargetSize.Y);
	Parameters->ViewToUnscaledViewScale = FVector2f(
		(float)UnscaledViewSize.X / (float)TargetSize.X, (float)UnscaledViewSize.Y / (float)TargetSize.Y);

	Parameters->RegionMin = RegionRect.Min;
	Parameters->RegionSize = RegionRect.Size();

	Parameters->MeshPositions = GraphBuilder.CreateSRV(MeshPositions, PF_R32_FLOAT);
	Parameters->TriangleVertices = GraphBuilder.CreateSRV(TriangleVertices, PF_R32_UINT);
	Parameters->SelectablePerTriangleCorner = GraphBuilder.CreateSRV(SelectablePerTriangleCorner, PF_R32_UINT);

	Parameters->VisibilityTriangleIndex = VisibilityBuffer.TriangleIndex;

	Parameters->OutVisibleSelectableMask = GraphBuilder.CreateUAV(OutputBuffer);

	TShaderMapRef<FDynamicMeshSelectableVisibilityCS> ComputeShader(GetGlobalShaderMap(GMaxRHIShaderPlatform));

	FComputeShaderUtils::AddPass(
		GraphBuilder,
		RDG_EVENT_NAME("DynamicMeshSelection.SelectableVisibility"),
		ComputeShader,
		Parameters,
		FComputeShaderUtils::GetGroupCount(
			RegionRect.Size(), FIntPoint(FDynamicMeshSelectableVisibilityCS::ThreadGroupSize)));
}

}
