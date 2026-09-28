// Copyright Epic Games, Inc. All Rights Reserved.

#include "Selection/DynamicMeshSelectableRegionTestPass.h"

#include "GlobalShader.h"
#include "MeshModelingToolsetShaders/Selection/DynamicMeshSelectableShaders.h"
#include "PipelineStateCache.h"
#include "PixelFormat.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "RHIStaticStates.h"
#include "Selection/DynamicMeshSelectableOverlayPass.h"
#include "ShaderParameterStruct.h"
#include "SystemTextures.h"

namespace UE::Geometry
{

namespace DynamicMeshSelectableRegionTestPassLocals
{

BEGIN_SHADER_PARAMETER_STRUCT(FEdgeRegionTestPassParameters, )
	SHADER_PARAMETER_STRUCT_INCLUDE(FDynamicMeshSelectableEdgeRegionTestVS::FParameters, VS)
	SHADER_PARAMETER_STRUCT_INCLUDE(FDynamicMeshSelectableEdgeRegionTestPS::FParameters, PS)

	RDG_BUFFER_ACCESS(VertexPositionPairPerLine, ERHIAccess::VertexOrIndexBuffer)

	RENDER_TARGET_BINDING_SLOTS()
END_SHADER_PARAMETER_STRUCT()

} // namespace DynamicMeshSelectableRegionTestPassLocals

using namespace DynamicMeshSelectableRegionTestPassLocals;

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

void AddDynamicMeshSelectableEdgeRegionTestPass(
	FRDGBuilder& InOutGraphBuilder,
	const FDynamicMeshSelectableRegionTestInputs& InRegionTestInputs,
	const FDynamicMeshSelectionVisibilityBuffer& InVisibilityBuffer,
	bool bInSelectableIndexIsLineIndex,
	FRDGBufferRef InSelectableEdgePerLine,
	FRDGBufferRef OutSelectableInRegionMask)
{
	check(IsInRenderingThread());

	check(InVisibilityBuffer.IsValid());
	check(InVisibilityBuffer.VertexPositionPairPerLine != nullptr);
	check(bInSelectableIndexIsLineIndex == (InSelectableEdgePerLine == nullptr));

	FRDGBufferRef VertexPositionPairPerLine = InVisibilityBuffer.VertexPositionPairPerLine;
	const uint32 NumLines = (uint32)(VertexPositionPairPerLine->GetSize()
		/ (sizeof(FVector3f) * FDynamicMeshSelectableLineOverlayVS::NumVerticesPerLine));

	const FIntPoint TargetSize = InVisibilityBuffer.PixelSpace.ViewRect.Size();
	const FIntRect ScissorRect(
		InRegionTestInputs.RegionBounds.Min.ComponentMax(FIntPoint::ZeroValue),
		InRegionTestInputs.RegionBounds.Max.ComponentMin(TargetSize));
	if (ScissorRect.Width() <= 0 || ScissorRect.Height() <= 0 || InRegionTestInputs.NumSelectables == 0 || NumLines == 0)
	{
		return;
	}

	const FDynamicMeshSelectableOcclusionParameters Occlusion =
		GetDynamicMeshSelectableOcclusionParameters(InOutGraphBuilder, InVisibilityBuffer);
	const FVector2f UnscaledViewSize(InVisibilityBuffer.PixelSpace.UnscaledViewRect.Size());
	const float OverlayLineWidthPixels = GetDynamicMeshSelectableLineWidthPixels();

	FEdgeRegionTestPassParameters* PassParameters = InOutGraphBuilder.AllocParameters<FEdgeRegionTestPassParameters>();
	PassParameters->VS.Occlusion = Occlusion;
	PassParameters->VS.UnscaledViewSize = UnscaledViewSize;
	PassParameters->VS.LineWidthPixels = OverlayLineWidthPixels;

	PassParameters->PS.Occlusion = Occlusion;
	PassParameters->PS.Region.Min = InRegionTestInputs.RegionBounds.Min;
	PassParameters->PS.Region.Size = InRegionTestInputs.RegionBounds.Size();
	PassParameters->PS.UnscaledViewSize = UnscaledViewSize;
	PassParameters->PS.LineWidthPixels = OverlayLineWidthPixels;
	PassParameters->PS.NumSelectables = (uint32)InRegionTestInputs.NumSelectables;
	PassParameters->PS.bSelectableIndexIsLineIndex = bInSelectableIndexIsLineIndex ? 1u : 0u;
	PassParameters->PS.bIncludeOccluded = InRegionTestInputs.bIncludeOccluded ? 1u : 0u;
	PassParameters->PS.SelectableEdgePerLine = InOutGraphBuilder.CreateSRV(
		bInSelectableIndexIsLineIndex ? GSystemTextures.GetDefaultBuffer(InOutGraphBuilder, sizeof(uint32)) : InSelectableEdgePerLine,
		PF_R32_UINT);
	PassParameters->PS.VisibilityTriangleIndex = InVisibilityBuffer.TriangleIndex;
	PassParameters->PS.OutSelectableInRegionMask = InOutGraphBuilder.CreateUAV(OutSelectableInRegionMask);

	PassParameters->VertexPositionPairPerLine = VertexPositionPairPerLine;

	FRDGTextureRef RegionTestTarget = InOutGraphBuilder.CreateTexture(
		FRDGTextureDesc::Create2D(TargetSize, PF_R8, FClearValueBinding::None, TexCreate_RenderTargetable),
		TEXT("DynamicMeshSelection.EdgeRegionTestTarget"));
	PassParameters->RenderTargets[0] = FRenderTargetBinding(RegionTestTarget, ERenderTargetLoadAction::ENoAction);

	TShaderMapRef<FDynamicMeshSelectableEdgeRegionTestVS> VertexShader(GetGlobalShaderMap(GMaxRHIShaderPlatform));
	TShaderMapRef<FDynamicMeshSelectableEdgeRegionTestPS> PixelShader(GetGlobalShaderMap(GMaxRHIShaderPlatform));

	InOutGraphBuilder.AddPass(
		RDG_EVENT_NAME("DynamicMeshSelection.SelectableEdgeRegionTest"),
		PassParameters,
		ERDGPassFlags::Raster,
		[PassParameters, VertexShader, PixelShader, TargetSize, ScissorRect, VertexPositionPairPerLine, NumLines](FRHICommandList& InOutRHICmdList)
		{
			InOutRHICmdList.SetViewport(0.0f, 0.0f, 0.0f, (float)TargetSize.X, (float)TargetSize.Y, 1.0f);
			constexpr bool bEnableScissor = true;
			InOutRHICmdList.SetScissorRect(bEnableScissor, ScissorRect.Min.X, ScissorRect.Min.Y, ScissorRect.Max.X, ScissorRect.Max.Y);

			FGraphicsPipelineStateInitializer PSOInit;
			InOutRHICmdList.ApplyCachedRenderTargets(PSOInit);
			PSOInit.BlendState = TStaticBlendState<CW_NONE>::GetRHI();
			constexpr bool bEnableDepthWrite = false;
			PSOInit.DepthStencilState = TStaticDepthStencilState<bEnableDepthWrite, CF_Always>::GetRHI();
			PSOInit.RasterizerState = TStaticRasterizerState<FM_Solid, CM_None>::GetRHI();
			PSOInit.PrimitiveType = PT_TriangleStrip;
			PSOInit.BoundShaderState.VertexDeclarationRHI = GetDynamicMeshSelectableLinePositionsVertexDeclaration();
			PSOInit.BoundShaderState.VertexShaderRHI = VertexShader.GetVertexShader();
			PSOInit.BoundShaderState.PixelShaderRHI = PixelShader.GetPixelShader();
			SetGraphicsPipelineState(InOutRHICmdList, PSOInit, 0);

			SetShaderParameters(InOutRHICmdList, VertexShader, VertexShader.GetVertexShader(), PassParameters->VS);
			SetShaderParameters(InOutRHICmdList, PixelShader, PixelShader.GetPixelShader(), PassParameters->PS);

			InOutRHICmdList.SetStreamSource(0, VertexPositionPairPerLine->GetRHI(), 0);
			InOutRHICmdList.DrawPrimitive(0, FDynamicMeshSelectableLineOverlayVS::NumTrianglesPerQuad, NumLines);
		});
}

}
