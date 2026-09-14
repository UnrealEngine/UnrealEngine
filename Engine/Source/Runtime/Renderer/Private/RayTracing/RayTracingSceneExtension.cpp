// Copyright Epic Games, Inc. All Rights Reserved.

#include "RayTracing/RayTracingSceneExtension.h"

#if RHI_RAYTRACING

#include "ScenePrimitiveUpdates.h"
#include "ScenePrivate.h"
#include "Nanite/NaniteRayTracing.h"
#include "RayTracingDynamicGeometryUpdateManager.h"
#include "Rendering/RayTracingGeometryManager.h"
#include "RenderUtils.h"

IMPLEMENT_SCENE_EXTENSION(FRayTracingSceneExtension);

static void FillPrimitiveRayTracingData(FRayTracingSceneExtension::FPrimitiveRayTracingData& OutPrimitiveRayTracingData, const FPrimitiveSceneProxy* SceneProxy)
{
	OutPrimitiveRayTracingData.bDrawInGame = SceneProxy->IsDrawnInGame();
	OutPrimitiveRayTracingData.bRayTracingFarField = SceneProxy->IsRayTracingFarField();
	OutPrimitiveRayTracingData.bRetainWhileHidden = SceneProxy->CastsHiddenShadow() || SceneProxy->AffectsIndirectLightingWhileHidden();
	OutPrimitiveRayTracingData.bIsVisibleInSceneCaptures = !SceneProxy->IsHiddenInSceneCapture();
	OutPrimitiveRayTracingData.bIsVisibleInSceneCapturesOnly = SceneProxy->IsVisibleInSceneCaptureOnly();
	OutPrimitiveRayTracingData.bReverseCulling = SceneProxy->IsCullingReversedByComponent();
	OutPrimitiveRayTracingData.LightingChannelMask = SceneProxy->GetLightingChannelMask();
	OutPrimitiveRayTracingData.bHasRayTracingRepresentation = SceneProxy->HasRayTracingRepresentation();
	OutPrimitiveRayTracingData.RayTracingGeometryGroupHandle = SceneProxy->GetRayTracingGeometryGroupHandle();
	OutPrimitiveRayTracingData.ProxyGeometryType = SceneProxy->GetRayTracingProxyType();
}

static bool IsRelevantToPathTracing(const FRayTracingSceneExtension::FPrimitiveRayTracingData& PrimitiveRayTracingData, const FPrimitiveSceneProxy* SceneProxy)
{
	return SceneProxy->IsRayTracingRelevant()
		&& SceneProxy->IsVisibleInRayTracing()
		&& (PrimitiveRayTracingData.bDrawInGame || PrimitiveRayTracingData.bRetainWhileHidden)
		&& SceneProxy->ShouldRenderInMainPass();
}

static Experimental::FHashElementId GetSceneRayTracingGroupId(const FScene& Scene, const FPrimitiveSceneProxy* SceneProxy)
{
	Experimental::FHashElementId SceneRayTracingGroupId;
	const int32 RayTracingGroupId = SceneProxy->GetRayTracingGroupId();
	if (RayTracingGroupId != -1)
	{
		SceneRayTracingGroupId = Scene.PrimitiveRayTracingGroups.FindId(RayTracingGroupId);
	}

	return SceneRayTracingGroupId;
}

#if DO_CHECK

void FRayTracingSceneExtension::CheckPrimitiveRayTracingData(FPersistentPrimitiveIndex ScenePrimitiveId) const
{
	const FPrimitiveRayTracingData& PrimitiveRayTracingData = PrimitiveRayTracingDatas[ScenePrimitiveId];
	const FPrimitiveSceneProxy* SceneProxy = Scene.PrimitiveData.SceneInfos[ScenePrimitiveId]->Proxy;

	check(PrimitiveRayTracingData.RayTracingGeometryGroupHandle == SceneProxy->GetRayTracingGeometryGroupHandle());
	check(PrimitiveRayTracingData.bDrawInGame == SceneProxy->IsDrawnInGame());
	check(PrimitiveRayTracingData.bRayTracingFarField == SceneProxy->IsRayTracingFarField());
	check(PrimitiveRayTracingData.bRetainWhileHidden == (SceneProxy->CastsHiddenShadow() || SceneProxy->AffectsIndirectLightingWhileHidden()));
	check(PrimitiveRayTracingData.bIsVisibleInSceneCaptures == !SceneProxy->IsHiddenInSceneCapture());
	check(PrimitiveRayTracingData.bIsVisibleInSceneCapturesOnly == SceneProxy->IsVisibleInSceneCaptureOnly());
	check(PrimitiveRayTracingData.bReverseCulling == SceneProxy->IsCullingReversedByComponent());
	check(PrimitiveRayTracingData.LightingChannelMask == SceneProxy->GetLightingChannelMask());
	check(PrimitiveRayTracingData.bHasRayTracingRepresentation == SceneProxy->HasRayTracingRepresentation());
	check(PrimitiveRayTracingData.ProxyGeometryType == SceneProxy->GetRayTracingProxyType());

	check(RelevantToPathTracing[ScenePrimitiveId] == IsRelevantToPathTracing(PrimitiveRayTracingData, SceneProxy));

	check(PrimitiveRayTracingGroupIds[ScenePrimitiveId] == GetSceneRayTracingGroupId(Scene, SceneProxy));
}

#endif // DO_CHECK

class FRayTracingSceneExtensionUpdater : public ISceneExtensionUpdater
{
	DECLARE_SCENE_EXTENSION_UPDATER(FRayTracingSceneExtensionUpdater, FRayTracingSceneExtension);

public:
	FRayTracingSceneExtensionUpdater(FRayTracingSceneExtension& InExtension)
		: Extension(InExtension)
	{
	}

	virtual void PreSceneUpdate(FRDGBuilder& GraphBuilder, const FScenePreUpdateChangeSet& ChangeSet) override
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FRayTracingSceneExtensionUpdater::PreSceneUpdate);

		const FScenePrimitiveDataRenderer& PrimitiveData = Extension.Scene.PrimitiveData;

		const auto SceneInfos = PrimitiveData.SceneInfos.GetReadView();
		const auto PrimitiveRayTracingDatas = Extension.PrimitiveRayTracingDatas.GetReadView();

		for (FPersistentPrimitiveIndex ScenePrimitiveId : PrimitiveData.GetIdView(PrimitiveData.MakeFilter().OnlyDeleted()))
		{
			UnregisterRemovedPrimitive(SceneInfos[ScenePrimitiveId], PrimitiveRayTracingDatas[ScenePrimitiveId]);

			if (Extension.RelevantToPathTracing[ScenePrimitiveId])
			{
				bNeedPathTracedInvalidation = true;
			}
		}
	}

	virtual void PostSceneUpdate(FRDGBuilder& GraphBuilder, const FScenePostUpdateChangeSet& ChangeSet) override
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FRayTracingSceneExtensionUpdater::PostSceneUpdate);

		FScenePrimitiveDataRenderer& PrimitiveData = Extension.Scene.PrimitiveData;

		Extension.PrimitiveRayTracingFlags.SetNum(Extension.Scene.GetMaxPersistentPrimitiveIndex());

		{
			const auto SceneInfos = PrimitiveData.SceneInfos.GetReadView();
			auto PrimitiveRayTracingDatasRW = Extension.PrimitiveRayTracingDatas.GetWriteView();
			auto PrimitiveRayTracingGroupIdsRW = Extension.PrimitiveRayTracingGroupIds.GetWriteView();

			auto Filter = PrimitiveData.MakeFilter()
				.Dirty(PrimitiveData.IsDrawnChanged)
				.Dirty(PrimitiveData.LightingChannelMask)
				.IncludeAdded();

			for (FPersistentPrimitiveIndex ScenePrimitiveId : PrimitiveData.GetIdView(Filter))
			{
				const FPrimitiveSceneProxy* SceneProxy = SceneInfos[ScenePrimitiveId]->Proxy;

				FRayTracingSceneExtension::FPrimitiveRayTracingData& PrimitiveRayTracingData = PrimitiveRayTracingDatasRW[ScenePrimitiveId];

				if (PrimitiveData.DirtyState.IsAdded(ScenePrimitiveId))
				{
					FillPrimitiveRayTracingData(PrimitiveRayTracingData, SceneProxy);

					RegisterAddedPrimitive(SceneInfos[ScenePrimitiveId], PrimitiveRayTracingData);

					// Persistent ids are reused, so clear the flags left behind by the previous occupant of this slot.
					Extension.PrimitiveRayTracingFlags[ScenePrimitiveId] = ERayTracingPrimitiveFlags::None;

					PrimitiveRayTracingGroupIdsRW[ScenePrimitiveId] = GetSceneRayTracingGroupId(Extension.Scene, SceneProxy);
				}
				else
				{
					if (PrimitiveData.IsDrawnChanged.IsDirty(ScenePrimitiveId))
					{
						PrimitiveRayTracingData.bDrawInGame = SceneProxy->IsDrawnInGame();
					}

					if (PrimitiveData.LightingChannelMask.IsDirty(ScenePrimitiveId))
					{
						PrimitiveRayTracingData.LightingChannelMask = SceneProxy->GetLightingChannelMask();
					}
				}

				const bool bWasRelevantToPathTracing = Extension.RelevantToPathTracing[ScenePrimitiveId];
				bool bIsRelevantToPathTracing = bWasRelevantToPathTracing;

				if (PrimitiveData.DirtyState.IsAdded(ScenePrimitiveId) || PrimitiveData.IsDrawnChanged.IsDirty(ScenePrimitiveId))
				{
					bIsRelevantToPathTracing = IsRelevantToPathTracing(PrimitiveRayTracingData, SceneProxy);
				}

				if (bIsRelevantToPathTracing != bWasRelevantToPathTracing)
				{
					Extension.RelevantToPathTracing.Set(ScenePrimitiveId, bIsRelevantToPathTracing);
					bNeedPathTracedInvalidation = true;
				}
			}
		}

		{
			const auto Transforms = PrimitiveData.Transforms.GetReadView();

			auto Filter = PrimitiveData.MakeFilter()
				.Dirty(PrimitiveData.Transforms)
				.Dirty(PrimitiveData.InstanceData)
				.All(Extension.RelevantToPathTracing);

			for (FPersistentPrimitiveIndex ScenePrimitiveId : PrimitiveData.GetIdView(Filter))
			{
				if (PrimitiveData.InstanceData.IsDirty(ScenePrimitiveId)
					|| !Transforms[ScenePrimitiveId].Equals(Transforms.GetPreviousValue(ScenePrimitiveId), SMALL_NUMBER))
				{
					bNeedPathTracedInvalidation = true;
					break;
				}
			}
		}

		if (bNeedPathTracedInvalidation)
		{
			Extension.Scene.InvalidatePathTracedOutput();
		}
	}

private:
	void RegisterAddedPrimitive(FPrimitiveSceneInfo* PrimitiveSceneInfo, const FRayTracingSceneExtension::FPrimitiveRayTracingData& PrimitiveRayTracingData)
	{
		if (!PrimitiveRayTracingData.bHasRayTracingRepresentation)
		{
			return;
		}

		FPrimitiveSceneProxy* SceneProxy = PrimitiveSceneInfo->Proxy;

		if (!PrimitiveRayTracingData.RayTracingGeometryGroupHandle.IsNull())
		{
			// TODO: investigate registering proxy when data is actually cached (for example, in FPrimitiveSceneInfo::CacheRayTracingPrimitives(...))	
			((FRayTracingGeometryManager*)GRayTracingGeometryManager)->RegisterProxyWithCachedRayTracingState(SceneProxy, PrimitiveRayTracingData.RayTracingGeometryGroupHandle);
		}

		if (SceneProxy->IsNaniteMesh())
		{
			Nanite::GRayTracingManager.Add(PrimitiveSceneInfo);
		}
	}

	void UnregisterRemovedPrimitive(FPrimitiveSceneInfo* PrimitiveSceneInfo, const FRayTracingSceneExtension::FPrimitiveRayTracingData& PrimitiveRayTracingData)
	{
		FPrimitiveSceneProxy* SceneProxy = PrimitiveSceneInfo->Proxy;

		ensureMsgf(PrimitiveRayTracingData.bHasRayTracingRepresentation == SceneProxy->HasRayTracingRepresentation(),
			TEXT("Stale bHasRayTracingRepresentation detected. Primitive might have missed requests to update cached ray tracing state."));

		if (!PrimitiveRayTracingData.bHasRayTracingRepresentation)
		{
			return;
		}

		if (!PrimitiveRayTracingData.RayTracingGeometryGroupHandle.IsNull())
		{
			((FRayTracingGeometryManager*)GRayTracingGeometryManager)->UnregisterProxyWithCachedRayTracingState(SceneProxy, PrimitiveRayTracingData.RayTracingGeometryGroupHandle);
		}

		if (SceneProxy->IsNaniteMesh())
		{
			Nanite::GRayTracingManager.Remove(PrimitiveSceneInfo);
		}
	}

	FRayTracingSceneExtension& Extension;

	bool bNeedPathTracedInvalidation = false;
};

FRayTracingSceneExtension::FRayTracingSceneExtension(FScene& InScene)
	: ISceneExtension(InScene)
	, CachedRayTracingData(InScene.PrimitiveData)
	, PrimitiveRayTracingDatas(InScene.PrimitiveData)
	, RelevantToPathTracing(InScene.PrimitiveData)
	, PrimitiveRayTracingGroupIds(InScene.PrimitiveData)
{
	DynamicGeometryUpdateManager = MakePimpl<FRayTracingDynamicGeometryUpdateManager>();
}

void FRayTracingSceneExtension::InitExtension(FScene& InScene)
{
	// PostSceneUpdate needs the pre-update transform to tell an actual move from a redundant transform update.
	InScene.PrimitiveData.Transforms.EnableCopyOnWrite();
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
