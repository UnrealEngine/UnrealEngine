// Copyright Epic Games, Inc. All Rights Reserved.

#include "Selection/DynamicMeshSelectionTriangleVisibilityPass.h"

#include "GlobalShader.h"
#include "MeshModelingToolsetShaders/Selection/DynamicMeshSelectableShaders.h"
#include "PipelineStateCache.h"
#include "PixelFormat.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RHIStaticStates.h"
#include "ShaderParameterStruct.h"

namespace UE::Geometry
{

namespace DynamicMeshSelectionTriangleVisibilityPassLocals
{

static constexpr uint32 NoTriangle = 0x7FFFFFFFu;
static constexpr float RelativeCoplanarTolerance = 1.0e-4f;
static constexpr float ProjectedTriangleTolerancePixels = 0.5f;

BEGIN_SHADER_PARAMETER_STRUCT(FTriangleVisibilityPassParameters, )
	SHADER_PARAMETER_STRUCT_INCLUDE(FDynamicMeshSelectionTriangleVisibilityVS::FParameters, VertexShader)
	SHADER_PARAMETER_STRUCT_INCLUDE(FDynamicMeshSelectionTriangleVisibilityPS::FParameters, PixelShader)

	RDG_BUFFER_ACCESS(TrianglePositions, ERHIAccess::VertexOrIndexBuffer)

	RENDER_TARGET_BINDING_SLOTS()
END_SHADER_PARAMETER_STRUCT()

}

using namespace DynamicMeshSelectionTriangleVisibilityPassLocals;

FDynamicMeshSelectionVisibilityBuffer AddDynamicMeshSelectionTriangleVisibilityPass(
	FRDGBuilder& InOutGraphBuilder, const FDynamicMeshSelectionTriangleVisibilityInputs& InVisibilityInputs, FRDGBufferRef InTrianglePositions)
{
	FDynamicMeshSelectionVisibilityBuffer Result;
	if (InVisibilityInputs.PixelSpace.IsValid() == false)
	{
		return Result;
	}

	if (InTrianglePositions == nullptr)
	{
		return Result;
	}

	check(InTrianglePositions->GetSize() % (3u * sizeof(FVector3f)) == 0);

	Result.TrianglePositions = InTrianglePositions;
	Result.LocalToClip = InVisibilityInputs.LocalToClip;
	Result.LocalViewOrigin = InVisibilityInputs.LocalViewOrigin;
	Result.LocalViewDirection = InVisibilityInputs.LocalViewDirection;
	Result.bPerspective = InVisibilityInputs.bPerspective;
	Result.PixelSpace = InVisibilityInputs.PixelSpace;

	const FIntPoint TargetSize = InVisibilityInputs.PixelSpace.ViewRect.Size();
	Result.TriangleIndex = InOutGraphBuilder.CreateTexture(
		FRDGTextureDesc::Create2D(
			TargetSize, PF_R32_UINT, FClearValueBinding::Black,
			TexCreate_RenderTargetable | TexCreate_ShaderResource | TexCreate_UAV),
		TEXT("DynamicMeshSelection.TriangleIndex"));

	Result.Depth = InOutGraphBuilder.CreateTexture(
		FRDGTextureDesc::Create2D(
			TargetSize, PF_DepthStencil, FClearValueBinding::DepthFar,
			TexCreate_DepthStencilTargetable | TexCreate_ShaderResource),
		TEXT("DynamicMeshSelection.SurfaceDepth"));

	Result.DepthGradient = InOutGraphBuilder.CreateTexture(
		FRDGTextureDesc::Create2D(
			TargetSize, PF_G32R32F, FClearValueBinding::Black,
			TexCreate_RenderTargetable | TexCreate_ShaderResource),
		TEXT("DynamicMeshSelection.SurfaceDepthGradient"));

	AddClearUAVPass(InOutGraphBuilder, InOutGraphBuilder.CreateUAV(Result.TriangleIndex), NoTriangle);

	FTriangleVisibilityPassParameters* Parameters = InOutGraphBuilder.AllocParameters<FTriangleVisibilityPassParameters>();
	Parameters->VertexShader.LocalToClip = InVisibilityInputs.LocalToClip;
	Parameters->PixelShader.FrontFaceSign = InVisibilityInputs.LocalToWorld.RotDeterminant() < 0.0 ? -1.0f : 1.0f;
	Parameters->TrianglePositions = InTrianglePositions;

	Parameters->RenderTargets[0] = FRenderTargetBinding(Result.TriangleIndex, ERenderTargetLoadAction::ELoad);
	Parameters->RenderTargets[1] = FRenderTargetBinding(Result.DepthGradient, ERenderTargetLoadAction::EClear);
	Parameters->RenderTargets.DepthStencil = FDepthStencilBinding(
		Result.Depth, ERenderTargetLoadAction::EClear, ERenderTargetLoadAction::ENoAction,
		FExclusiveDepthStencil::DepthWrite_StencilNop);

	TShaderMapRef<FDynamicMeshSelectionTriangleVisibilityVS> VertexShader(GetGlobalShaderMap(GMaxRHIShaderPlatform));
	TShaderMapRef<FDynamicMeshSelectionTriangleVisibilityPS> PixelShader(GetGlobalShaderMap(GMaxRHIShaderPlatform));

	const uint32 NumTriangles = (uint32)(InTrianglePositions->GetSize() / (3u * sizeof(FVector3f)));

	InOutGraphBuilder.AddPass(
		RDG_EVENT_NAME("DynamicMeshSelection.TriangleVisibility"),
		Parameters,
		ERDGPassFlags::Raster,
		[Parameters, VertexShader, PixelShader, InTrianglePositions, NumTriangles, TargetSize](FRHICommandList& InOutCommandList)
		{
			InOutCommandList.SetViewport(0.0f, 0.0f, 0.0f, (float)TargetSize.X, (float)TargetSize.Y, 1.0f);

			FGraphicsPipelineStateInitializer PipelineState;
			InOutCommandList.ApplyCachedRenderTargets(PipelineState);

			PipelineState.PrimitiveType = PT_TriangleList;
			PipelineState.BlendState = TStaticBlendState<>::GetRHI();
			PipelineState.RasterizerState = TStaticRasterizerState<FM_Solid, CM_None>::GetRHI();
			constexpr bool bEnableDepthWrite = true;
			PipelineState.DepthStencilState = TStaticDepthStencilState<bEnableDepthWrite, CF_DepthNearOrEqual>::GetRHI();

			PipelineState.BoundShaderState.VertexDeclarationRHI = GetDynamicMeshSelectionTriangleVertexDeclaration();
			PipelineState.BoundShaderState.VertexShaderRHI = VertexShader.GetVertexShader();
			PipelineState.BoundShaderState.PixelShaderRHI = PixelShader.GetPixelShader();

			SetGraphicsPipelineState(InOutCommandList, PipelineState, 0);

			SetShaderParameters(InOutCommandList, VertexShader, VertexShader.GetVertexShader(), Parameters->VertexShader);
			SetShaderParameters(InOutCommandList, PixelShader, PixelShader.GetPixelShader(), Parameters->PixelShader);

			InOutCommandList.SetStreamSource(0, InTrianglePositions->GetRHI(), 0);
			InOutCommandList.DrawPrimitive(0, NumTriangles, 1);
		});

	return Result;
}

FDynamicMeshSelectableOcclusionParameters GetDynamicMeshSelectableOcclusionParameters(
	FRDGBuilder& InOutGraphBuilder, const FDynamicMeshSelectionVisibilityBuffer& InVisibilityBuffer)
{
	check(InVisibilityBuffer.IsValid());

	const FIntPoint TargetSize = InVisibilityBuffer.PixelSpace.ViewRect.Size();

	FDynamicMeshSelectableOcclusionParameters Parameters;
	Parameters.LocalToClip = InVisibilityBuffer.LocalToClip;
	Parameters.ViewSize = FVector2f((float)TargetSize.X, (float)TargetSize.Y);
	Parameters.bPerspective = InVisibilityBuffer.bPerspective ? 1u : 0u;
	Parameters.LocalViewOrigin = InVisibilityBuffer.LocalViewOrigin;
	Parameters.LocalViewDirection = InVisibilityBuffer.LocalViewDirection;
	Parameters.RelativeCoplanarTolerance = RelativeCoplanarTolerance;
	Parameters.ProjectedTriangleTolerancePixels = ProjectedTriangleTolerancePixels;
	Parameters.TrianglePositions = InOutGraphBuilder.CreateSRV(InVisibilityBuffer.TrianglePositions, PF_R32_FLOAT);
	return Parameters;
}

}
