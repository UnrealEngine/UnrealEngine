// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MaterialCache/MaterialCacheGlobalFieldVisualize.h"
#include "MaterialCache/MaterialCache.h"
#include "MaterialCache/MaterialCacheGlobalFieldGrid.h"
#include "MaterialCache/MaterialCacheSceneExtension.h"
#include "MaterialCache/MaterialCacheTagProvider.h"
#include "MaterialCache/MaterialCacheAttribute.h"

#include "GlobalShader.h"
#include "PipelineStateCache.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderUtils.h"
#include "RHIStaticStates.h"
#include "ScenePrivate.h"
#include "SceneTextures.h"
#include "ShaderParameterStruct.h"
#include "ShaderPrintParameters.h"

static constexpr float GMaterialCacheGlobalFieldVisualizeMaxLineWidth = 0.5f;
static constexpr uint32 GMaterialCacheGlobalFieldVisualizeCubeVertices = 8;
static constexpr uint32 GMaterialCacheGlobalFieldVisualizeCubeTriangles = 12;
static constexpr uint32 GMaterialCacheGlobalFieldVisualizeSurfaceLines = 65536;
static constexpr uint32 GMaterialCacheGlobalFieldVisualizeSurfaceTriangles = 65536;

static TAutoConsoleVariable CVarMaterialCacheGlobalFieldVisualize(
	TEXT("r.MaterialCache.GlobalField.Visualize"),
	0,
	TEXT("Ray march the global field grid, slots with no valid field read red\n")
	TEXT(" 0: off\n")
	TEXT(" 1: fields\n")
	TEXT(" 2: slot depth\n")
	TEXT(" 3: contested slots only\n")
	TEXT(" 4: slots, edges by depth\n")
	TEXT(" 5: contest planes\n")
	TEXT(" 6: cost, steps per ray\n")
	TEXT(" 7: surface distance planes around the cursor\n")
	TEXT(" 8: surface distance ticks around the cursor"),
	ECVF_RenderThreadSafe
);

static TAutoConsoleVariable CVarMaterialCacheGlobalFieldVisualizeMaxSteps(
	TEXT("r.MaterialCache.GlobalField.Visualize.MaxSteps"),
	1024,
	TEXT("Lattice units one ray may walk"),
	ECVF_RenderThreadSafe
);

static TAutoConsoleVariable CVarMaterialCacheGlobalFieldVisualizeCostSteps(
	TEXT("r.MaterialCache.GlobalField.Visualize.CostSteps"),
	256,
	TEXT("Steps at the top of the cost ramp"),
	ECVF_RenderThreadSafe
);

static TAutoConsoleVariable CVarMaterialCacheGlobalFieldVisualizeOpacity(
	TEXT("r.MaterialCache.GlobalField.Visualize.Opacity"),
	0.04f,
	TEXT("Face opacity per slot"),
	ECVF_RenderThreadSafe
);

static TAutoConsoleVariable CVarMaterialCacheGlobalFieldVisualizeLineWidth(
	TEXT("r.MaterialCache.GlobalField.Visualize.LineWidth"),
	0.06f,
	TEXT("Edge width in slot units"),
	ECVF_RenderThreadSafe
);

static TAutoConsoleVariable CVarMaterialCacheGlobalFieldVisualizeShowEmptyCells(
	TEXT("r.MaterialCache.GlobalField.Visualize.ShowEmptyCells"),
	0,
	TEXT("Outline claimed cells with no data"),
	ECVF_RenderThreadSafe
);

static TAutoConsoleVariable CVarMaterialCacheGlobalFieldVisualizeSurfaceRadius(
	TEXT("r.MaterialCache.GlobalField.Visualize.SurfaceRadius"),
	64,
	TEXT("Pixels around the cursor that print surface distance planes"),
	ECVF_RenderThreadSafe
);

enum class EMaterialCacheGlobalFieldVisualizeMode : uint32
{
	Fields  = 0,
	Claims  = 1,
	Contest = 2,
	Cells   = 3,
	Planes  = 4,
	Cost    = 5,
	Surface = 6,
	SurfaceTicks = 7,

	Count
};

struct FMaterialCacheSurfaceDistanceBindings
{
	FRHIShaderResourceView* TagBuffer = nullptr;
	FRHITexture* PageTable = nullptr;
	FRHIShaderResourceView* NormalPhysical = nullptr;
	FRHIShaderResourceView* PlanePhysical = nullptr;
	FUintVector4 PhysicalUniform = FUintVector4(0, 0, 0, 0);
	uint32 TileSize = 0;
	bool bWorldSpaceNormal = false;
	bool bValid = false;
};

static FMaterialCacheSurfaceDistanceBindings GetMaterialCacheSurfaceDistanceBindings()
{
	FMaterialCacheSurfaceDistanceBindings Out;
	Out.TagBuffer      = GEmptyStructuredBufferWithUAV->ShaderResourceViewRHI;
	Out.PageTable      = GBlackUintTexture->TextureRHI;
	Out.NormalPhysical = GBlackTextureWithSRV->ShaderResourceViewRHI;
	Out.PlanePhysical  = GBlackTextureWithSRV->ShaderResourceViewRHI;

	TArray<FGuid> TagGuids;
	FMaterialCacheTagProvider::Get().GetTagGuids(TagGuids);

	// Just pick the first tag, for now
	for (const FGuid& TagGuid : TagGuids)
	{
		FMaterialCacheTagLayout Layout;
		if (!FMaterialCacheTagProvider::Get().GetTagLayout(TagGuid, Layout))
		{
			continue;
		}

		int32 NormalLayerIndex = INDEX_NONE;
		int32 PlaneLayerIndex  = INDEX_NONE;
		for (int32 LayerIndex = 0; LayerIndex < Layout.Layers.Num(); LayerIndex++)
		{
			for (const FMaterialCacheAttributeDecl& Declaration : Layout.Layers[LayerIndex].Attributes)
			{
				if (Declaration.Attribute == EMaterialCacheAttribute::Normal && NormalLayerIndex == INDEX_NONE)
				{
					NormalLayerIndex = LayerIndex;
				}

				if (Declaration.Attribute == EMaterialCacheAttribute::SurfaceDistance)
				{
					PlaneLayerIndex = LayerIndex;
				}
			}
		}

		if (NormalLayerIndex == INDEX_NONE || PlaneLayerIndex == INDEX_NONE)
		{
			continue;
		}

		const FMaterialCacheTagBindingData Binding = FMaterialCacheTagProvider::Get().GetBindingData(TagGuid);
		if (!Binding.TagBufferSRV || !Binding.PageTableSRV || !Binding.PhysicalTextureSRVs.IsValidIndex(NormalLayerIndex) || !Binding.PhysicalTextureSRVs.IsValidIndex(PlaneLayerIndex))
		{
			continue;
		}

		const FMaterialCacheTagUniformData Uniform = FMaterialCacheTagProvider::Get().GetUniformData(TagGuid);

		Out.TagBuffer         = Binding.TagBufferSRV;
		Out.PageTable         = Binding.PageTableSRV;
		Out.NormalPhysical    = Binding.PhysicalTextureSRVs[NormalLayerIndex];
		Out.PlanePhysical     = Binding.PhysicalTextureSRVs[PlaneLayerIndex];
		Out.PhysicalUniform   = Uniform.PackedTableUniform;
		Out.TileSize          = Uniform.TileSize;
		Out.bWorldSpaceNormal = Layout.Layers[NormalLayerIndex].bWorldSpaceNormals;
		Out.bValid            = true;

		return Out;
	}

	return Out;
}

BEGIN_SHADER_PARAMETER_STRUCT(FMaterialCacheGlobalFieldVisualizeCommonParameters, )
	SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
	SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FSceneUniformParameters, Scene)
	SHADER_PARAMETER_RDG_TEXTURE(Texture2D, SceneDepthTexture)
	SHADER_PARAMETER(uint32, bDrawInside)
	SHADER_PARAMETER(uint32, VisualizeMode)
	SHADER_PARAMETER(uint32, MaxSteps)
	SHADER_PARAMETER(uint32, CostSteps)
	SHADER_PARAMETER(float, Opacity)
	SHADER_PARAMETER(float, LineWidth)
	SHADER_PARAMETER(uint32, bShowEmptyCells)
END_SHADER_PARAMETER_STRUCT()

class FMaterialCacheGlobalFieldVisualizeVS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FMaterialCacheGlobalFieldVisualizeVS);
	SHADER_USE_PARAMETER_STRUCT(FMaterialCacheGlobalFieldVisualizeVS, FGlobalShader);

	using FParameters = FMaterialCacheGlobalFieldVisualizeCommonParameters;

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return IsMaterialCacheSupported(Parameters.Platform) && IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM6);
	}
};

IMPLEMENT_GLOBAL_SHADER(FMaterialCacheGlobalFieldVisualizeVS, "/Engine/Private/MaterialCache/MaterialCacheGlobalFieldVisualize.usf", "MainVS", SF_Vertex);

class FMaterialCacheGlobalFieldVisualizePS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FMaterialCacheGlobalFieldVisualizePS);
	SHADER_USE_PARAMETER_STRUCT(FMaterialCacheGlobalFieldVisualizePS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_INCLUDE(FMaterialCacheGlobalFieldVisualizeCommonParameters, Common)
		SHADER_PARAMETER_SRV(StructuredBuffer<FMaterialCacheTagEntry>, SurfaceTagBuffer)
		SHADER_PARAMETER_TEXTURE(Texture2D<uint4>, SurfacePageTable)
		SHADER_PARAMETER_SRV(Texture2D, SurfaceNormalPhysical)
		SHADER_PARAMETER_SRV(Texture2D, SurfacePlanePhysical)
		SHADER_PARAMETER_SAMPLER(SamplerState, SurfacePointSampler)
		SHADER_PARAMETER(FUintVector4, SurfacePhysicalUniform)
		SHADER_PARAMETER(uint32, SurfaceTileSize)
		SHADER_PARAMETER(uint32, SurfaceRadius)
		SHADER_PARAMETER(uint32, bSurfaceWorldSpaceNormal)
		SHADER_PARAMETER_STRUCT_INCLUDE(ShaderPrint::FShaderParameters, ShaderPrint)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return IsMaterialCacheSupported(Parameters.Platform) && IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM6);
	}
};

IMPLEMENT_GLOBAL_SHADER(FMaterialCacheGlobalFieldVisualizePS, "/Engine/Private/MaterialCache/MaterialCacheGlobalFieldVisualize.usf", "MainPS", SF_Pixel);

static void DrawMaterialCacheGlobalFieldVisualizeBox(
	FRHICommandList& RHICmdList,
	const FViewInfo& View,
	TShaderMapRef<FMaterialCacheGlobalFieldVisualizeVS> VertexShader,
	TShaderMapRef<FMaterialCacheGlobalFieldVisualizePS> PixelShader,
	const FMaterialCacheGlobalFieldVisualizePS::FParameters* PassParameters,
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
	RHICmdList.DrawIndexedPrimitive(GetUnitCubeIndexBuffer(), 0, 0, GMaterialCacheGlobalFieldVisualizeCubeVertices, 0, GMaterialCacheGlobalFieldVisualizeCubeTriangles, 1);
}

void RenderMaterialCacheGlobalFieldVisualization(
	FRDGBuilder& GraphBuilder,
	FScene& Scene,
	const FSceneTextures& SceneTextures,
	TArrayView<const FViewInfo> Views
)
{
	const int32 ModeIndex = CVarMaterialCacheGlobalFieldVisualize.GetValueOnRenderThread() - 1;
	if (ModeIndex < 0 || ModeIndex >= static_cast<int32>(EMaterialCacheGlobalFieldVisualizeMode::Count))
	{
		return;
	}

	// The visualize shaders only exist on SM6
	if (Views.IsEmpty() || Views[0].GetFeatureLevel() < ERHIFeatureLevel::SM6)
	{
		return;
	}

	// Nothing to draw before the first field registers
	const FMaterialCacheSceneExtension* Extension = Scene.GetExtensionPtr<FMaterialCacheSceneExtension>();
	if (!Extension || !Extension->GetGlobalFieldGrid().GetBindingData().GridSRV)
	{
		return;
	}

	const bool bSurface = ModeIndex == static_cast<int32>(EMaterialCacheGlobalFieldVisualizeMode::Surface) || ModeIndex == static_cast<int32>(EMaterialCacheGlobalFieldVisualizeMode::SurfaceTicks);

	const FMaterialCacheSurfaceDistanceBindings SurfaceBindings = GetMaterialCacheSurfaceDistanceBindings();
	if (bSurface)
	{
		if (!SurfaceBindings.bValid)
		{
			return;
		}

		ShaderPrint::SetEnabled(true);
		ShaderPrint::RequestSpaceForLines(GMaterialCacheGlobalFieldVisualizeSurfaceLines);
		ShaderPrint::RequestSpaceForTriangles(GMaterialCacheGlobalFieldVisualizeSurfaceTriangles);
	}

	RDG_EVENT_SCOPE(GraphBuilder, "MaterialCacheGlobalFieldVisualize");

	for (const FViewInfo& View : Views)
	{
		TShaderMapRef<FMaterialCacheGlobalFieldVisualizeVS> VertexShader(View.ShaderMap);
		TShaderMapRef<FMaterialCacheGlobalFieldVisualizePS> PixelShader(View.ShaderMap);

		// Culling is per draw while being inside the box is decided per vertex, so the box is drawn by the pass whose faces can cover the viewport
		for (uint32 DrawInside = 0; DrawInside < 2; DrawInside++)
		{
			FMaterialCacheGlobalFieldVisualizePS::FParameters* PassParameters = GraphBuilder.AllocParameters<FMaterialCacheGlobalFieldVisualizePS::FParameters>();
			PassParameters->RenderTargets[0]         = FRenderTargetBinding(SceneTextures.Color.Target, ERenderTargetLoadAction::ELoad);
			PassParameters->SurfaceTagBuffer         = SurfaceBindings.TagBuffer;
			PassParameters->SurfacePageTable         = SurfaceBindings.PageTable;
			PassParameters->SurfaceNormalPhysical    = SurfaceBindings.NormalPhysical;
			PassParameters->SurfacePlanePhysical     = SurfaceBindings.PlanePhysical;
			PassParameters->SurfacePointSampler      = TStaticSamplerState<SF_Point, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
			PassParameters->SurfacePhysicalUniform   = SurfaceBindings.PhysicalUniform;
			PassParameters->SurfaceTileSize          = SurfaceBindings.TileSize;
			PassParameters->SurfaceRadius            = static_cast<uint32>(FMath::Max(0, CVarMaterialCacheGlobalFieldVisualizeSurfaceRadius.GetValueOnRenderThread()));
			PassParameters->bSurfaceWorldSpaceNormal = SurfaceBindings.bWorldSpaceNormal ? 1u : 0u;
			ShaderPrint::SetParameters(GraphBuilder, View.ShaderPrintData, PassParameters->ShaderPrint);

			PassParameters->Common.View              = View.ViewUniformBuffer;
			PassParameters->Common.Scene             = GetSceneUniformBufferRef(GraphBuilder, View);
			PassParameters->Common.SceneDepthTexture = SceneTextures.Depth.Resolve;
			PassParameters->Common.bDrawInside       = DrawInside;
			PassParameters->Common.VisualizeMode     = static_cast<uint32>(ModeIndex);
			PassParameters->Common.MaxSteps          = static_cast<uint32>(FMath::Max(1, CVarMaterialCacheGlobalFieldVisualizeMaxSteps.GetValueOnRenderThread()));
			PassParameters->Common.CostSteps         = static_cast<uint32>(FMath::Max(1, CVarMaterialCacheGlobalFieldVisualizeCostSteps.GetValueOnRenderThread()));
			PassParameters->Common.Opacity           = FMath::Clamp(CVarMaterialCacheGlobalFieldVisualizeOpacity.GetValueOnRenderThread(), 0.0f, 1.0f);
			PassParameters->Common.LineWidth         = FMath::Clamp(CVarMaterialCacheGlobalFieldVisualizeLineWidth.GetValueOnRenderThread(), 0.0f, GMaterialCacheGlobalFieldVisualizeMaxLineWidth);
			PassParameters->Common.bShowEmptyCells   = CVarMaterialCacheGlobalFieldVisualizeShowEmptyCells.GetValueOnRenderThread() != 0 ? 1u : 0u;

			const bool bClockwise = (DrawInside != 0) != View.bReverseCulling;

			GraphBuilder.AddPass(
				RDG_EVENT_NAME("March(%s)", DrawInside ? TEXT("Inside") : TEXT("Outside")),
				PassParameters,
				ERDGPassFlags::Raster,
				[VertexShader, PixelShader, PassParameters, &View, bClockwise](FRDGAsyncTask, FRHICommandList& RHICmdList)
			{
				DrawMaterialCacheGlobalFieldVisualizeBox(RHICmdList, View, VertexShader, PixelShader, PassParameters, bClockwise);
			});
		}
	}
}
