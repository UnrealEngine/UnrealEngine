// Copyright Epic Games, Inc. All Rights Reserved.

#include "MaterialCache/MaterialCacheRenderer.h"
#include "DeferredShadingRenderer.h"
#include "MeshPassProcessor.h"
#include "PrimitiveSceneInfo.h"
#include "ScenePrivate.h"
#include "BasePassRendering.h"
#include "StaticMeshBatch.h"
#include "InstanceCulling/InstanceCullingManager.h"
#include "Nanite/NaniteRayTracing.h"
#include "Nanite/NaniteShading.h"
#include "Nanite/NaniteShared.h"
#include "MaterialCache/MaterialCacheShaders.h"
#include "Rendering/NaniteStreamingManager.h"
#include "MaterialCacheDefinitions.h"
#include "MaterialCache/MaterialCacheSceneExtension.h"

BEGIN_GLOBAL_SHADER_PARAMETER_STRUCT(FMaterialCacheUniformParameters, RENDERER_API)
	SHADER_PARAMETER_STRUCT(FSceneTextureUniformParameters, SceneTextures)
	SHADER_PARAMETER       (float,                          InvGamma)
END_GLOBAL_SHADER_PARAMETER_STRUCT()

BEGIN_SHADER_PARAMETER_STRUCT(FMaterialCacheRastShadeParameters,)
	RENDER_TARGET_BINDING_SLOTS()
	SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FViewUniformShaderParameters,  View)
	SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FMaterialCacheUniformParameters, Pass)
	SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FSceneUniformParameters,       Scene)
	SHADER_PARAMETER_STRUCT_INCLUDE    (FInstanceCullingDrawParams,    InstanceCullingDrawParams)
END_SHADER_PARAMETER_STRUCT()

BEGIN_SHADER_PARAMETER_STRUCT(FMaterialCacheNaniteShadeParameters,)
	SHADER_PARAMETER_STRUCT_INCLUDE   (FViewShaderParameters,             View)
	SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FSceneUniformParameters,          Scene)
	SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FNaniteRasterUniformParameters,   NaniteRaster)
	SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FNaniteShadingUniformParameters,  NaniteShading)
	SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FOpaqueBasePassUniformParameters, BasePass)
END_SHADER_PARAMETER_STRUCT()

IMPLEMENT_STATIC_UNIFORM_BUFFER_STRUCT(FMaterialCacheUniformParameters, "MaterialCachePass", SceneTextures);

DECLARE_GPU_STAT(MaterialCacheRenderPages);

struct FMaterialCacheUnwrapPageCommandData
{
	FMeshCommandOneFrameArray VisibleMeshCommands;
	
	TArray<int32, SceneRenderingAllocator> PrimitiveIds;
};

struct FMaterialCacheUnwrapPageNaniteData
{
	TArray<Nanite::FInstanceDraw, SceneRenderingAllocator> InstanceDraws;
	
	TArray<FNaniteShadingBin, SceneRenderingAllocator> ShadingBins;

	FNaniteShadingCommands ShadingCommands;
};

struct FMaterialCacheBlackboardPendingEntry
{
	FMaterialCacheSetup Setup;
	
	TArray<FMaterialCachePageEntry, SceneRenderingAllocator> Pages;
};

struct FMaterialCacheBlackboardData
{
	TArray<FMaterialCacheBlackboardPendingEntry, SceneRenderingAllocator> PendingEntries;
};

RDG_REGISTER_BLACKBOARD_STRUCT(FMaterialCacheBlackboardData);

void AddMeshDrawCommands(FSceneRenderer* Renderer, const FMaterialCacheSetup& Setup, FMaterialCacheUnwrapPageCommandData* CommandData)
{
	auto& SceneExtension = Renderer->Scene->GetExtension<FMaterialCacheSceneExtension>();

	// Ignore nanite	
	const FPrimitiveSceneProxy* PrimitiveSceneProxy = SceneExtension.GetSceneProxy(Setup.PrimitiveComponentId);
	if (!PrimitiveSceneProxy || PrimitiveSceneProxy->IsNaniteMesh())
	{
		return;
	}

	const FPrimitiveSceneInfo* PrimitiveSceneInfo = PrimitiveSceneProxy->GetPrimitiveSceneInfo();
	if (!PrimitiveSceneInfo)
	{
		return;
	}
	
	const FMeshDrawCommandPrimitiveIdInfo MdcId = PrimitiveSceneInfo->GetMDCIdInfo();
	
	for (int32 MeshIndex = 0; MeshIndex < PrimitiveSceneInfo->StaticMeshRelevances.Num(); MeshIndex++)
	{
		const FStaticMeshBatchRelevance& StaticMeshRelevance = PrimitiveSceneInfo->StaticMeshRelevances[MeshIndex];

		const int32 StaticMeshCommandInfoIndex = StaticMeshRelevance.GetStaticMeshCommandInfoIndex(EMeshPass::MaterialCacheProjection);
		if (StaticMeshCommandInfoIndex < 0)
		{
			continue;
		}
		
		const FCachedMeshDrawCommandInfo& CachedMeshDrawCommand = PrimitiveSceneInfo->StaticMeshCommandInfos[StaticMeshCommandInfoIndex];
		const FCachedPassMeshDrawList&    SceneDrawList         = Renderer->Scene->CachedDrawLists[EMeshPass::MaterialCacheProjection];

		const FMeshDrawCommand* MeshDrawCommand;
		
		if (CachedMeshDrawCommand.StateBucketId >= 0)
		{
			FStateBucketMap& Buckets = Renderer->Scene->CachedMeshDrawCommandStateBuckets[EMeshPass::MaterialCacheProjection];
			
			if (!Buckets.ContainsElementId(CachedMeshDrawCommand.StateBucketId))
			{
				continue;
			}
					
			MeshDrawCommand = &Buckets.GetByElementId(CachedMeshDrawCommand.StateBucketId).Key;
		}
		else
		{
			MeshDrawCommand = &SceneDrawList.MeshDrawCommands[CachedMeshDrawCommand.CommandIndex];
		}

		FVisibleMeshDrawCommand Command;
		Command.Setup(
			MeshDrawCommand,
			MdcId,
			CachedMeshDrawCommand.StateBucketId,
			CachedMeshDrawCommand.MeshFillMode,
			CachedMeshDrawCommand.MeshCullMode,
			CachedMeshDrawCommand.Flags,
			CachedMeshDrawCommand.SortKey,
			CachedMeshDrawCommand.CullingPayload,
			EMeshDrawCommandCullingPayloadFlags::NoScreenSizeCull,
			nullptr,
			0
		);

		CommandData->VisibleMeshCommands.Add(Command);
		CommandData->PrimitiveIds.Add(PrimitiveSceneInfo->GetIndex());
	}
}

void AddNanitePrimitives(FSceneRenderer* Renderer, FMaterialCacheBlackboardData& Data, FMaterialCacheUnwrapPageNaniteData* NaniteData)
{
	auto& SceneExtension = Renderer->Scene->GetExtension<FMaterialCacheSceneExtension>();
		
	// We batch process all entries
	uint32 ViewIndex = 0;
	for (const FMaterialCacheBlackboardPendingEntry& PendingEntry : Data.PendingEntries)
	{
		const FPrimitiveSceneProxy* PrimitiveSceneProxy = SceneExtension.GetSceneProxy(PendingEntry.Setup.PrimitiveComponentId);
		if (!PrimitiveSceneProxy)
		{
			return;
		}

		// Ignore non-nanite
		const FPrimitiveSceneInfo* PrimitiveSceneInfo = PrimitiveSceneProxy->GetPrimitiveSceneInfo();
		if (!PrimitiveSceneInfo || !PrimitiveSceneInfo->Proxy->IsNaniteMesh())
		{
			ViewIndex += PendingEntry.Pages.Num();
			continue;
		}
	
		const int32 NumInstances = PrimitiveSceneInfo->GetNumInstanceSceneDataEntries();

		// We allocate a view per page, so push the instances with the incremental index
		for (int32 PageIndex = 0; PageIndex < PendingEntry.Pages.Num(); PageIndex++)
		{
			for (int32 InstanceIndex = 0; InstanceIndex < NumInstances; InstanceIndex++)
			{
				NaniteData->InstanceDraws.Add(Nanite::FInstanceDraw{ static_cast<uint32>(PrimitiveSceneInfo->GetInstanceSceneDataOffset()) + InstanceIndex, ViewIndex });
			}

			ViewIndex++;
		}

		// Accumulate all bins
		for (const FNaniteShadingBin& ShadingBin : PrimitiveSceneInfo->NaniteShadingBins[ENaniteMeshPass::MaterialCache])
		{
			NaniteData->ShadingBins.AddUnique(ShadingBin);
		}
	}
}

static uint32 GetPageCount(const FMaterialCacheBlackboardData& Data)
{
	uint32 PageCount = 0;

	for (const FMaterialCacheBlackboardPendingEntry& PendingEntry : Data.PendingEntries)
	{
		PageCount += PendingEntry.Pages.Num();
	}

	return PageCount;
}

static void RenderStaticMeshPages(
	FSceneRenderer* Renderer, FRDGBuilder& GraphBuilder, FMaterialCacheBlackboardData& Data,
	FMaterialCacheUnwrapPageCommandData* CommandData,
	const FMaterialCacheSetup& Setup, TArray<FMaterialCachePageEntry, SceneRenderingAllocator>& Pages
)
{
	FInstanceCullingResult   InstanceCullingResult;
	FInstanceCullingContext* InstanceCullingContext  = nullptr;
	FRHIBuffer*              PrimitiveIdVertexBuffer = nullptr;

	if (Renderer->Scene->GPUScene.IsEnabled())
	{
		InstanceCullingContext = GraphBuilder.AllocObject<FInstanceCullingContext>(
			TEXT("FInstanceCullingContext"),
			Renderer->Views[0].GetShaderPlatform(),
			nullptr, 
			TArrayView<const int32>(&Renderer->Views[0].SceneRendererPrimaryViewId, 1),
			nullptr
		);
		
		int32 MaxInstances = 0;
		int32 VisibleMeshDrawCommandsNum = 0;
		int32 NewPassVisibleMeshDrawCommandsNum = 0;
		
		InstanceCullingContext->SetupDrawCommands(
			CommandData->VisibleMeshCommands,
			false,
			Renderer->Scene,
			MaxInstances,
			VisibleMeshDrawCommandsNum,
			NewPassVisibleMeshDrawCommandsNum
		);

		InstanceCullingContext->BuildRenderingCommands(
			GraphBuilder,
			Renderer->Scene->GPUScene,
			Renderer->Views[0].DynamicPrimitiveCollector.GetInstanceSceneDataOffset(),
			Renderer->Views[0].DynamicPrimitiveCollector.NumInstances(),
			InstanceCullingResult
		);
	}
	else
	{
		const uint32 PrimitiveIdBufferDataSize = CommandData->PrimitiveIds.Num() * sizeof(int32);

		FPrimitiveIdVertexBufferPoolEntry Entry = GPrimitiveIdVertexBufferPool.Allocate(GraphBuilder.RHICmdList, PrimitiveIdBufferDataSize);
		PrimitiveIdVertexBuffer = Entry.BufferRHI;

		// Copy over primitive ids
		void* RESTRICT PrimitiveData = GraphBuilder.RHICmdList.LockBuffer(PrimitiveIdVertexBuffer, 0, PrimitiveIdBufferDataSize, RLM_WriteOnly);
		FMemory::Memcpy(PrimitiveData, CommandData->PrimitiveIds.GetData(), PrimitiveIdBufferDataSize);
		GraphBuilder.RHICmdList.UnlockBuffer(PrimitiveIdVertexBuffer);

		GPrimitiveIdVertexBufferPool.ReturnToFreeList(Entry);
	}

	// Target texture, contains physical pages
	FRDGTextureRef PhysicalTexture = GraphBuilder.RegisterExternalTexture(Setup.PhysicalRenderTarget);

	// Create intermediate texture for page rendering
	FRDGTextureRef TargetablePagesTexture = GraphBuilder.CreateTexture(FRDGTextureDesc::Create2D(
		Setup.TileSize * FIntPoint(Pages.Num(), 1),
		PhysicalTexture->Desc.Format,
		FClearValueBinding::Black,
		TexCreate_RenderTargetable | TexCreate_ShaderResource
	), TEXT("TargetablePages"));

	FMaterialCacheUniformParameters* PassUniformParameters = GraphBuilder.AllocParameters<FMaterialCacheUniformParameters>();
	SetupSceneTextureUniformParameters(GraphBuilder, &Renderer->GetActiveSceneTextures(), Renderer->Scene->GetFeatureLevel(), ESceneTextureSetupMode::None, PassUniformParameters->SceneTextures);

	// Manually handle gamma correction
	FPooledRenderTargetDesc PhysicalDesc = Setup.PhysicalRenderTarget->GetDesc();
	if (EnumHasAllFlags(PhysicalDesc.Flags, ETextureCreateFlags::SRGB))
	{
		PassUniformParameters->InvGamma = 1.0f / 2.2f;
	}
	else
	{
		PassUniformParameters->InvGamma = 1.0f;
	}
	
	FMaterialCacheRastShadeParameters* MeshPassParameters = GraphBuilder.AllocParameters<FMaterialCacheRastShadeParameters>();
	MeshPassParameters->RenderTargets[0] = FRenderTargetBinding(TargetablePagesTexture, ERenderTargetLoadAction::EClear);
	MeshPassParameters->View = GraphBuilder.CreateUniformBuffer(GraphBuilder.AllocParameters(Renderer->Views[0].CachedViewUniformShaderParameters.Get()));
	MeshPassParameters->Pass = GraphBuilder.CreateUniformBuffer(PassUniformParameters);
	MeshPassParameters->Scene = Renderer->Views[0].GetSceneUniforms().GetBuffer(GraphBuilder);
	InstanceCullingResult.GetDrawParameters(MeshPassParameters->InstanceCullingDrawParams);

	GraphBuilder.AddPass(
		RDG_EVENT_NAME("Page Rasterization (%u pages)", GetPageCount(Data)),
		MeshPassParameters,
		ERDGPassFlags::Raster,
		[
			CommandData,
			Renderer, MeshPassParameters, PrimitiveIdVertexBuffer, InstanceCullingContext, Setup,
			Pages = TArrayView<FMaterialCachePageEntry>(Pages)
		](FRDGAsyncTask, FRHICommandList& RHICmdList) mutable
		{
			for (int32 PageIndex = 0; PageIndex < Pages.Num(); ++PageIndex)
			{
				FMaterialCachePageEntry Page = Pages[PageIndex];

				// TODO: Borders
				// TODO: Add a path for outputting the array index in the VS, avoids needless context rolling
				RHICmdList.SetViewport(
					Setup.TileSize.X * PageIndex, 0, 0,
					Setup.TileSize.X * (PageIndex + 1), Setup.TileSize.Y, 1.0f
				);
				
				FVector4f UnwrapMinAndInvSize{
					Page.UVRect.Min.X,
					Page.UVRect.Min.Y,
					1.0f / (Pages[PageIndex].UVRect.Max.X - Pages[PageIndex].UVRect.Min.X),
					1.0f / (Pages[PageIndex].UVRect.Max.Y - Pages[PageIndex].UVRect.Min.Y)
				};

				TOptional<FUintVector4> RootConstants;
				if (GRHISupportsShaderRootConstants)
				{
					RootConstants = BitCast<FUintVector4>(UnwrapMinAndInvSize);
				}
				else
				{
					check(false); // add support
				}
			
				FGraphicsMinimalPipelineStateSet GraphicsMinimalPipelineStateSet;
				if (Renderer->Scene->GPUScene.IsEnabled())
				{
					FMeshDrawCommandOverrideArgs OverrideArgs = GetMeshDrawCommandOverrideArgs(MeshPassParameters->InstanceCullingDrawParams);
					OverrideArgs.RootConstants = RootConstants;
					
					InstanceCullingContext->SubmitDrawCommands(
						CommandData->VisibleMeshCommands,
						GraphicsMinimalPipelineStateSet,
						OverrideArgs,
						0,
						CommandData->VisibleMeshCommands.Num(),
						1,
						RHICmdList
					);
				}
				else
				{
					FMeshDrawCommandSceneArgs SceneArgs;
					SceneArgs.PrimitiveIdsBuffer = PrimitiveIdVertexBuffer;
					SceneArgs.RootConstants = RootConstants;
				
					SubmitMeshDrawCommandsRange(
						CommandData->VisibleMeshCommands,
						GraphicsMinimalPipelineStateSet,
						SceneArgs,
						FInstanceCullingContext::GetInstanceIdBufferStride(Renderer->Scene->GetShaderPlatform()),
						false,
						0,
						CommandData->VisibleMeshCommands.Num(),
						1,
						RHICmdList
					);
				}
			}
		});

	// TODO: Move copy to CS with BC
	// TODO: This is the most expensive part right now
	for (int32 PageIndex = 0; PageIndex < Pages.Num(); ++PageIndex)
	{
		AddCopyTexturePass(
			GraphBuilder,
			TargetablePagesTexture,
			PhysicalTexture,
			Setup.TileSize * FIntPoint(PageIndex, 0),
			Pages[PageIndex].TileRect.Min,
			Setup.TileSize
		);
	}
}

static void GetNaniteShadingBinData(const FMaterialCacheBlackboardData& Data, FRDGUploadData<UE::HLSL::FMaterialCacheBinData>& Out)
{
	uint32 Offset = 0;
	
	for (const FMaterialCacheBlackboardPendingEntry& Entry : Data.PendingEntries)
	{
		FPooledRenderTargetDesc PhysicalDesc = Entry.Setup.PhysicalRenderTarget->GetDesc();
		
		for (const FMaterialCachePageEntry& Page : Entry.Pages)
		{
			UE::HLSL::FMaterialCacheBinData& BinData = Out[Offset++];
			BinData.PhysicalCoordinate     = FUintVector2(Page.TileRect.Min.X, Page.TileRect.Min.Y);
			BinData.PhysicalBindlessHandle = Entry.Setup.PhysicalRenderTarget->GetRHI()->GetDefaultBindlessHandle().GetIndex();
			BinData.UVMinAndInvSize        = FVector4f(Page.UVRect.Min, Page.UVRect.Max);
			
			// Manually handle gamma correction
			if (EnumHasAllFlags(PhysicalDesc.Flags, ETextureCreateFlags::SRGB))
			{
				BinData.InvGamma = 1.0f / 2.2f;
			}
			else
			{
				BinData.InvGamma = 1.0f;
			}

		}
	}
}

static void GetNaniteRectArray(const FMaterialCacheBlackboardData& Data, const FIntPoint& TileSize, FRDGUploadData<FUintVector4>& Out)
{
	uint32 Offset = 0;
	
	for (int64 EntryIndex = 0; EntryIndex < Data.PendingEntries.Num(); EntryIndex++)
	{
		const FMaterialCacheBlackboardPendingEntry& PendingEntry = Data.PendingEntries[EntryIndex];

		for (int32 PageIndex = 0; PageIndex < PendingEntry.Pages.Num(); PageIndex++)
		{
			Out[Offset] = FUintVector4(
				TileSize.X * Offset,
				0,
				TileSize.X * (Offset + 1),
				TileSize.Y
			);

			Offset++;
		}
	}
}

static void RenderNaniteMeshPages(FSceneRenderer* Renderer, FRDGBuilder& GraphBuilder, FMaterialCacheBlackboardData& Data, FMaterialCacheUnwrapPageNaniteData* NaniteData)
{
	// Hack, need atlassing to support different tile sizes per batch
	FIntPoint TileSize = Data.PendingEntries[0].Setup.TileSize;
	
	const uint32 PageCount = GetPageCount(Data);
	check(NaniteData->InstanceDraws.Num() == PageCount);

	// TODO[MP]: Just need to split up the batches
	checkf(PageCount <= NANITE_MAX_VIEWS_PER_CULL_RASTERIZE_PASS, TEXT("Pending support for > 128 pages per frame"));
	
	// Wait for all bins to finish
	Renderer->Scene->WaitForCacheNaniteMaterialBinsTask();
	
	Nanite::BuildShadingCommands(GraphBuilder, *Renderer->Scene, ENaniteMeshPass::MaterialCache, NaniteData->ShadingCommands, Nanite::EBuildShadingCommandsMode::Custom);

	// Create a view per page, we render all views laid out horizontally across the vis-buffer
	Nanite::FPackedViewArray* NaniteViews = Nanite::FPackedViewArray::CreateWithSetupTask(
		GraphBuilder,
		PageCount,
		[&Data, TileSize, Renderer, PageCount](Nanite::FPackedViewArray::ArrayType& OutViews)
		{
			const FMatrix ProjectionMatrix = FReversedZOrthoMatrix(
				0, TileSize.X,
				0, TileSize.Y,
				1.0f,
				0
			);

			FViewMatrices::FMinimalInitializer Initializer;
			Initializer.ViewRotationMatrix = FMatrix::Identity;
			Initializer.ViewOrigin = FVector::Zero();
			Initializer.ProjectionMatrix = ProjectionMatrix;
			Initializer.ConstrainedViewRect = Renderer->Views[0].SceneViewInitOptions.GetConstrainedViewRect();
			Initializer.StereoPass = Renderer->Views[0].SceneViewInitOptions.StereoPass;
			auto ViewMatrices = FViewMatrices(Initializer);
			
			Nanite::FPackedViewParams Params;
			Params.ViewMatrices = ViewMatrices;
			Params.PrevViewMatrices = ViewMatrices;
			Params.RasterContextSize = FIntPoint(TileSize.X * PageCount, TileSize.Y);
			Params.Flags = 0x0;
			Params.StreamingPriorityCategory = 3;
			Params.MinBoundsRadius = 0;
			Params.ViewLODDistanceFactor = Renderer->Views[0].LODDistanceFactor;
			Params.HZBTestViewRect = Renderer->Views[0].PrevViewInfo.ViewRect;
			Params.MaxPixelsPerEdgeMultipler = 1.0f;
			Params.GlobalClippingPlane = Renderer->Views[0].GlobalClippingPlane;
			Params.SceneRendererPrimaryViewId = Renderer->Views[0].SceneRendererPrimaryViewId;

			uint32_t PageOffset = 0;

			for (const FMaterialCacheBlackboardPendingEntry& PendingEntry : Data.PendingEntries)
			{
				for (const FMaterialCachePageEntry& Page : PendingEntry.Pages)
				{
					Params.ViewRect = FIntRect(
						TileSize.X * PageOffset,
						0,
						TileSize.X * (PageOffset + 1),
						TileSize.Y
					);
					
					Nanite::FPackedView View = Nanite::CreatePackedView(Params);
					
					View.MaterialCacheUnwrapMinAndInvSize = FVector4f(
						Page.UVRect.Min.X,
						Page.UVRect.Min.Y,
						1.0f / (Page.UVRect.Max.X - Page.UVRect.Min.X),
						1.0f / (Page.UVRect.Max.Y - Page.UVRect.Min.Y)
					);
					
					View.MaterialCachePageAdvanceAndInvCount = FVector4f(
						PageOffset / static_cast<float>(PageCount),
						1.0f / PageCount
					);
					
					OutViews.Add(MoveTemp(View));

					PageOffset++;
				}
			}
		});

	// Rasterization view rectangles, one per page
	FRDGUploadData<FUintVector4> RasterRectArray(GraphBuilder, PageCount);
	GetNaniteRectArray(Data, TileSize, RasterRectArray);

	// All shading data, one per page
	FRDGUploadData<UE::HLSL::FMaterialCacheBinData> ShadingDataArray(GraphBuilder, PageCount);
	GetNaniteShadingBinData(Data, ShadingDataArray);
	
	FRDGBufferRef RasterRectBuffer = CreateUploadBuffer(
		GraphBuilder,
		TEXT("MaterialCache.Rects"),
		sizeof(FUintVector4), FMath::RoundUpToPowerOfTwo(RasterRectArray.Num()),
		RasterRectArray
	);

	FRDGBuffer* PackedViewBuffer = CreateStructuredBuffer(
		GraphBuilder,
		TEXT("MaterialCache.PackedViews"),
		NaniteViews->GetViews().GetTypeSize(),
		NaniteViews->NumViews,
		NaniteViews->GetViews().GetData(),
		NaniteViews->GetViews().NumBytes()
	);

	FRDGBuffer* ShadingBinData = CreateByteAddressBuffer(
		GraphBuilder,
		TEXT("MaterialCache.ShadingBinData"),
		ShadingDataArray.NumBytes(), ShadingDataArray.GetData(),
		ShadingDataArray.NumBytes()
	);
	
	Nanite::FSharedContext SharedContext{};
	SharedContext.FeatureLevel = Renderer->Scene->GetFeatureLevel();
	SharedContext.ShaderMap = GetGlobalShaderMap(SharedContext.FeatureLevel);
	SharedContext.Pipeline = Nanite::EPipeline::MaterialCache;

	// Create context, tile all pages horizontally
	Nanite::FRasterContext RasterContext = Nanite::InitRasterContext(
		GraphBuilder,
		SharedContext,
		Renderer->ViewFamily,
		FIntPoint(TileSize.X * PageCount, TileSize.Y),
		FIntRect(0, 0, TileSize.X * PageCount, TileSize.Y),
		Nanite::EOutputBufferMode::VisBuffer,
		true,
		false,
		GraphBuilder.CreateSRV(FRDGBufferSRVDesc(RasterRectBuffer, PF_R32G32B32A32_UINT)),
		PageCount
	);

	// Setup object space config
	Nanite::FConfiguration CullingConfig = {0};
	CullingConfig.SetViewFlags(Renderer->Views[0]);
	CullingConfig.bIsMaterialCache = true;
	CullingConfig.bForceHWRaster = true;
	CullingConfig.bUpdateStreaming = true;

	TUniquePtr<Nanite::IRenderer> NaniteRenderer = Nanite::IRenderer::Create(
		GraphBuilder,
		*Renderer->Scene,
		Renderer->Views[0],
		Renderer->GetSceneUniforms(),
		SharedContext,
		RasterContext,
		CullingConfig,
		FIntRect(),
		nullptr
	);

	Nanite::FRasterResults RasterResults;
	
	NaniteRenderer->DrawGeometry(
		Renderer->Scene->NaniteRasterPipelines[ENaniteMeshPass::MaterialCache],
		RasterResults.VisibilityQuery,
		*NaniteViews,
		NaniteData->InstanceDraws
	);

	NaniteRenderer->ExtractResults(RasterResults);

	const FRDGSystemTextures& SystemTextures = FRDGSystemTextures::Get(GraphBuilder);
	
	FNaniteRasterUniformParameters* RasterUniformParameters = GraphBuilder.AllocParameters<FNaniteRasterUniformParameters>();
	RasterUniformParameters->PageConstants = RasterResults.PageConstants;
	RasterUniformParameters->MaxNodes = Nanite::FGlobalResources::GetMaxNodes();
	RasterUniformParameters->MaxVisibleClusters = Nanite::FGlobalResources::GetMaxVisibleClusters();
	RasterUniformParameters->MaxCandidatePatches = Nanite::FGlobalResources::GetMaxCandidatePatches();
	RasterUniformParameters->MaxPatchesPerGroup = RasterResults.MaxPatchesPerGroup;
	RasterUniformParameters->MeshPass = RasterResults.MeshPass;
	RasterUniformParameters->InvDiceRate = RasterResults.InvDiceRate;
	RasterUniformParameters->RenderFlags = RasterResults.RenderFlags;
	RasterUniformParameters->DebugFlags = RasterResults.DebugFlags;
	
	FNaniteShadingUniformParameters* ShadingUniformParameters = GraphBuilder.AllocParameters<FNaniteShadingUniformParameters>();
	ShadingUniformParameters->ClusterPageData = Nanite::GStreamingManager.GetClusterPageDataSRV(GraphBuilder);
	ShadingUniformParameters->HierarchyBuffer = Nanite::GStreamingManager.GetHierarchySRV(GraphBuilder);
	ShadingUniformParameters->VisibleClustersSWHW = GraphBuilder.CreateSRV(RasterResults.VisibleClustersSWHW);
#if RHI_RAYTRACING
	ShadingUniformParameters->RayTracingCutError = Nanite::GRayTracingManager.GetCutError();
	ShadingUniformParameters->RayTracingDataBuffer = Nanite::GRayTracingManager.GetAuxiliaryDataSRV(GraphBuilder);
#else // RHI_RAYTRACING
	ShadingUniformParameters->RayTracingCutError = 0.0f;
	ShadingUniformParameters->RayTracingDataBuffer = GraphBuilder.CreateSRV(GSystemTextures.GetDefaultStructuredBuffer<uint32>(GraphBuilder));
#endif // RHI_RAYTRACING
	ShadingUniformParameters->VisBuffer64 = RasterContext.VisBuffer64;
	ShadingUniformParameters->DbgBuffer64 = SystemTextures.Black;
	ShadingUniformParameters->DbgBuffer32 = SystemTextures.Black;
	ShadingUniformParameters->ShadingMask = SystemTextures.Black;
	ShadingUniformParameters->ShadingBinData = GraphBuilder.CreateSRV(ShadingBinData);
	ShadingUniformParameters->MultiViewEnabled = 1;
	ShadingUniformParameters->MultiViewIndices = GraphBuilder.CreateSRV(GSystemTextures.GetDefaultStructuredBuffer<uint32>(GraphBuilder));
	ShadingUniformParameters->MultiViewRectScaleOffsets = GraphBuilder.CreateSRV(GSystemTextures.GetDefaultStructuredBuffer<FVector4>(GraphBuilder));
	ShadingUniformParameters->InViews = GraphBuilder.CreateSRV(PackedViewBuffer);
	
	FMaterialCacheNaniteShadeParameters* PassParameters = GraphBuilder.AllocParameters<FMaterialCacheNaniteShadeParameters>();
	PassParameters->NaniteRaster = GraphBuilder.CreateUniformBuffer(RasterUniformParameters);
	PassParameters->NaniteShading = GraphBuilder.CreateUniformBuffer(ShadingUniformParameters);
	PassParameters->View = Renderer->Views[0].GetShaderParameters();
	PassParameters->Scene = Renderer->Views[0].GetSceneUniforms().GetBuffer(GraphBuilder);
	
	GraphBuilder.AddPass(
		RDG_EVENT_NAME("Page Shading (%u pages)", PageCount),
		PassParameters,
		ERDGPassFlags::Compute | ERDGPassFlags::NeverCull,
		[
			PageCount, TileSize, NaniteData
		] (FRDGAsyncTask, FRHIComputeCommandList& RHICmdList) mutable
		{
			// TODO: Properly implement support for multiple bins
			check(NaniteData->ShadingBins.Num() == 1);

			// Should be completed by the setup task
			check(NaniteData->ShadingCommands.BuildCommandsTask.IsCompleted());

			FRHIBatchedShaderParameters& BatchedParameters = RHICmdList.GetScratchShaderParameters();
			check(!BatchedParameters.HasParameters());
			
			if (NaniteData->ShadingCommands.Commands.IsEmpty() ||
				!NaniteData->ShadingCommands.CommandLookup.IsValidIndex(NaniteData->ShadingBins[0].BinIndex))
			{
				return;
			}

			const int32 CommandIndex = NaniteData->ShadingCommands.CommandLookup[NaniteData->ShadingBins[0].BinIndex];
			FNaniteShadingCommand& ShadingCommand = NaniteData->ShadingCommands.Commands[CommandIndex];
			check(ShadingCommand.ShadingBin == NaniteData->ShadingBins[0].BinIndex);

			if (!ShadingCommand.Pipeline->ShaderBindings)
			{
				return;
			}

			FRHIBatchedShaderParameters& ShadingParameters = RHICmdList.GetScratchShaderParameters();
			ShadingCommand.PassData.X = ShadingCommand.ShadingBin;
			ShadingCommand.PassData.Y = !ShadingCommand.Pipeline->bNoDerivativeOps;
			ShadingCommand.PassData.Z = static_cast<uint32>(ENaniteMeshPass::MaterialCache);
			ShadingCommand.PassData.W = PageCount;

			SetComputePipelineState(RHICmdList, ShadingCommand.Pipeline->ComputeShader);

			ShadingCommand.Pipeline->ShaderBindings->SetParameters(ShadingParameters);
			ShadingCommand.Pipeline->MaterialCacheData->TypedShader->SetPassParameters(
				ShadingParameters,
				ShadingCommand.PassData
			);

			RHICmdList.SetBatchedShaderParameters(ShadingCommand.Pipeline->ComputeShader, ShadingParameters);
			
			if (GRHISupportsShaderRootConstants)
			{
				RHICmdList.SetShaderRootConstants(ShadingCommand.PassData);
			}
			
			RHICmdList.DispatchComputeShader(
				FMath::DivideAndRoundUp(TileSize.X * TileSize.Y, 64),
				PageCount,
				1
			);
		}
	);
}

void MaterialCacheEnqueuePages(
	FRDGBuilder& GraphBuilder,
	const FMaterialCacheSetup& Setup,
	const TArrayView<FMaterialCachePageEntry>& Pages
)
{
	if (Pages.IsEmpty())
	{
		return;
	}

	auto& Data = GraphBuilder.Blackboard.GetOrCreate<FMaterialCacheBlackboardData>();
	
	FMaterialCacheBlackboardPendingEntry& Entry = Data.PendingEntries.Emplace_GetRef();
	Entry.Setup = Setup;
	Entry.Pages = Pages;
}

void MaterialCacheRenderPages(FRDGBuilder& GraphBuilder, FSceneRenderer* Renderer)
{
	RDG_EVENT_SCOPE_STAT(GraphBuilder, MaterialCacheRenderPages, "MaterialCacheRenderPages");
	RDG_GPU_STAT_SCOPE(GraphBuilder, MaterialCacheRenderPages);
	
	auto& Data = GraphBuilder.Blackboard.GetOrCreate<FMaterialCacheBlackboardData>();
	if (Data.PendingEntries.IsEmpty())
	{
		return;
	}

	// Render rasterization pages
	// TODO[MP]: Batch different entries
	for (FMaterialCacheBlackboardPendingEntry& PendingEntry : Data.PendingEntries)
	{
		auto* CommandData = GraphBuilder.AllocObject<FMaterialCacheUnwrapPageCommandData>();
		AddMeshDrawCommands(Renderer, PendingEntry.Setup, CommandData);

		if (!CommandData->PrimitiveIds.IsEmpty())
		{
			RenderStaticMeshPages(Renderer, GraphBuilder, Data, CommandData, PendingEntry.Setup, PendingEntry.Pages);
		}
	}

	// Render nanite pages
	{
		auto* NaniteData = GraphBuilder.AllocObject<FMaterialCacheUnwrapPageNaniteData>();
		AddNanitePrimitives(Renderer, Data, NaniteData);

		if (!NaniteData->InstanceDraws.IsEmpty() && !NaniteData->ShadingBins.IsEmpty())
		{
			RenderNaniteMeshPages(Renderer, GraphBuilder, Data, NaniteData);
		}
	}
}

