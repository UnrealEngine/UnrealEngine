// Copyright Epic Games, Inc. All Rights Reserved.

#include "LumenRefVisualize.h"
#include "RenderUtils.h"
#include "ScenePrivate.h"
#include "ScreenPass.h"
#include "UnrealEngine.h"
#include "CanvasTypes.h"
#include "StochasticLighting/StochasticLightingVisualize.h"
#include "DeferredShadingRenderer.h"
#include "SceneTextures.h"
#include "Nanite/NaniteRayTracing.h"
#include "Lumen/LumenTracingUtils.h"
#include "Lumen/LumenHardwareRayTracingCommon.h"
#include "LumenRef.h"
#include "LumenRefInternal.h"
#include "LumenRefWorldCache.h"

// Visualization modes for r.LumenRef.Visualize. Keep in sync with the CVar help text below.
#define LUMEN_REF_VISUALIZE_OVERVIEW					1
#define LUMEN_REF_VISUALIZE_GEOMETRY_NORMALS			2
#define LUMEN_REF_VISUALIZE_DIRECT_LIGHTING			3
#define LUMEN_REF_VISUALIZE_WORLD_CACHE				4
#define LUMEN_REF_VISUALIZE_WORLD_CACHE_BASE_COLOR	5

#define LUMEN_REF_VISUALIZE_MIN LUMEN_REF_VISUALIZE_OVERVIEW
#define LUMEN_REF_VISUALIZE_MAX LUMEN_REF_VISUALIZE_WORLD_CACHE_BASE_COLOR

static TAutoConsoleVariable<int32> CVarLumenRefVisualize(
	TEXT("r.LumenRef.Visualize"),
	0,
	TEXT("LumenRef visualization mode:\n")
	TEXT("0 - Disable\n")
	TEXT("1 - ## Overview ##\n")
	TEXT("2 - Geometry Normals\n")
	TEXT("3 - Direct Lighting\n")
	TEXT("4 - World Cache\n")
	TEXT("5 - World Cache Base Color"),
	ECVF_RenderThreadSafe
);

namespace LumenRef
{
	bool IsVisualizeModeValid(int32 VisualizeMode)
	{
		return VisualizeMode >= LUMEN_REF_VISUALIZE_MIN && VisualizeMode <= LUMEN_REF_VISUALIZE_MAX;
	}

	int32 GetVisualizeMode()
	{
		const int32 VisualizeMode = CVarLumenRefVisualize.GetValueOnRenderThread();
		return IsVisualizeModeValid(VisualizeMode) ? VisualizeMode : 0;
	}

	bool IsOverviewVisualizeMode(int32 VisualizeMode)
	{
		return VisualizeMode == LUMEN_REF_VISUALIZE_OVERVIEW;
	}

	bool ShouldAddVisualizePass(const FSceneViewFamily& ViewFamily)
	{
		return LumenRef::IsEnabled(ViewFamily) && GetVisualizeMode() > 0;
	}

	bool ShouldAddVisualizePostProcessingPass(const FViewInfo& View, int32 ViewIndex, const TSharedPtr<FLumenRefFrameTemporaries>& FrameTemporaries, bool bOverview)
	{
		return ShouldAddVisualizePass(*View.Family)
			&& FrameTemporaries.IsValid()
			&& FrameTemporaries->ViewContexts[ViewIndex].WorldCacheHashTable
			&& IsOverviewVisualizeMode(GetVisualizeMode()) == bOverview;
	}
}

#if RHI_RAYTRACING

class FLumenRefVisualizeHardwareRayTracing : public FLumenHardwareRayTracingShaderBase
{
	DECLARE_LUMEN_RAYTRACING_SHADER(FLumenRefVisualizeHardwareRayTracing)

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_INCLUDE(FLumenRefRayTracingParameters, RayTracingParameters)
		SHADER_PARAMETER_STRUCT_INCLUDE(FLumenRefParameters, LumenRefParameters)
		SHADER_PARAMETER_STRUCT_INCLUDE(FLumenRefWorldCacheParameters, LumenRefWorldCacheParameters)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, LumenRefWorldCacheHashTable)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, LumenRefWorldCacheHeader)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint4>, LumenRefWorldCacheData)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint2>, LumenRefWorldCacheMaterial)
		SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<float3>, LumenRefWorldCacheLighting)
		SHADER_PARAMETER_STRUCT_INCLUDE(StochasticLightingVisualize::FTonemappingParameters, TonemappingParameters)
		SHADER_PARAMETER(FIntPoint, OutputViewSize)
		SHADER_PARAMETER(FIntPoint, OutputViewOffset)
		SHADER_PARAMETER(uint32, VisualizeMode)
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float3>, RWSceneColor)
	END_SHADER_PARAMETER_STRUCT()

	using FPermutationDomain = TShaderPermutationDomain<FLumenHardwareRayTracingShaderBase::FBasePermutationDomain>;

	static FPermutationDomain RemapPermutation(FPermutationDomain PermutationVector)
	{
		return PermutationVector;
	}

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters, Lumen::ERayTracingShaderDispatchType ShaderDispatchType)
	{
		FPermutationDomain PermutationVector(Parameters.PermutationId);
		if (RemapPermutation(PermutationVector) != PermutationVector)
		{
			return false;
		}

		return LumenRef::ShouldCompileShaders(Parameters.Platform)
			&& FLumenHardwareRayTracingShaderBase::ShouldCompilePermutation(Parameters, ShaderDispatchType);
	}

	static EShaderPermutationPrecacheRequest ShouldPrecachePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return EShaderPermutationPrecacheRequest::NotPrecached;
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, Lumen::ERayTracingShaderDispatchType ShaderDispatchType, FShaderCompilerEnvironment& OutEnvironment)
	{
		FLumenHardwareRayTracingShaderBase::ModifyCompilationEnvironment(Parameters, ShaderDispatchType, Lumen::ESurfaceCacheSampling::AlwaysResidentPagesWithoutFeedback, OutEnvironment);
		LumenRef::ModifyCompilationEnvironment(Parameters.Platform, OutEnvironment);
	}

	static ERayTracingPayloadType GetRayTracingPayloadType(const int32 PermutationId)
	{
		return ERayTracingPayloadType::RayTracingMaterial;
	}
};

IMPLEMENT_LUMEN_REF_RAYGEN_RAYTRACING_SHADER(FLumenRefVisualizeHardwareRayTracing)

IMPLEMENT_GLOBAL_SHADER(FLumenRefVisualizeHardwareRayTracingRGS, "/Engine/Private/LumenRef/LumenRefVisualize.usf", "LumenRefVisualizeHardwareRayTracingRGS", SF_RayGen);

void LumenRefVisualize::PrepareHardwareRayTracing(const FViewInfo& View, TArray<FRHIRayTracingShader*>& OutRayGenShaders)
{
	if (LumenRef::IsEnabled(*View.Family) && LumenRef::ShouldAddVisualizePass(*View.Family))
	{
		FLumenRefVisualizeHardwareRayTracingRGS::FPermutationDomain PermutationVector;
		PermutationVector = FLumenRefVisualizeHardwareRayTracingRGS::MakePermutationVector(PermutationVector, View);
		PermutationVector = FLumenRefVisualizeHardwareRayTracingRGS::RemapPermutation(PermutationVector);

		TShaderRef<FLumenRefVisualizeHardwareRayTracingRGS> RayGenerationShader = View.ShaderMap->GetShader<FLumenRefVisualizeHardwareRayTracingRGS>(PermutationVector);
		OutRayGenShaders.Add(RayGenerationShader.GetRayTracingShader());
	}
}

#endif // RHI_RAYTRACING

void LumenRefVisualizeTile(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	const FLumenRefViewContext& LumenRefContext,
	FScreenPassTexture Output,
	int32 VisualizeMode,
	int32 VisualizeTileIndex,
	uint32 NumOverviewTilesPerRow)
{
	FIntPoint OutputViewOffset;
	FIntPoint OutputViewSize;
	StochasticLightingVisualize::GetTileOutputView(Output.ViewRect, VisualizeTileIndex, OutputViewOffset, OutputViewSize, NumOverviewTilesPerRow);

#if RHI_RAYTRACING
	if (View.HasRayTracingScene())
	{
		FLumenRefVisualizeHardwareRayTracing::FParameters* PassParameters = GraphBuilder.AllocParameters<FLumenRefVisualizeHardwareRayTracing::FParameters>();

		PassParameters->LumenRefParameters = LumenRefContext.LumenRefParameters;
		LumenRef::SetRayTracingParameters(GraphBuilder, View, PassParameters->RayTracingParameters);

		// World cache
		PassParameters->LumenRefWorldCacheParameters = LumenRefContext.LumenRefWorldCacheParameters;
		PassParameters->LumenRefWorldCacheHashTable = GraphBuilder.CreateSRV(LumenRefContext.WorldCacheHashTable);
		PassParameters->LumenRefWorldCacheHeader = GraphBuilder.CreateSRV(LumenRefContext.WorldCacheHeader);
		PassParameters->LumenRefWorldCacheData = GraphBuilder.CreateSRV(LumenRefContext.WorldCacheData);
		PassParameters->LumenRefWorldCacheMaterial = GraphBuilder.CreateSRV(LumenRefContext.WorldCacheMaterial);
		PassParameters->LumenRefWorldCacheLighting = GraphBuilder.CreateSRV(LumenRefContext.WorldCacheLighting, LumenRefContext.WorldCacheLightingFormat);

		PassParameters->TonemappingParameters = StochasticLightingVisualize::GetTonemappingParameters(GraphBuilder, View, /*bAllowTonemapping*/ true);

		PassParameters->OutputViewOffset = OutputViewOffset;
		PassParameters->OutputViewSize = OutputViewSize;
		PassParameters->VisualizeMode = VisualizeMode;
		PassParameters->RWSceneColor = GraphBuilder.CreateUAV(Output.Texture);

		FLumenRefVisualizeHardwareRayTracing::FPermutationDomain PermutationVector;
		PermutationVector = FLumenRefVisualizeHardwareRayTracing::RemapPermutation(PermutationVector);

		const FIntPoint DispatchResolution = OutputViewSize;

		FLumenRefVisualizeHardwareRayTracingRGS::AddLumenRefRayTracingDispatch(
			GraphBuilder,
			RDG_EVENT_NAME("LumenRefVisualize"),
			View,
			PermutationVector,
			PassParameters,
			DispatchResolution,
			/*bUseMinimalPayload*/ false,
			ERDGPassFlags::Compute);
	}
#endif

	FString LabelText;
	switch (VisualizeMode)
	{
		case LUMEN_REF_VISUALIZE_GEOMETRY_NORMALS:
			LabelText = TEXT("Geometry Normals");
			break;

		case LUMEN_REF_VISUALIZE_DIRECT_LIGHTING:
			LabelText = TEXT("Direct Lighting");
			break;

		case LUMEN_REF_VISUALIZE_WORLD_CACHE:
			LabelText = TEXT("World Cache Lighting, Yellow - unused, Pink - hash collision");
			break;

		case LUMEN_REF_VISUALIZE_WORLD_CACHE_BASE_COLOR:
			LabelText = TEXT("World Cache Base Color");
			break;
	}

	if (!LabelText.IsEmpty())
	{
		AddDrawCanvasPass(GraphBuilder, RDG_EVENT_NAME("LumenRefVisualizeLabel"), View, FScreenPassRenderTarget(Output, ERenderTargetLoadAction::ELoad),
			[&ViewRect = Output.ViewRect, VisualizeTileIndex, NumOverviewTilesPerRow, LabelText](FCanvas& Canvas)
			{
				const float DPIScale = Canvas.GetDPIScale();
				Canvas.SetBaseTransform(FMatrix(FScaleMatrix(DPIScale) * Canvas.CalcBaseTransform2D(Canvas.GetViewRect().Width(), Canvas.GetViewRect().Height())));

				const FLinearColor LabelColor(1, 1, 0);

				FIntPoint OutputViewSize;
				FIntPoint OutputViewOffset;
				StochasticLightingVisualize::GetTileOutputView(ViewRect, VisualizeTileIndex, OutputViewOffset, OutputViewSize, NumOverviewTilesPerRow);

				FIntPoint LabelLocation(OutputViewOffset.X + 2 * StochasticLightingVisualize::OverviewTileMargin, OutputViewOffset.Y + OutputViewSize.Y - 20);
				Canvas.DrawShadowedString(LabelLocation.X / DPIScale, LabelLocation.Y / DPIScale, LabelText, GetStatsFont(), LabelColor);
			});
	}
}

FScreenPassTexture LumenRef::AddVisualizePass(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	int32 ViewIndex,
	FScreenPassTexture SceneColor,
	FScreenPassTexture SceneDepth,
	FScreenPassRenderTarget OverrideOutput,
	const TSharedPtr<FLumenRefFrameTemporaries>& LumenRefFrameTemporaries)
{
	check(SceneColor.IsValid());

	FScreenPassTexture Output = SceneColor;

	if (LumenRef::IsEnabled(*View.Family))
	{
		RDG_EVENT_SCOPE(GraphBuilder, "LumenRefVisualize");

		const int32 VisualizeMode = LumenRef::GetVisualizeMode();
		check(VisualizeMode > 0);

		FRDGTextureDesc VisualizeOutputDesc = SceneColor.Texture->Desc;
		VisualizeOutputDesc.Flags |= TexCreate_UAV | TexCreate_RenderTargetable;
		Output = FScreenPassTexture(GraphBuilder.CreateTexture(VisualizeOutputDesc, TEXT("VisualizeLumenRef")), SceneColor.ViewRect);

		if (IsOverviewVisualizeMode(VisualizeMode))
		{
			FRHICopyTextureInfo CopyInfo;
			AddCopyTexturePass(GraphBuilder, SceneColor.Texture, Output.Texture, CopyInfo);
		}

		if (VisualizeMode == LUMEN_REF_VISUALIZE_OVERVIEW)
		{
			const int32 VisualizeTiles[] = { LUMEN_REF_VISUALIZE_GEOMETRY_NORMALS, LUMEN_REF_VISUALIZE_WORLD_CACHE_BASE_COLOR, LUMEN_REF_VISUALIZE_WORLD_CACHE };

			for (int32 TileIndex = 0; TileIndex < UE_ARRAY_COUNT(VisualizeTiles); ++TileIndex)
			{
				LumenRefVisualizeTile(GraphBuilder, View, LumenRefFrameTemporaries->ViewContexts[ViewIndex], Output, VisualizeTiles[TileIndex], TileIndex, /*NumOverviewTilesPerRow*/ 3);
			}
		}
		else
		{
			LumenRefVisualizeTile(GraphBuilder, View, LumenRefFrameTemporaries->ViewContexts[ViewIndex], Output, VisualizeMode, /*VisualizeTileIndex*/ -1, /*NumOverviewTilesPerRow*/ 1);
		}
	}

	if (OverrideOutput.IsValid())
	{
		AddDrawTexturePass(GraphBuilder, View, Output, OverrideOutput);
		return OverrideOutput;
	}

	return MoveTemp(Output);
}
