// Copyright Epic Games, Inc. All Rights Reserved.

#include "Selection/DynamicMeshSelectionTriangleVisibilityPass.h"

#include "GlobalShader.h"
#include "MeshModelingToolsetShaders/Selection/DynamicMeshSelectableShaders.h"
#include "PipelineStateCache.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RHIStaticStates.h"
#include "ShaderParameterStruct.h"

namespace UE::Geometry
{

namespace DynamicMeshSelectionTriangleVisibilityPassLocals
{

static constexpr uint32 NoTriangle = 0x7FFFFFFFu;

BEGIN_SHADER_PARAMETER_STRUCT(FTriangleVisibilityPassParameters, )
	SHADER_PARAMETER_STRUCT_INCLUDE(FDynamicMeshSelectionTriangleVisibilityVS::FParameters, VertexShader)
	SHADER_PARAMETER_STRUCT_INCLUDE(FDynamicMeshSelectionTriangleVisibilityPS::FParameters, PixelShader)

	RDG_BUFFER_ACCESS(TrianglePositions, ERHIAccess::VertexOrIndexBuffer)

	RENDER_TARGET_BINDING_SLOTS()
END_SHADER_PARAMETER_STRUCT()

}

using namespace DynamicMeshSelectionTriangleVisibilityPassLocals;

FDynamicMeshSelectionVisibilityBuffer AddDynamicMeshSelectionTriangleVisibilityPass(
	FRDGBuilder& GraphBuilder, const FDynamicMeshSelectionTriangleVisibilityInputs& Inputs, FRDGBufferRef TrianglePositions)
{
	FDynamicMeshSelectionVisibilityBuffer Result;
	if (Inputs.PixelSpace.IsValid() == false)
	{
		return Result;
	}

	if (TrianglePositions == nullptr)
	{
		return Result;
	}

	check(TrianglePositions->GetSize() % (3u * sizeof(FVector3f)) == 0);

	Result.LocalToClip = Inputs.LocalToClip;
	Result.PixelSpace = Inputs.PixelSpace;

	const FIntPoint TargetSize = Inputs.PixelSpace.ViewRect.Size();
	Result.TriangleIndex = GraphBuilder.CreateTexture(
		FRDGTextureDesc::Create2D(
			TargetSize, PF_R32_UINT, FClearValueBinding::None,
			TexCreate_RenderTargetable | TexCreate_ShaderResource | TexCreate_UAV),
		TEXT("DynamicMeshSelection.TriangleIndex"));

	Result.Depth = GraphBuilder.CreateTexture(
		FRDGTextureDesc::Create2D(
			TargetSize, PF_DepthStencil, FClearValueBinding::DepthFar,
			TexCreate_DepthStencilTargetable | TexCreate_ShaderResource),
		TEXT("DynamicMeshSelection.SurfaceDepth"));

	AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(Result.TriangleIndex), NoTriangle);

	FTriangleVisibilityPassParameters* Parameters = GraphBuilder.AllocParameters<FTriangleVisibilityPassParameters>();
	Parameters->VertexShader.LocalToClip = Inputs.LocalToClip;
	Parameters->PixelShader.FrontFaceSign = Inputs.LocalToWorld.RotDeterminant() < 0.0 ? -1.0f : 1.0f;
	Parameters->TrianglePositions = TrianglePositions;

	Parameters->RenderTargets[0] = FRenderTargetBinding(Result.TriangleIndex, ERenderTargetLoadAction::ELoad);
	Parameters->RenderTargets.DepthStencil = FDepthStencilBinding(
		Result.Depth, ERenderTargetLoadAction::EClear, ERenderTargetLoadAction::ENoAction,
		FExclusiveDepthStencil::DepthWrite_StencilNop);

	TShaderMapRef<FDynamicMeshSelectionTriangleVisibilityVS> VertexShader(GetGlobalShaderMap(GMaxRHIShaderPlatform));
	TShaderMapRef<FDynamicMeshSelectionTriangleVisibilityPS> PixelShader(GetGlobalShaderMap(GMaxRHIShaderPlatform));

	const uint32 NumTriangles = (uint32)(TrianglePositions->GetSize() / (3u * sizeof(FVector3f)));

	GraphBuilder.AddPass(
		RDG_EVENT_NAME("DynamicMeshSelection.TriangleVisibility"),
		Parameters,
		ERDGPassFlags::Raster,
		[Parameters, VertexShader, PixelShader, TrianglePositions, NumTriangles, TargetSize](FRHICommandList& CommandList)
		{
			CommandList.SetViewport(0.0f, 0.0f, 0.0f, (float)TargetSize.X, (float)TargetSize.Y, 1.0f);

			FGraphicsPipelineStateInitializer PipelineState;
			CommandList.ApplyCachedRenderTargets(PipelineState);

			PipelineState.PrimitiveType = PT_TriangleList;
			PipelineState.BlendState = TStaticBlendState<>::GetRHI();
			PipelineState.RasterizerState = TStaticRasterizerState<FM_Solid, CM_None>::GetRHI();
			PipelineState.DepthStencilState = TStaticDepthStencilState<true, CF_DepthNearOrEqual>::GetRHI();

			PipelineState.BoundShaderState.VertexDeclarationRHI = GetDynamicMeshSelectionTriangleVertexDeclaration();
			PipelineState.BoundShaderState.VertexShaderRHI = VertexShader.GetVertexShader();
			PipelineState.BoundShaderState.PixelShaderRHI = PixelShader.GetPixelShader();

			SetGraphicsPipelineState(CommandList, PipelineState, 0);

			SetShaderParameters(CommandList, VertexShader, VertexShader.GetVertexShader(), Parameters->VertexShader);
			SetShaderParameters(CommandList, PixelShader, PixelShader.GetPixelShader(), Parameters->PixelShader);

			CommandList.SetStreamSource(0, TrianglePositions->GetRHI(), 0);
			CommandList.DrawPrimitive(0, NumTriangles, 1);
		});

	return Result;
}

}
