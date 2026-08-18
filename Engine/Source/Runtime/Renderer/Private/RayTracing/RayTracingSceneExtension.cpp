// Copyright Epic Games, Inc. All Rights Reserved.

#include "RayTracing/RayTracingSceneExtension.h"

#if RHI_RAYTRACING

#include "ScenePrimitiveUpdates.h"
#include "ScenePrivate.h"
#include "RayTracingDynamicGeometryUpdateManager.h"
#include "RenderUtils.h"

IMPLEMENT_SCENE_EXTENSION(FRayTracingSceneExtension);

class FRayTracingSceneExtensionUpdater : public ISceneExtensionUpdater
{
	DECLARE_SCENE_EXTENSION_UPDATER(FRayTracingSceneExtensionUpdater, FRayTracingSceneExtension);

public:
	FRayTracingSceneExtensionUpdater(FRayTracingSceneExtension& InExtension)
		: Extension(InExtension)
	{
	}

	virtual void PostSceneUpdate(FRDGBuilder& GraphBuilder, const FScenePostUpdateChangeSet& ChangeSet) override
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FRayTracingSceneExtensionUpdater::PostSceneUpdate);

		FScenePrimitiveDataRenderer& PrimitiveData = Extension.Scene.PrimitiveData;
		const auto SceneInfos = PrimitiveData.SceneInfos.GetReadView();

		auto Filter = PrimitiveData.MakeFilter()
			.Dirty(PrimitiveData.IsDrawnChanged)
			.Dirty(PrimitiveData.LightingChannelMask);

		for (FPersistentPrimitiveIndex ScenePrimitiveId : PrimitiveData.GetIdView(Filter))
		{
			FPrimitiveSceneInfo* PrimitiveSceneInfo = SceneInfos[ScenePrimitiveId];

			const FPrimitiveSceneProxy* SceneProxy = PrimitiveSceneInfo->Proxy;

			// PrimitiveRayTracingDatas is keyed by packed index.
			FScene::FPrimitiveRayTracingData& PrimitiveRayTracingData = Extension.Scene.PrimitiveRayTracingDatas[PrimitiveSceneInfo->GetIndex()];
			PrimitiveRayTracingData.bDrawInGame = SceneProxy->IsDrawnInGame();
			PrimitiveRayTracingData.LightingChannelMask = SceneProxy->GetLightingChannelMask();
		}
	}

private:
	FRayTracingSceneExtension& Extension;
};

FRayTracingSceneExtension::FRayTracingSceneExtension(FScene& InScene)
	: ISceneExtension(InScene)
	, CachedRayTracingData(InScene.PrimitiveData)
{
	DynamicGeometryUpdateManager = MakePimpl<FRayTracingDynamicGeometryUpdateManager>();
}

bool FRayTracingSceneExtension::ShouldCreateExtension(FScene& Scene)
{
	return IsRayTracingAllowed();
}

ISceneExtensionUpdater* FRayTracingSceneExtension::CreateUpdater()
{
	return new FRayTracingSceneExtensionUpdater(*this);
}

#endif // RHI_RAYTRACING
