// Copyright Epic Games, Inc. All Rights Reserved.

#include "Skinning/SkinningCache.h"
#include "Skinning/SkinningCacheTypes.h"

#include "CanvasTypes.h"
#include "GlobalRenderResources.h"
#include "GlobalShader.h"
#include "PipelineStateCache.h"
#include "ProfilingDebugging/CsvProfiler.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "Rendering/SkeletalMeshLODRenderData.h"
#include "SceneRendering.h"
#include "ScenePrivate.h"
#include "ScreenPass.h"
#include "UnrealEngine.h"

static int32 GSkinningCacheVisualize = 0;
static FAutoConsoleVariableRef CVarSkinningCacheVisualize(
	TEXT("r.Skinning.Cache.Visualize"),
	GSkinningCacheVisualize,
	TEXT("1: replaces the view with the instances drawing from the instanced skinned mesh skinning cache, drawn from their cache entries. Green: entry\n")
	TEXT("skinned this frame. Yellow: held (not visible, keeps its last pose). Blue: entry shared with ray tracing. Red: no entry (reference pose).\n")
	TEXT("2: the same instances colored by the LOD they draw (LOD coloration colors)."),
	ECVF_RenderThreadSafe);

namespace UE::SkinningCache::Private
{
	const FColor VisualizeSkinnedColor(40, 220, 60);
	const FColor VisualizeHeldColor(250, 200, 30);
	const FColor VisualizeSharedColor(30, 200, 250);
	const FColor VisualizeReferencePoseColor(250, 50, 50);
}

class FSkinningCacheVisualizeVS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FSkinningCacheVisualizeVS);
	SHADER_USE_PARAMETER_STRUCT(FSkinningCacheVisualizeVS, FGlobalShader);

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM5);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("VF_SUPPORTS_PRIMITIVE_SCENE_DATA"), 1);
	}

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
		SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FSceneUniformParameters, Scene)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint4>, Instances)
		SHADER_PARAMETER_SRV(Buffer<float>, ReferencePositions)
		SHADER_PARAMETER(uint32, FirstInstance)
	END_SHADER_PARAMETER_STRUCT()
};

class FSkinningCacheVisualizePS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FSkinningCacheVisualizePS);
	SHADER_USE_PARAMETER_STRUCT(FSkinningCacheVisualizePS, FGlobalShader);

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM5);
	}

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()
};

BEGIN_SHADER_PARAMETER_STRUCT(FSkinningCacheVisualizeParameters, )
	SHADER_PARAMETER_STRUCT_INCLUDE(FSkinningCacheVisualizeVS::FParameters, VSParameters)
	SHADER_PARAMETER_STRUCT_INCLUDE(FSkinningCacheVisualizePS::FParameters, PSParameters)
END_SHADER_PARAMETER_STRUCT()

IMPLEMENT_GLOBAL_SHADER(FSkinningCacheVisualizeVS, "/Engine/Private/Skinning/SkinningCacheVisualize.usf", "VisualizeVS", SF_Vertex);
IMPLEMENT_GLOBAL_SHADER(FSkinningCacheVisualizePS, "/Engine/Private/Skinning/SkinningCacheVisualize.usf", "VisualizePS", SF_Pixel);

int32 FSkinningCache::GatherVisualization(
	TFunctionRef<int32(int32 PrimitiveIndex)> GetInstanceSceneDataOffset,
	bool bColorByLOD,
	TArray<FVisualizationDraw>& OutDraws,
	TArray<FUintVector4>& OutInstances) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SkinningCache::GatherVisualization);
	using namespace UE::SkinningCache::Private;

	const TArray<FLinearColor>& LODColors = GEngine->LODColorationColors;
	const uint32 SkinnedColor = VisualizeSkinnedColor.DWColor();
	const uint32 HeldColor = VisualizeHeldColor.DWColor();
#if RHI_RAYTRACING
	const uint32 SharedColor = VisualizeSharedColor.DWColor();
#endif
	const uint32 ReferencePoseColor = VisualizeReferencePoseColor.DWColor();
	int32 NumEntries = 0;

	for (const TUniquePtr<FPrimitive>& PrimitivePtr : Primitives)
	{
		const FPrimitive& Primitive = *PrimitivePtr;
		const int32 InstanceSceneDataOffset = Primitive.Raster.bDrawsReadEntries ? GetInstanceSceneDataOffset(Primitive.PrimitiveIndex) : INDEX_NONE;
		const TConstArrayView<FSkinningCacheInstances::FInstance> PrimitiveInstances = Instances.GetInstances(Primitive.Instances);

		if (InstanceSceneDataOffset == INDEX_NONE || PrimitiveInstances.IsEmpty() || Primitive.NumSlots == 0)
		{
			continue;
		}

		const FSkeletalMeshRenderData& RenderData = Primitive.MeshObject->GetSkeletalMeshRenderData();

		for (int32 LODIndex = 0; LODIndex <= Primitive.MaxLOD; ++LODIndex)
		{
			const FLODTable* LODTable = Primitive.LODTablesByLOD[LODIndex] != INDEX_NONE ? LODTables[Primitive.LODTablesByLOD[LODIndex]].Get() : nullptr;
			FVisualizationDraw Draw
			{
				  .LODData = &RenderData.LODRenderData[LODIndex]
				, .LODIndex = LODIndex
				, .FirstInstance = uint32(OutInstances.Num())
				, .NumInstances = 0
			};
			TBitArray<SceneRenderingBitArrayAllocator> ReadSlots(false, int32(Primitive.NumSlots));

			for (int32 InstanceIndex = 0; InstanceIndex < PrimitiveInstances.Num(); ++InstanceIndex)
			{
				if (PrimitiveInstances[InstanceIndex].LODIndex != LODIndex)
				{
					continue;
				}

				const uint32 Slot = FMath::Min(PrimitiveInstances[InstanceIndex].Slot, Primitive.NumSlots - 1);
				uint32 EntryByteOffset = ~0u;
				uint32 Color = ReferencePoseColor;

				if (LODTable && LODTable->RasterEntries[Slot].IsActive())
				{
					const UE::SkinningCache::FSlotTable::FEntry& Entry = LODTable->RasterEntries[Slot];
					EntryByteOffset = UE::SkinningCache::Layout::GetCurrentPoseOffset(Entry, UE::SkinningCache::Layout::GetNumPoseBytes(LODTable->NumVertices));
					Color = Entry.bWasSkinnedLastPlan ? SkinnedColor : HeldColor;

#if RHI_RAYTRACING
					const bool bTracedFromEntry = LODTable->RayTracing
						&& Primitive.RayTracing.bSharesRasterEntries
						&& LODTable->RayTracing->Slots[Slot].Geometry != INDEX_NONE;

					if (bTracedFromEntry)
					{
						Color = SharedColor;
					}
#endif
					NumEntries += ReadSlots[Slot] ? 0 : 1;
					ReadSlots[Slot] = true;
				}

				if (bColorByLOD && !LODColors.IsEmpty())
				{
					Color = LODColors[FMath::Min(LODIndex, LODColors.Num() - 1)].ToFColor(true).DWColor();
				}

				OutInstances.Add(FUintVector4(uint32(InstanceSceneDataOffset + InstanceIndex), EntryByteOffset, Color, 0));
				++Draw.NumInstances;
			}

			if (Draw.NumInstances > 0)
			{
				OutDraws.Add(Draw);
			}
		}
	}

	return NumEntries;
}

bool UE::SkinningCache::IsVisualizationEnabled()
{
	return GSkinningCacheVisualize != 0;
}

void UE::SkinningCache::AddVisualizationPass(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	FRDGTextureRef Output,
	const FSkinningCache& Cache,
	const FScene& Scene)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SkinningCache::AddVisualizationPass);
	if (View.GetFeatureLevel() < ERHIFeatureLevel::SM5)
	{
		return;
	}

	const bool bColorsLODs = (GSkinningCacheVisualize == 2);

	TArray<FVisualizationDraw> Draws;
	TArray<FUintVector4> Instances;
	const int32 NumEntries = Cache.GatherVisualization([&Scene](int32 PrimitiveIndex)
	{
		const FPrimitiveSceneInfo* SceneInfo = Scene.GetPrimitiveSceneInfo(SceneData::FPrimitiveId{ PrimitiveIndex });
		return SceneInfo ? SceneInfo->GetInstanceSceneDataOffset() : INDEX_NONE;
	}, bColorsLODs, Draws, Instances);
	CSV_CUSTOM_STAT(SkinningRasterCache, VisualizedEntries, NumEntries, ECsvCustomStatOp::Set);

	// Only the cache's instances are shown, depth tested among themselves.
	const FIntRect ViewRect = View.UnscaledViewRect;
	AddClearRenderTargetPass(GraphBuilder, Output, FLinearColor(0.02f, 0.02f, 0.025f, 1.0f), ViewRect);

	struct FLegendLine
	{
		FString Text;
		FLinearColor Swatch = FLinearColor::Transparent;
	};
	TArray<FLegendLine> Legend;
	if (bColorsLODs)
	{
		int32 MaxLOD = 0;
		for (const FVisualizationDraw& Draw : Draws)
		{
			MaxLOD = FMath::Max(MaxLOD, Draw.LODIndex);
		}

		const TArray<FLinearColor>& LODColors = GEngine->LODColorationColors;
		Legend.Add({ .Text = FString::Printf(TEXT("Skinning cache (r.Skinning.Cache.Visualize 2): the LOD each instance draws, %d entries"), NumEntries) });
		for (int32 LODIndex = 0; LODIndex <= MaxLOD && !LODColors.IsEmpty(); ++LODIndex)
		{
			Legend.Add({ .Text = FString::Printf(TEXT("LOD %d"), LODIndex), .Swatch = LODColors[FMath::Min(LODIndex, LODColors.Num() - 1)].ToFColor(true).ReinterpretAsLinear() });
		}

		Legend.Add({ .Text = TEXT("Colors are LODs here, not cache states.") });
	}
	else
	{
		using namespace Private;
		Legend.Add({ .Text = FString::Printf(TEXT("Skinning cache (r.Skinning.Cache.Visualize 1): entry state of each instance, %d entries"), NumEntries) });
		Legend.Add({ .Text = TEXT("Skinned this frame (raster only)"), .Swatch = VisualizeSkinnedColor.ReinterpretAsLinear() });
#if RHI_RAYTRACING
		Legend.Add({ .Text = TEXT("Shared with ray tracing: ray tracing uses this entry"), .Swatch = VisualizeSharedColor.ReinterpretAsLinear() });
#endif
		Legend.Add({ .Text = TEXT("Held: not skinned this frame (no view saw the instance), keeps its last pose"), .Swatch = VisualizeHeldColor.ReinterpretAsLinear() });
		Legend.Add({ .Text = TEXT("No entry: reference pose (over budget or LOD table pending)"), .Swatch = VisualizeReferencePoseColor.ReinterpretAsLinear() });
		Legend.Add({ .Text = TEXT("Raster-only entries of slots ray traced at another LOD show as skinned or held.") });
	}

	if (!Draws.IsEmpty())
	{
		const FGlobalShaderMap* ShaderMap = GetGlobalShaderMap(View.GetShaderPlatform());
		TShaderMapRef<FSkinningCacheVisualizeVS> VertexShader(ShaderMap);
		TShaderMapRef<FSkinningCacheVisualizePS> PixelShader(ShaderMap);

		FRDGTextureRef Depth = GraphBuilder.CreateTexture(FRDGTextureDesc::Create2D(Output->Desc.Extent, PF_DepthStencil, FClearValueBinding::DepthFar,
			TexCreate_DepthStencilTargetable), TEXT("SkinningCache.VisualizeDepth"));

		FSkinningCacheVisualizeParameters* PassParameters = GraphBuilder.AllocParameters<FSkinningCacheVisualizeParameters>();
		PassParameters->VSParameters.View = View.ViewUniformBuffer;
		PassParameters->VSParameters.Scene = View.GetSceneUniforms().GetBuffer(GraphBuilder);
		PassParameters->VSParameters.Instances = GraphBuilder.CreateSRV(CreateStructuredBuffer(GraphBuilder, TEXT("SkinningCache.VisualizeInstances"), Instances));
		PassParameters->PSParameters.RenderTargets[0] = FRenderTargetBinding(Output, ERenderTargetLoadAction::ELoad);
		PassParameters->PSParameters.RenderTargets.DepthStencil = FDepthStencilBinding(Depth, ERenderTargetLoadAction::EClear, FExclusiveDepthStencil::DepthWrite_StencilNop);

		GraphBuilder.AddPass(
			RDG_EVENT_NAME("SkinningCacheVisualize"),
			PassParameters,
			ERDGPassFlags::Raster,
			[VertexShader, PixelShader, PassParameters, ViewRect, Draws = MoveTemp(Draws)](FRDGAsyncTask, FRHICommandList& RHICmdList)
			{
				FGraphicsPipelineStateInitializer GraphicsPSOInit;
				RHICmdList.ApplyCachedRenderTargets(GraphicsPSOInit);
				RHICmdList.SetViewport(ViewRect.Min.X, ViewRect.Min.Y, 0.0f, ViewRect.Max.X, ViewRect.Max.Y, 1.0f);

				GraphicsPSOInit.DepthStencilState = TStaticDepthStencilState<true, CF_DepthNearOrEqual>::GetRHI();
				GraphicsPSOInit.BlendState = TStaticBlendState<>::GetRHI();
				GraphicsPSOInit.RasterizerState = TStaticRasterizerState<FM_Solid, CM_None>::GetRHI();
				GraphicsPSOInit.PrimitiveType = PT_TriangleList;
				GraphicsPSOInit.BoundShaderState.VertexDeclarationRHI = GEmptyVertexDeclaration.VertexDeclarationRHI;
				GraphicsPSOInit.BoundShaderState.VertexShaderRHI = VertexShader.GetVertexShader();
				GraphicsPSOInit.BoundShaderState.PixelShaderRHI = PixelShader.GetPixelShader();
				SetGraphicsPipelineState(RHICmdList, GraphicsPSOInit, 0);
				SetShaderParameters(RHICmdList, PixelShader, PixelShader.GetPixelShader(), PassParameters->PSParameters);

				for (const FVisualizationDraw& Draw : Draws)
				{
					const FRawStaticIndexBuffer16or32Interface* IndexBuffer = Draw.LODData->MultiSizeIndexContainer.GetIndexBuffer();
					if (!IndexBuffer || !IndexBuffer->IndexBufferRHI || !Draw.LODData->StaticVertexBuffers.PositionVertexBuffer.GetSRV())
					{
						continue;
					}

					FSkinningCacheVisualizeVS::FParameters VSParameters = PassParameters->VSParameters;
					VSParameters.FirstInstance = Draw.FirstInstance;
					VSParameters.ReferencePositions = Draw.LODData->StaticVertexBuffers.PositionVertexBuffer.GetSRV();
					SetShaderParameters(RHICmdList, VertexShader, VertexShader.GetVertexShader(), VSParameters);

					for (const FSkelMeshRenderSection& Section : Draw.LODData->RenderSections)
					{
						if (Section.bDisabled)
						{
							continue;
						}

						RHICmdList.DrawIndexedPrimitive(IndexBuffer->IndexBufferRHI, 0, 0, Draw.LODData->GetNumVertices(), Section.BaseIndex, Section.NumTriangles, Draw.NumInstances);
					}
				}
			});
	}

	AddDrawCanvasPass(GraphBuilder, RDG_EVENT_NAME("SkinningCacheVisualizeLegend"), View, FScreenPassRenderTarget(Output, ViewRect, ERenderTargetLoadAction::ELoad),
		[Legend = MoveTemp(Legend)](FCanvas& Canvas)
		{
			const float DPIScale = Canvas.GetDPIScale();
			Canvas.SetBaseTransform(FMatrix(FScaleMatrix(DPIScale) * Canvas.CalcBaseTransform2D(Canvas.GetViewRect().Width(), Canvas.GetViewRect().Height())));

			constexpr float Left = 20.0f;
			constexpr float SwatchSize = 12.0f;
			constexpr float LineHeight = 18.0f;
			float Y = 40.0f;
			for (const FLegendLine& Line : Legend)
			{
				float TextX = Left;
				if (Line.Swatch.A > 0.0f)
				{
					Canvas.DrawTile(Left, Y + 1.0f, SwatchSize, SwatchSize, 0.0f, 0.0f, 1.0f, 1.0f, Line.Swatch);
					TextX += SwatchSize + 8.0f;
				}

				Canvas.DrawShadowedString(TextX, Y, *Line.Text, GetStatsFont(), FLinearColor::White);
				Y += LineHeight;
			}
		});
}
