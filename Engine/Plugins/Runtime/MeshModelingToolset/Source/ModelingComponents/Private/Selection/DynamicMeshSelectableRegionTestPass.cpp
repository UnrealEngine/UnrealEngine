// Copyright Epic Games, Inc. All Rights Reserved.

#include "Selection/DynamicMeshSelectableRegionTestPass.h"

#include "GlobalShader.h"
#include "MeshModelingToolsetShaders/Selection/DynamicMeshSelectableShaders.h"
#include "PipelineStateCache.h"
#include "PixelFormat.h"
#include "PixelShaderUtils.h"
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

BEGIN_SHADER_PARAMETER_STRUCT(FFaceRegionTestPassParameters, )
	SHADER_PARAMETER_STRUCT_INCLUDE(FDynamicMeshSelectableFaceRegionTestVertexParameters, VS)
	SHADER_PARAMETER_STRUCT_INCLUDE(FDynamicMeshSelectableFaceRegionTestPS::FParameters, PS)

	RDG_BUFFER_ACCESS(VertexPositionsPerTriangleCorner, ERHIAccess::VertexOrIndexBuffer)

	RENDER_TARGET_BINDING_SLOTS()
END_SHADER_PARAMETER_STRUCT()

BEGIN_SHADER_PARAMETER_STRUCT(FRegionFanPassParameters, )
	SHADER_PARAMETER_STRUCT_INCLUDE(FDynamicMeshSelectionRegionFanVS::FParameters, VS)

	RDG_BUFFER_ACCESS(RegionFanPositions, ERHIAccess::VertexOrIndexBuffer)

	RENDER_TARGET_BINDING_SLOTS()
END_SHADER_PARAMETER_STRUCT()

[[nodiscard]] static FDynamicMeshSelectionRegionParameters MakeRegionParameters(
	FRDGBuilder& InOutGraphBuilder, const FDynamicMeshSelectableRegionTestInputs& InRegionTestInputs)
{
	const bool bUseMask = InRegionTestInputs.RegionMask != nullptr;

	FDynamicMeshSelectionRegionParameters RegionParameters;
	RegionParameters.Min = InRegionTestInputs.RegionBounds.Min;
	RegionParameters.Size = InRegionTestInputs.RegionBounds.Size();
	RegionParameters.bUseMask = bUseMask ? 1u : 0u;
	RegionParameters.Mask = bUseMask ? InRegionTestInputs.RegionMask : GSystemTextures.GetZeroUIntDummy(InOutGraphBuilder);
	return RegionParameters;
}

[[nodiscard]] static FRDGBufferSRVRef CreateFrontFacingMaskSRV(FRDGBuilder& InOutGraphBuilder, FRDGBufferRef InFrontFacingMask)
{
	return InOutGraphBuilder.CreateSRV(
		InFrontFacingMask != nullptr ? InFrontFacingMask : GSystemTextures.GetDefaultStructuredBuffer(InOutGraphBuilder, sizeof(uint32)));
}

[[nodiscard]] static FIntRect MakeRegionTestScissorRect(const FIntRect& InRegionBounds, const FIntPoint& InTargetSize)
{
	return FIntRect(InRegionBounds.Min.ComponentMax(FIntPoint::ZeroValue), InRegionBounds.Max.ComponentMin(InTargetSize));
}

[[nodiscard]] static FRDGTextureRef CreateRegionTestTarget(FRDGBuilder& InOutGraphBuilder, const FIntPoint& InTargetSize)
{
	return InOutGraphBuilder.CreateTexture(
		FRDGTextureDesc::Create2D(InTargetSize, PF_R8, FClearValueBinding::None, TexCreate_RenderTargetable),
		TEXT("DynamicMeshSelection.RegionTestTarget"));
}

static void SetRegionTestViewportAndScissor(FRHICommandList& InOutRHICmdList, const FIntPoint& InTargetSize, const FIntRect& InScissorRect)
{
	InOutRHICmdList.SetViewport(0.0f, 0.0f, 0.0f, (float)InTargetSize.X, (float)InTargetSize.Y, 1.0f);
	constexpr bool bEnableScissor = true;
	InOutRHICmdList.SetScissorRect(bEnableScissor, InScissorRect.Min.X, InScissorRect.Min.Y, InScissorRect.Max.X, InScissorRect.Max.Y);
}

} // namespace DynamicMeshSelectableRegionTestPassLocals

using namespace DynamicMeshSelectableRegionTestPassLocals;

FRDGTextureRef AddDynamicMeshSelectionRegionMaskPass(
	FRDGBuilder& InOutGraphBuilder, const FIntRect& InRegionBounds, TConstArrayView<FVector2f> InViewPixelPolygon)
{
	check(IsInRenderingThread());
	check(InRegionBounds.Width() > 0 && InRegionBounds.Height() > 0);
	check(InViewPixelPolygon.Num() >= 3);

	const FIntPoint RegionSize = InRegionBounds.Size();
	const FVector2f RegionMin(InRegionBounds.Min);

	TArray<FVector2f> RegionFanPositions;
	RegionFanPositions.Reserve((InViewPixelPolygon.Num() - 2) * 3);
	for (int32 PointIndex = 1; PointIndex + 1 < InViewPixelPolygon.Num(); ++PointIndex)
	{
		RegionFanPositions.Add(InViewPixelPolygon[0] - RegionMin);
		RegionFanPositions.Add(InViewPixelPolygon[PointIndex] - RegionMin);
		RegionFanPositions.Add(InViewPixelPolygon[PointIndex + 1] - RegionMin);
	}
	const uint32 NumFanTriangles = (uint32)(RegionFanPositions.Num() / 3);

	FRDGBufferRef RegionFanPositionBuffer = InOutGraphBuilder.CreateBuffer(
		FRDGBufferDesc::CreateBufferDesc(sizeof(FVector2f), RegionFanPositions.Num()),
		TEXT("DynamicMeshSelection.RegionFanPositions"));
	InOutGraphBuilder.QueueBufferUpload(RegionFanPositionBuffer, MakeConstArrayView(RegionFanPositions));

	FRDGTextureRef RegionMask = InOutGraphBuilder.CreateTexture(
		FRDGTextureDesc::Create2D(
			RegionSize, PF_R8_UINT, FClearValueBinding::Black, TexCreate_RenderTargetable | TexCreate_ShaderResource),
		TEXT("DynamicMeshSelection.RegionMask"));

	FRDGTextureRef RegionStencil = InOutGraphBuilder.CreateTexture(
		FRDGTextureDesc::Create2D(
			RegionSize, PF_DepthStencil, FClearValueBinding::DepthFar, TexCreate_DepthStencilTargetable),
		TEXT("DynamicMeshSelection.RegionStencil"));

	FRegionFanPassParameters* FanParameters = InOutGraphBuilder.AllocParameters<FRegionFanPassParameters>();
	FanParameters->VS.RegionSize = FVector2f(RegionSize);
	FanParameters->RegionFanPositions = RegionFanPositionBuffer;
	FanParameters->RenderTargets[0] = FRenderTargetBinding(RegionMask, ERenderTargetLoadAction::EClear);
	FanParameters->RenderTargets.DepthStencil = FDepthStencilBinding(
		RegionStencil, ERenderTargetLoadAction::ENoAction, ERenderTargetLoadAction::EClear,
		FExclusiveDepthStencil::DepthNop_StencilWrite);

	TShaderMapRef<FDynamicMeshSelectionRegionFanVS> FanVertexShader(GetGlobalShaderMap(GMaxRHIShaderPlatform));
	TShaderMapRef<FDynamicMeshSelectionRegionFanPS> FanPixelShader(GetGlobalShaderMap(GMaxRHIShaderPlatform));

	InOutGraphBuilder.AddPass(
		RDG_EVENT_NAME("DynamicMeshSelection.RegionFan"),
		FanParameters,
		ERDGPassFlags::Raster,
		[FanParameters, FanVertexShader, FanPixelShader, RegionFanPositionBuffer, NumFanTriangles, RegionSize](FRHICommandList& InOutRHICmdList)
		{
			InOutRHICmdList.SetViewport(0.0f, 0.0f, 0.0f, (float)RegionSize.X, (float)RegionSize.Y, 1.0f);

			FGraphicsPipelineStateInitializer PSOInit;
			InOutRHICmdList.ApplyCachedRenderTargets(PSOInit);
			PSOInit.PrimitiveType = PT_TriangleList;
			PSOInit.BlendState = TStaticBlendState<CW_NONE>::GetRHI();
			PSOInit.RasterizerState = TStaticRasterizerState<FM_Solid, CM_None>::GetRHI();
			constexpr bool bEnableDepthWrite = false;
			constexpr bool bEnableFrontFaceStencil = true;
			PSOInit.DepthStencilState = TStaticDepthStencilState<
				bEnableDepthWrite, CF_Always,
				bEnableFrontFaceStencil, CF_Always, SO_Keep, SO_Keep, SO_Invert>::GetRHI();
			PSOInit.BoundShaderState.VertexDeclarationRHI = GetDynamicMeshSelectionRegionFanVertexDeclaration();
			PSOInit.BoundShaderState.VertexShaderRHI = FanVertexShader.GetVertexShader();
			PSOInit.BoundShaderState.PixelShaderRHI = FanPixelShader.GetPixelShader();
			SetGraphicsPipelineState(InOutRHICmdList, PSOInit, 0);

			SetShaderParameters(InOutRHICmdList, FanVertexShader, FanVertexShader.GetVertexShader(), FanParameters->VS);

			InOutRHICmdList.SetStreamSource(0, RegionFanPositionBuffer->GetRHI(), 0);
			InOutRHICmdList.DrawPrimitive(0, NumFanTriangles, 1);
		});

	FDynamicMeshSelectionRegionCoverPS::FParameters* CoverParameters =
		InOutGraphBuilder.AllocParameters<FDynamicMeshSelectionRegionCoverPS::FParameters>();
	CoverParameters->RenderTargets[0] = FRenderTargetBinding(RegionMask, ERenderTargetLoadAction::ELoad);
	CoverParameters->RenderTargets.DepthStencil = FDepthStencilBinding(
		RegionStencil, ERenderTargetLoadAction::ENoAction, ERenderTargetLoadAction::ELoad,
		FExclusiveDepthStencil::DepthNop_StencilRead);

	TShaderMapRef<FDynamicMeshSelectionRegionCoverPS> CoverPixelShader(GetGlobalShaderMap(GMaxRHIShaderPlatform));

	constexpr bool bEnableDepthWrite = false;
	constexpr bool bEnableFrontFaceStencil = true;
	FPixelShaderUtils::AddFullscreenPass(
		InOutGraphBuilder,
		GetGlobalShaderMap(GMaxRHIShaderPlatform),
		RDG_EVENT_NAME("DynamicMeshSelection.RegionCover"),
		CoverPixelShader,
		CoverParameters,
		FIntRect(FIntPoint::ZeroValue, RegionSize),
		nullptr,
		nullptr,
		TStaticDepthStencilState<bEnableDepthWrite, CF_Always, bEnableFrontFaceStencil, CF_NotEqual>::GetRHI(),
		0u);

	return RegionMask;
}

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
	Parameters->Region = MakeRegionParameters(InOutGraphBuilder, InRegionTestInputs);

	Parameters->NumPoints = NumPoints;
	Parameters->NumSelectables = (uint32)InRegionTestInputs.NumSelectables;
	Parameters->bIncludeOccluded = InRegionTestInputs.bIncludeOccluded ? 1u : 0u;
	Parameters->bUseFrontFacingPointMask = InVisibilityBuffer.FrontFacingPointMask != nullptr ? 1u : 0u;

	Parameters->VertexPositionPerPoint = InOutGraphBuilder.CreateSRV(InVisibilityBuffer.VertexPositionPerPoint, PF_R32_FLOAT);
	Parameters->FrontFacingPointMask = CreateFrontFacingMaskSRV(InOutGraphBuilder, InVisibilityBuffer.FrontFacingPointMask);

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
	const FIntRect ScissorRect = MakeRegionTestScissorRect(InRegionTestInputs.RegionBounds, TargetSize);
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
	PassParameters->PS.Region = MakeRegionParameters(InOutGraphBuilder, InRegionTestInputs);
	PassParameters->PS.UnscaledViewSize = UnscaledViewSize;
	PassParameters->PS.LineWidthPixels = OverlayLineWidthPixels;
	PassParameters->PS.NumSelectables = (uint32)InRegionTestInputs.NumSelectables;
	PassParameters->PS.bSelectableIndexIsLineIndex = bInSelectableIndexIsLineIndex ? 1u : 0u;
	PassParameters->PS.bIncludeOccluded = InRegionTestInputs.bIncludeOccluded ? 1u : 0u;
	PassParameters->PS.bUseFrontFacingLineMask = InVisibilityBuffer.FrontFacingLineMask != nullptr ? 1u : 0u;
	PassParameters->PS.SelectableEdgePerLine = InOutGraphBuilder.CreateSRV(
		bInSelectableIndexIsLineIndex ? GSystemTextures.GetDefaultBuffer(InOutGraphBuilder, sizeof(uint32)) : InSelectableEdgePerLine,
		PF_R32_UINT);
	PassParameters->PS.FrontFacingLineMask = CreateFrontFacingMaskSRV(InOutGraphBuilder, InVisibilityBuffer.FrontFacingLineMask);
	PassParameters->PS.VisibilityTriangleIndex = InVisibilityBuffer.TriangleIndex;
	PassParameters->PS.OutSelectableInRegionMask = InOutGraphBuilder.CreateUAV(OutSelectableInRegionMask);

	PassParameters->VertexPositionPairPerLine = VertexPositionPairPerLine;

	PassParameters->RenderTargets[0] = FRenderTargetBinding(
		CreateRegionTestTarget(InOutGraphBuilder, TargetSize), ERenderTargetLoadAction::ENoAction);

	TShaderMapRef<FDynamicMeshSelectableEdgeRegionTestVS> VertexShader(GetGlobalShaderMap(GMaxRHIShaderPlatform));
	TShaderMapRef<FDynamicMeshSelectableEdgeRegionTestPS> PixelShader(GetGlobalShaderMap(GMaxRHIShaderPlatform));

	InOutGraphBuilder.AddPass(
		RDG_EVENT_NAME("DynamicMeshSelection.SelectableEdgeRegionTest"),
		PassParameters,
		ERDGPassFlags::Raster,
		[PassParameters, VertexShader, PixelShader, TargetSize, ScissorRect, VertexPositionPairPerLine, NumLines](FRHICommandList& InOutRHICmdList)
		{
			SetRegionTestViewportAndScissor(InOutRHICmdList, TargetSize, ScissorRect);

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

void AddDynamicMeshSelectableFaceRegionTestPass(
	FRDGBuilder& InOutGraphBuilder,
	const FDynamicMeshSelectableRegionTestInputs& InRegionTestInputs,
	const FDynamicMeshSelectionVisibilityBuffer& InVisibilityBuffer,
	bool bInSelectableFaceIndexIsTriangleIndex,
	FRDGBufferRef InSelectableFacePerTriangle,
	FRDGBufferRef OutSelectableInRegionMask)
{
	check(IsInRenderingThread());

	check(InVisibilityBuffer.IsValid());
	check(bInSelectableFaceIndexIsTriangleIndex == (InSelectableFacePerTriangle == nullptr));

	FRDGBufferRef VertexPositionsPerTriangleCorner = InVisibilityBuffer.VertexPositionsPerTriangleCorner;
	const uint32 NumTriangles = (uint32)(VertexPositionsPerTriangleCorner->GetSize()
		/ (sizeof(FVector3f) * FDynamicMeshSelectableTriangleOverlayVS::NumVerticesPerTriangle));

	const FIntPoint TargetSize = InVisibilityBuffer.PixelSpace.ViewRect.Size();
	const FIntRect ScissorRect = MakeRegionTestScissorRect(InRegionTestInputs.RegionBounds, TargetSize);
	if (ScissorRect.Width() <= 0 || ScissorRect.Height() <= 0 || InRegionTestInputs.NumSelectables == 0 || NumTriangles == 0)
	{
		return;
	}

	FFaceRegionTestPassParameters* PassParameters = InOutGraphBuilder.AllocParameters<FFaceRegionTestPassParameters>();
	PassParameters->VS.LocalToClip = InVisibilityBuffer.LocalToClip;
	PassParameters->VS.ViewSize = FVector2f(TargetSize);

	PassParameters->PS.Region = MakeRegionParameters(InOutGraphBuilder, InRegionTestInputs);
	PassParameters->PS.NumSelectables = (uint32)InRegionTestInputs.NumSelectables;
	PassParameters->PS.bSelectableFaceIndexIsTriangleIndex = bInSelectableFaceIndexIsTriangleIndex ? 1u : 0u;
	PassParameters->PS.bIncludeOccluded = InRegionTestInputs.bIncludeOccluded ? 1u : 0u;
	PassParameters->PS.bUseFrontFacingFaceMask = InVisibilityBuffer.FrontFacingFaceMask != nullptr ? 1u : 0u;
	PassParameters->PS.SelectableFacePerTriangle = InOutGraphBuilder.CreateSRV(
		bInSelectableFaceIndexIsTriangleIndex ? GSystemTextures.GetDefaultBuffer(InOutGraphBuilder, sizeof(uint32)) : InSelectableFacePerTriangle,
		PF_R32_UINT);
	PassParameters->PS.FrontFacingFaceMask = CreateFrontFacingMaskSRV(InOutGraphBuilder, InVisibilityBuffer.FrontFacingFaceMask);
	PassParameters->PS.VisibilityTriangleIndex = InVisibilityBuffer.TriangleIndex;
	PassParameters->PS.OutSelectableInRegionMask = InOutGraphBuilder.CreateUAV(OutSelectableInRegionMask);

	PassParameters->VertexPositionsPerTriangleCorner = VertexPositionsPerTriangleCorner;

	PassParameters->RenderTargets[0] = FRenderTargetBinding(
		CreateRegionTestTarget(InOutGraphBuilder, TargetSize), ERenderTargetLoadAction::ENoAction);

	TShaderMapRef<FDynamicMeshSelectableFaceRegionTestTriangleVS> TriangleVertexShader(GetGlobalShaderMap(GMaxRHIShaderPlatform));
	TShaderMapRef<FDynamicMeshSelectableFaceRegionTestTriangleCenterVS> TriangleCenterVertexShader(GetGlobalShaderMap(GMaxRHIShaderPlatform));
	TShaderMapRef<FDynamicMeshSelectableFaceRegionTestPS> PixelShader(GetGlobalShaderMap(GMaxRHIShaderPlatform));

	const bool bDrawTriangleCenters = InRegionTestInputs.bIncludeOccluded;

	InOutGraphBuilder.AddPass(
		RDG_EVENT_NAME("DynamicMeshSelection.SelectableFaceRegionTest"),
		PassParameters,
		ERDGPassFlags::Raster,
		[PassParameters, TriangleVertexShader, TriangleCenterVertexShader, PixelShader, TargetSize, ScissorRect,
			VertexPositionsPerTriangleCorner, NumTriangles, bDrawTriangleCenters](FRHICommandList& InOutRHICmdList)
		{
			SetRegionTestViewportAndScissor(InOutRHICmdList, TargetSize, ScissorRect);

			FGraphicsPipelineStateInitializer PSOInit;
			InOutRHICmdList.ApplyCachedRenderTargets(PSOInit);
			PSOInit.BlendState = TStaticBlendState<CW_NONE>::GetRHI();
			constexpr bool bEnableDepthWrite = false;
			PSOInit.DepthStencilState = TStaticDepthStencilState<bEnableDepthWrite, CF_Always>::GetRHI();
			PSOInit.RasterizerState = TStaticRasterizerState<FM_Solid, CM_None>::GetRHI();
			PSOInit.PrimitiveType = PT_TriangleList;
			PSOInit.BoundShaderState.VertexDeclarationRHI = GetDynamicMeshSelectionTriangleVertexDeclaration();
			PSOInit.BoundShaderState.VertexShaderRHI = TriangleVertexShader.GetVertexShader();
			PSOInit.BoundShaderState.PixelShaderRHI = PixelShader.GetPixelShader();
			SetGraphicsPipelineState(InOutRHICmdList, PSOInit, 0);

			SetShaderParameters(InOutRHICmdList, TriangleVertexShader, TriangleVertexShader.GetVertexShader(), PassParameters->VS);
			SetShaderParameters(InOutRHICmdList, PixelShader, PixelShader.GetPixelShader(), PassParameters->PS);

			InOutRHICmdList.SetStreamSource(0, VertexPositionsPerTriangleCorner->GetRHI(), 0);
			InOutRHICmdList.DrawPrimitive(0, NumTriangles, 1);

			if (bDrawTriangleCenters)
			{
				PSOInit.PrimitiveType = PT_TriangleStrip;
				PSOInit.BoundShaderState.VertexDeclarationRHI = GetDynamicMeshSelectableTriangleCornersVertexDeclaration();
				PSOInit.BoundShaderState.VertexShaderRHI = TriangleCenterVertexShader.GetVertexShader();
				SetGraphicsPipelineState(InOutRHICmdList, PSOInit, 0);

				SetShaderParameters(InOutRHICmdList, TriangleCenterVertexShader, TriangleCenterVertexShader.GetVertexShader(), PassParameters->VS);
				SetShaderParameters(InOutRHICmdList, PixelShader, PixelShader.GetPixelShader(), PassParameters->PS);

				InOutRHICmdList.SetStreamSource(0, VertexPositionsPerTriangleCorner->GetRHI(), 0);
				InOutRHICmdList.DrawPrimitive(0, FDynamicMeshSelectablePointOverlayVS::NumTrianglesPerQuad, NumTriangles);
			}
		});
}

}
