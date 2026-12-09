// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PCGRayTracingUVCache.h"
#include "PCGRayTracingUVCacheUtils.h"

#include "RenderingThread.h"
#include "SceneInterface.h"

#if RHI_RAYTRACING

#include "PCGComputeModule.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "HAL/IConsoleManager.h"
#include "PrimitiveSceneProxy.h"
#include "ScenePrivate.h"
#include "ScenePrimitiveDataRenderer.h"
#include "ScenePrimitiveUpdates.h"

static TAutoConsoleVariable<bool> CVarPCGRayTracingUVCache(
	TEXT("pcg.GPU.EnableRayTracingUVCache"),
	true,
	TEXT("When enabled, PCG caches per-primitive UV data in a scene extension to avoid rebuilding it every ray trace dispatch."),
	ECVF_Default);

IMPLEMENT_SCENE_EXTENSION(FPCGRayTracingUVCacheExtension);

namespace PCGRayTracingUVCache
{
	void AddPrimitiveToCache(FPCGRayTracingUVCacheExtension::FCacheWriteView& CacheRW, SceneData::FPrimitiveId ScenePrimitiveId, FPrimitiveSceneProxy* Proxy)
	{
		if (!Proxy || !Proxy->HasRayTracingRepresentation())
		{
			return;
		}

		// Pass nullptr for View to force LOD 0 — PCG always wants highest-detail geometry.
		const FRaytracingVFAttributeData VFData = Proxy->GetRaytracingVFAttributeData(nullptr);
		if (VFData.Sections.IsEmpty() || !VFData.Sections[0].UV.BufferSRV)
		{
			return;
		}

		FPCGRayTracingUVCacheExtension::FCachedEntry& Entry = CacheRW[ScenePrimitiveId];
		Entry.BufferSRV = VFData.Sections[0].UV.BufferSRV;
		Entry.NumCoordinates = VFData.Sections[0].UV.NumCoordinates;
	}
}

class FPCGRayTracingUVCacheUpdater : public ISceneExtensionUpdater
{
	DECLARE_SCENE_EXTENSION_UPDATER(FPCGRayTracingUVCacheUpdater, FPCGRayTracingUVCacheExtension);

public:
	FPCGRayTracingUVCacheUpdater(FPCGRayTracingUVCacheExtension& InExtension)
		: Extension(InExtension)
	{
	}

	virtual void PostSceneUpdate(FRDGBuilder& GraphBuilder, const FScenePostUpdateChangeSet& ChangeSet) override
	{
		if (!Extension.bEnableRequested)
		{
			return;
		}

		LLM_SCOPE_BYTAG(PCGCompute);

		FScenePrimitiveDataRenderer& PrimitiveData = Extension.Scene.PrimitiveData;
		const auto Proxies = PrimitiveData.PrimitiveSceneProxies.GetReadView();
		auto CacheRW = Extension.Cache.GetWriteView();

		if (!Extension.bEnabled)
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(PCGRayTracingUVCache::Initialize);

			for (SceneData::FPrimitiveId ScenePrimitiveId : PrimitiveData.GetIdView())
			{
				PCGRayTracingUVCache::AddPrimitiveToCache(CacheRW, ScenePrimitiveId, Proxies[ScenePrimitiveId]);
			}

			Extension.bEnabled = true;

			UE_LOGF(LogPCGCompute, Verbose, "PCGRayTracingUVCache: Initialized with %d entries from %d scene primitives", Extension.Cache.Num(), Extension.Scene.GetNumPrimitives());

			return;
		}

		for (SceneData::FPrimitiveId ScenePrimitiveId : PrimitiveData.GetIdView(PrimitiveData.MakeFilter().IncludeAdded()))
		{
			PCGRayTracingUVCache::AddPrimitiveToCache(CacheRW, ScenePrimitiveId, Proxies[ScenePrimitiveId]);
		}
	}

private:
	FPCGRayTracingUVCacheExtension& Extension;
};

FPCGRayTracingUVCacheExtension::FPCGRayTracingUVCacheExtension(FScene& InScene)
	: ISceneExtension(InScene)
	, Cache(InScene.PrimitiveData)
{
}

bool FPCGRayTracingUVCacheExtension::ShouldCreateExtension(FScene& Scene)
{
	return IsRayTracingEnabled() && CVarPCGRayTracingUVCache.GetValueOnAnyThread();
}

ISceneExtensionUpdater* FPCGRayTracingUVCacheExtension::CreateUpdater()
{
	return new FPCGRayTracingUVCacheUpdater(*this);
}

#endif // RHI_RAYTRACING

void PCGRayTracingUVCache::RequestEnable_GameThread(FSceneInterface* SceneInterface)
{
#if RHI_RAYTRACING
	if (!SceneInterface)
	{
		return;
	}

	FScene* RenderScene = SceneInterface->GetRenderScene();
	if (!RenderScene)
	{
		return;
	}

	ENQUEUE_RENDER_COMMAND(EnablePCGRTUVCache)([RenderScene](FRHICommandListImmediate&)
	{
		if (FPCGRayTracingUVCacheExtension* Ext = RenderScene->GetExtensionPtr<FPCGRayTracingUVCacheExtension>())
		{
			Ext->RequestEnable();
		}
	});
#endif
}
