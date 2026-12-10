// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MaterialCache/MaterialCacheFieldVisualize.h"
#include "MaterialCache/MaterialCache.h"
#include "MaterialCache/MaterialCacheFieldProvider.h"

#include "GlobalShader.h"
#include "PipelineStateCache.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderUtils.h"
#include "RHIStaticStates.h"
#include "ScenePrivate.h"
#include "SceneTextures.h"
#include "ShaderParameterStruct.h"

static constexpr float GMaterialCacheFieldVisualizeMaxLineWidth = 0.5f;
static constexpr uint32 GMaterialCacheFieldVisualizeCubeVertices = 8;
static constexpr uint32 GMaterialCacheFieldVisualizeCubeTriangles = 12;

static TAutoConsoleVariable CVarMaterialCacheFieldVisualize(
	TEXT("r.MaterialCache.Field.Visualize"),
	0,
	TEXT("Ray march the resident fields\n")
	TEXT(" 0: off\n")
	TEXT(" 1: leaf depth\n")
	TEXT(" 2: uv\n")
	TEXT(" 3: cells\n")
	TEXT(" 4: moments\n")
	TEXT(" 5: boundaries"),
	ECVF_RenderThreadSafe
);

static TAutoConsoleVariable CVarMaterialCacheFieldVisualizeTarget(
	TEXT("r.MaterialCache.Field.Visualize.Target"),
	-1,
	TEXT("Resident field index to draw, -1 for all"),
	ECVF_RenderThreadSafe
);

static TAutoConsoleVariable CVarMaterialCacheFieldVisualizeMaxSteps(
	TEXT("r.MaterialCache.Field.Visualize.MaxSteps"),
	256,
	TEXT("Leaves one ray may walk"),
	ECVF_RenderThreadSafe
);

static TAutoConsoleVariable CVarMaterialCacheFieldVisualizeOpacity(
	TEXT("r.MaterialCache.Field.Visualize.Opacity"),
	0.04f,
	TEXT("Face opacity per leaf"),
	ECVF_RenderThreadSafe
);

static TAutoConsoleVariable CVarMaterialCacheFieldVisualizeLineWidth(
	TEXT("r.MaterialCache.Field.Visualize.LineWidth"),
	0.06f,
	TEXT("Edge width in leaf units"),
	ECVF_RenderThreadSafe
);

static TAutoConsoleVariable CVarMaterialCacheFieldVisualizeShowEmptyCells(
	TEXT("r.MaterialCache.Field.Visualize.ShowEmptyCells"),
	0,
	TEXT("Outline empty regions of resident fields"),
	ECVF_RenderThreadSafe
);

enum class EMaterialCacheFieldVisualizeMode : uint32
{
	LeafDepth  = 0,
	UV         = 1,
	Cells      = 2,
	Moments    = 3,
	Boundaries = 4,

	Count
};

BEGIN_SHADER_PARAMETER_STRUCT(FMaterialCacheFieldVisualizeCommonParameters, )
	SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
	SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FSceneUniformParameters, Scene)
	SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint>, InstanceTagOffsets)
	SHADER_PARAMETER_RDG_TEXTURE(Texture2D, SceneDepthTexture)
	SHADER_PARAMETER(uint32, bDrawInside)
	SHADER_PARAMETER(uint32, VisualizeMode)
	SHADER_PARAMETER(uint32, MaxSteps)
	SHADER_PARAMETER(float, Opacity)
	SHADER_PARAMETER(float, LineWidth)
	SHADER_PARAMETER(uint32, bShowEmptyCells)
END_SHADER_PARAMETER_STRUCT()

class FMaterialCacheFieldVisualizeVS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FMaterialCacheFieldVisualizeVS);
	SHADER_USE_PARAMETER_STRUCT(FMaterialCacheFieldVisualizeVS, FGlobalShader);

	using FParameters = FMaterialCacheFieldVisualizeCommonParameters;

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return IsMaterialCacheSupported(Parameters.Platform) && IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM6);
	}
};

IMPLEMENT_GLOBAL_SHADER(FMaterialCacheFieldVisualizeVS, "/Engine/Private/MaterialCache/MaterialCacheFieldVisualize.usf", "MainVS", SF_Vertex);

class FMaterialCacheFieldVisualizePS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FMaterialCacheFieldVisualizePS);
	SHADER_USE_PARAMETER_STRUCT(FMaterialCacheFieldVisualizePS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_INCLUDE(FMaterialCacheFieldVisualizeCommonParameters, Common)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return IsMaterialCacheSupported(Parameters.Platform) && IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM6);
	}
};

IMPLEMENT_GLOBAL_SHADER(FMaterialCacheFieldVisualizePS, "/Engine/Private/MaterialCache/MaterialCacheFieldVisualize.usf", "MainPS", SF_Pixel);

static void DrawMaterialCacheFieldVisualizeBoxes(
	FRHICommandList& RHICmdList,
	const FViewInfo& View,
	TShaderMapRef<FMaterialCacheFieldVisualizeVS> VertexShader,
	TShaderMapRef<FMaterialCacheFieldVisualizePS> PixelShader,
	const FMaterialCacheFieldVisualizePS::FParameters* PassParameters,
	uint32 InstanceCount,
	bool bClockwise)
{
	FGraphicsPipelineStateInitializer GraphicsPSOInit;
	RHICmdList.ApplyCachedRenderTargets(GraphicsPSOInit);
	RHICmdList.SetViewport(View.ViewRect.Min.X, View.ViewRect.Min.Y, 0.0f, View.ViewRect.Max.X, View.ViewRect.Max.Y, 1.0f);

	// Occlusion is resolved in the march, so the box itself neither tests nor writes depth
	GraphicsPSOInit.RasterizerState   = bClockwise ? TStaticRasterizerState<FM_Solid, CM_CW>::GetRHI() : TStaticRasterizerState<FM_Solid, CM_CCW>::GetRHI();
	GraphicsPSOInit.DepthStencilState = TStaticDepthStencilState<false, CF_Always>::GetRHI();
	GraphicsPSOInit.BlendState        = TStaticBlendState<CW_RGB, BO_Add, BF_One, BF_InverseSourceAlpha>::GetRHI();
	GraphicsPSOInit.PrimitiveType     = PT_TriangleList;

	GraphicsPSOInit.BoundShaderState.VertexDeclarationRHI = GetVertexDeclarationFVector4();
	GraphicsPSOInit.BoundShaderState.VertexShaderRHI      = VertexShader.GetVertexShader();
	GraphicsPSOInit.BoundShaderState.PixelShaderRHI       = PixelShader.GetPixelShader();
	SetGraphicsPipelineState(RHICmdList, GraphicsPSOInit, 0);

	SetShaderParameters(RHICmdList, VertexShader, VertexShader.GetVertexShader(), PassParameters->Common);
	SetShaderParameters(RHICmdList, PixelShader, PixelShader.GetPixelShader(), *PassParameters);

	RHICmdList.SetStreamSource(0, GetUnitCubeVertexBuffer(), 0);
	RHICmdList.DrawIndexedPrimitive(GetUnitCubeIndexBuffer(), 0, 0, GMaterialCacheFieldVisualizeCubeVertices, 0, GMaterialCacheFieldVisualizeCubeTriangles, InstanceCount);
}

void RenderMaterialCacheFieldVisualization(
	FRDGBuilder& GraphBuilder,
	const FSceneTextures& SceneTextures,
	TArrayView<const FViewInfo> Views
)
{
	const int32 ModeIndex = CVarMaterialCacheFieldVisualize.GetValueOnRenderThread() - 1;
	if (ModeIndex < 0 || ModeIndex >= static_cast<int32>(EMaterialCacheFieldVisualizeMode::Count))
	{
		return;
	}

	// The visualize shaders only exist on SM6
	if (Views.IsEmpty() || Views[0].GetFeatureLevel() < ERHIFeatureLevel::SM6)
	{
		return;
	}

	// One instance per distinct field
	TArray<uint32> TagOffsets;
	const int32 Target = CVarMaterialCacheFieldVisualizeTarget.GetValueOnRenderThread();
	FMaterialCacheFieldProvider::Get().GetDebugVisualizeTagOffsets(TagOffsets, Target >= 0 ? Target : INDEX_NONE);

	if (TagOffsets.IsEmpty())
	{
		return;
	}

	RDG_EVENT_SCOPE(GraphBuilder, "MaterialCacheFieldVisualize");

	FRDGBufferRef InstanceBuffer = CreateVertexBuffer(
		GraphBuilder,
		TEXT("MaterialCacheFieldVisualize.TagOffsets"),
		FRDGBufferDesc::CreateBufferDesc(sizeof(uint32), TagOffsets.Num()),
		TagOffsets.GetData(),
		TagOffsets.Num() * sizeof(uint32)
	);

	FRDGBufferSRVRef InstanceBufferSRV = GraphBuilder.CreateSRV(InstanceBuffer, PF_R32_UINT);
	const uint32 InstanceCount = static_cast<uint32>(TagOffsets.Num());

	for (const FViewInfo& View : Views)
	{
		TShaderMapRef<FMaterialCacheFieldVisualizeVS> VertexShader(View.ShaderMap);
		TShaderMapRef<FMaterialCacheFieldVisualizePS> PixelShader(View.ShaderMap);

		// Culling is per draw while being inside a field is per instance, so each half is drawn by the pass whose faces can cover the viewport
		for (uint32 DrawInside = 0; DrawInside < 2; DrawInside++)
		{
			FMaterialCacheFieldVisualizePS::FParameters* PassParameters = GraphBuilder.AllocParameters<FMaterialCacheFieldVisualizePS::FParameters>();
			PassParameters->RenderTargets[0]          = FRenderTargetBinding(SceneTextures.Color.Target, ERenderTargetLoadAction::ELoad);
			PassParameters->Common.View               = View.ViewUniformBuffer;
			PassParameters->Common.Scene              = GetSceneUniformBufferRef(GraphBuilder, View);
			PassParameters->Common.InstanceTagOffsets = InstanceBufferSRV;
			PassParameters->Common.SceneDepthTexture  = SceneTextures.Depth.Resolve;
			PassParameters->Common.bDrawInside        = DrawInside;
			PassParameters->Common.VisualizeMode      = static_cast<uint32>(ModeIndex);
			PassParameters->Common.MaxSteps           = static_cast<uint32>(FMath::Max(1, CVarMaterialCacheFieldVisualizeMaxSteps.GetValueOnRenderThread()));
			PassParameters->Common.Opacity            = FMath::Clamp(CVarMaterialCacheFieldVisualizeOpacity.GetValueOnRenderThread(), 0.0f, 1.0f);
			PassParameters->Common.LineWidth          = FMath::Clamp(CVarMaterialCacheFieldVisualizeLineWidth.GetValueOnRenderThread(), 0.0f, GMaterialCacheFieldVisualizeMaxLineWidth);
			PassParameters->Common.bShowEmptyCells    = CVarMaterialCacheFieldVisualizeShowEmptyCells.GetValueOnRenderThread() != 0 ? 1u : 0u;

			const bool bClockwise = (DrawInside != 0) != View.bReverseCulling;

			GraphBuilder.AddPass(
				RDG_EVENT_NAME("March(%s)", DrawInside ? TEXT("Inside") : TEXT("Outside")),
				PassParameters,
				ERDGPassFlags::Raster,
				[VertexShader, PixelShader, PassParameters, &View, InstanceCount, bClockwise](FRDGAsyncTask, FRHICommandList& RHICmdList)
			{
				DrawMaterialCacheFieldVisualizeBoxes(RHICmdList, View, VertexShader, PixelShader, PassParameters, InstanceCount, bClockwise);
			});
		}
	}
}
