// Copyright Epic Games, Inc. All Rights Reserved.

#include "InstanceCullingManager.h"
#include "CoreMinimal.h"
#include "RHI.h"
#include "RendererModule.h"
#include "ShaderParameterMacros.h"
#include "RenderGraphResources.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "SceneRendering.h"
#include "ScenePrivate.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

#include "InstanceCulling/InstanceCullingContext.h"

static int32 GAllowBatchedBuildRenderingCommands = 1;
static FAutoConsoleVariableRef CVarAllowBatchedBuildRenderingCommands(
	TEXT("r.InstanceCulling.AllowBatchedBuildRenderingCommands"),
	GAllowBatchedBuildRenderingCommands,
	TEXT("Whether to allow batching BuildRenderingCommands for GPU instance culling"),
	ECVF_RenderThreadSafe);

FInstanceCullingManager::FInstanceCullingManager(FRDGBuilder& GraphBuilder, const FScene& InScene, FSceneUniformBuffer& InSceneUniforms, TArray<FViewInfo*> &InOutPrimaryViews)
	: Scene(InScene), GPUScene(InScene.GPUScene), SceneUniforms(InSceneUniforms), bIsEnabled(GPUScene.IsEnabled())
{
	DummyUniformBuffer = FInstanceCullingContext::CreateDummyInstanceCullingUniformBuffer(GraphBuilder);

	if (bIsEnabled)
	{
		NumSceneRendererPrimaryViews = InOutPrimaryViews.Num();
		AllocateViews(NumSceneRendererPrimaryViews);
		for (int32 ViewIndex = 0; ViewIndex < InOutPrimaryViews.Num(); ++ViewIndex)
		{
			FViewInfo &View = *InOutPrimaryViews[ViewIndex];
			View.GPUSceneViewId = ViewIndex;
			ensure(View.GPUSceneViewId == RegisterPrimaryView(View));
		}

		ShaderParameters.InViews = nullptr;
		ShaderParameters.NumCullingViews = 0;

		// Create a deferred buffer and flush when all views are registered. This doesn't work when immediate mode is used, and in that case we need to re-upload partial buffers when the buffer is requested
		if (!GraphBuilder.IsImmediateMode())
		{
			CullingViewsRDG = CreateStructuredBuffer(GraphBuilder, TEXT("InstanceCullingManager.Views"), [this]() -> TArray<Nanite::FPackedView>& { return CullingViews; });

			ShaderParameters.InViews = GraphBuilder.CreateSRV(CullingViewsRDG);
			ShaderParameters.NumCullingViews = NumSceneRendererPrimaryViews;
		}
		else
		{
			FlushRegisteredViews(GraphBuilder);
		}
		ShaderParameters.NumSceneRendererPrimaryViews = NumSceneRendererPrimaryViews;
	}
}

FInstanceCullingManager::~FInstanceCullingManager()
{
}

void FInstanceCullingManager::AllocateViews(int32 NumViews)
{
	if (bIsEnabled)
	{
		CullingViews.AddUninitialized(CullingViews.Num() + NumViews);
	}
}

int32 FInstanceCullingManager::RegisterPrimaryView(const FViewInfo& ViewInfo)
{
	Nanite::FPackedViewParams Params;
	Params.ViewMatrices = ViewInfo.ViewMatrices;
	Params.PrevViewMatrices = ViewInfo.PrevViewInfo.ViewMatrices;
	Params.ViewRect = ViewInfo.ViewRect;
	// TODO: faking this here (not needed for culling, until we start involving multi-view and HZB)
	Params.RasterContextSize = ViewInfo.ViewRect.Size();
	Params.ViewLODDistanceFactor = ViewInfo.LODDistanceFactor;
	Params.HZBTestViewRect = FIntRect(0, 0, ViewInfo.PrevViewInfo.ViewRect.Width(), ViewInfo.PrevViewInfo.ViewRect.Height());	// needs to be in HZB space, which is 0,0-based for any view, even stereo/splitscreen ones
	Params.MaxPixelsPerEdgeMultipler = 1.0f;
	Params.InstanceOcclusionQueryMask = ViewInfo.PrevViewInfo.InstanceOcclusionQueryMask;
	Params.SceneRendererPrimaryViewId = ViewInfo.GPUSceneViewId;

	if (ViewInfo.PrevViewInfo.HZB != nullptr)
	{
		check(IsInRenderingThread());

		ViewPrevHZBs.AddUnique(ViewInfo.PrevViewInfo.HZB);
	}	
		
	return RegisterView(Params);
}



int32 FInstanceCullingManager::RegisterView(const Nanite::FPackedViewParams& Params)
{
	if (!bIsEnabled)
	{
		return 0;
	}

	const int32 ViewIndex = NumRegisteredViews.fetch_add(1, std::memory_order_relaxed);
	check(ViewIndex <= CullingViews.Num());
	CullingViews[ViewIndex] = CreatePackedView(Params);
	return ViewIndex;
}

void FInstanceCullingManager::FlushRegisteredViews(FRDGBuilder& GraphBuilder)
{
	const int32 LocalNumRegisteredViews = NumRegisteredViews.load(std::memory_order_relaxed);

	if (ShaderParameters.NumCullingViews != LocalNumRegisteredViews)
	{
		// No need to recreate in deferred upload mode
		if (GraphBuilder.IsImmediateMode())
		{
			CullingViewsRDG = CreateStructuredBuffer(GraphBuilder, TEXT("InstanceCulling.CullingViews"), MakeArrayView<const Nanite::FPackedView>(CullingViews.GetData(), LocalNumRegisteredViews));
			ShaderParameters.InViews = GraphBuilder.CreateSRV(CullingViewsRDG);
		}
		ShaderParameters.NumCullingViews = LocalNumRegisteredViews;
	}
}

int32 FInstanceCullingManager::GetBinIndex(EBatchProcessingMode Mode, const TRefCountPtr<IPooledRenderTarget>& HZB)
{
	if (Mode == EBatchProcessingMode::UnCulled)
	{
		return 0;
	}

	int32 BinIndex;
	// all contexts without a valid HZB go in the first bin, together with the first view's HZB
	if (!HZB.IsValid())
	{
		return 1;
	}

	if (!ViewPrevHZBs.Find(HZB, BinIndex))
	{
		// error: the HZB is not registered correctly
		return -1;
	}

	// bin 0 is used for EBatchProcessingMode::UnCulled batches
	BinIndex += 1;

	return BinIndex;
}

bool FInstanceCullingManager::AllowBatchedBuildRenderingCommands(const FGPUScene& GPUScene)
{
	return GPUScene.IsEnabled() && !!GAllowBatchedBuildRenderingCommands && !FRDGBuilder::IsImmediateMode();
}

void FInstanceCullingManager::BeginDeferredCulling(FRDGBuilder& GraphBuilder)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FInstanceCullingManager::BeginDeferredCulling);
	FlushRegisteredViews(GraphBuilder);

	// Cannot defer pass execution in immediate mode.
	if (!AllowBatchedBuildRenderingCommands(GPUScene))
	{
		return;
	}

	// If there are no instances, there can be no work to perform later.
	if (GPUScene.GetNumInstances() == 0 || NumRegisteredViews.load(std::memory_order_relaxed) == 0)
	{
		return;
	}

	DeferredContext = FInstanceCullingContext::CreateDeferredContext(GraphBuilder, GPUScene, *this);
}

FInstanceCullingManager::FShaderParameters FInstanceCullingManager::GetShaderParameters(FRDGBuilder& GraphBuilder)
{
	FlushRegisteredViews(GraphBuilder);
	return ShaderParameters;
}
