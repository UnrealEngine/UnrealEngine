// Copyright Epic Games, Inc. All Rights Reserved.

#include "RayTracing/RayTracingSceneExtension.h"

#if RHI_RAYTRACING

#include "ScenePrimitiveUpdates.h"
#include "ScenePrivate.h"
#include "Nanite/NaniteRayTracing.h"
#include "NaniteSceneProxy.h"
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

static Experimental::FHashElementId FindCullingGroupId(const Experimental::TRobinHoodHashMap<int32, FRayTracingSceneExtension::FRayTracingCullingGroup>& CullingGroups, const FPrimitiveSceneProxy* SceneProxy)
{
	Experimental::FHashElementId CullingGroupId;
	const int32 RayTracingGroupId = SceneProxy->GetRayTracingGroupId();
	if (RayTracingGroupId != FPrimitiveSceneProxy::InvalidRayTracingGroupId)
	{
		CullingGroupId = CullingGroups.FindId(RayTracingGroupId);
	}

	return CullingGroupId;
}

#if DO_CHECK

void FRayTracingSceneExtension::CheckPrimitiveRayTracingData(SceneData::FPrimitiveId ScenePrimitiveId) const
{
	const FPrimitiveRayTracingData& PrimitiveRayTracingData = PrimitiveRayTracingDatas[ScenePrimitiveId];
	const FPrimitiveSceneProxy* SceneProxy = Scene.PrimitiveData.SceneInfos[ScenePrimitiveId]->Proxy;

	check(PrimitiveRayTracingData.RayTracingGeometryGroupHandle == SceneProxy->GetRayTracingGeometryGroupHandle());
	check(PrimitiveRayTracingData.bDrawInGame == SceneProxy->IsDrawnInGame());
	check(PrimitiveRayTracingData.bRayTracingFarField == SceneProxy->IsRayTracingFarField());
	check(PrimitiveRayTracingData.bRetainWhileHidden == (SceneProxy->CastsHiddenShadow() || SceneProxy->AffectsIndirectLightingWhileHidden()));
	check(PrimitiveRayTracingData.bIsVisibleInSceneCaptures == !SceneProxy->IsHiddenInSceneCapture());
	check(PrimitiveRayTracingData.bIsVisibleInSceneCapturesOnly == SceneProxy->IsVisibleInSceneCaptureOnly());
	check(PrimitiveRayTracingData.LightingChannelMask == SceneProxy->GetLightingChannelMask());
	check(PrimitiveRayTracingData.bHasRayTracingRepresentation == SceneProxy->HasRayTracingRepresentation());
	check(PrimitiveRayTracingData.ProxyGeometryType == SceneProxy->GetRayTracingProxyType());

	check(RelevantToPathTracing[ScenePrimitiveId] == IsRelevantToPathTracing(PrimitiveRayTracingData, SceneProxy));

	check(PrimitiveRayTracingGroupIds[ScenePrimitiveId] == FindCullingGroupId(CullingGroups, SceneProxy));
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
		const auto PrimitiveRayTracingGroupIds = Extension.PrimitiveRayTracingGroupIds.GetReadView();

		for (SceneData::FPrimitiveId ScenePrimitiveId : PrimitiveData.GetIdView(PrimitiveData.MakeFilter().OnlyDeleted()))
		{
			UnregisterRemovedPrimitive(SceneInfos[ScenePrimitiveId], PrimitiveRayTracingDatas[ScenePrimitiveId]);

			RemoveFromCullingGroup(ScenePrimitiveId, PrimitiveRayTracingGroupIds[ScenePrimitiveId]);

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

		UpdateCullingGroups();

		{
			const auto SceneInfos = PrimitiveData.SceneInfos.GetReadView();
			auto PrimitiveRayTracingDatasRW = Extension.PrimitiveRayTracingDatas.GetWriteView();

			auto Filter = PrimitiveData.MakeFilter()
				.Dirty(PrimitiveData.IsDrawnChanged)
				.Dirty(PrimitiveData.LightingChannelMask)
				.IncludeAdded();

			for (SceneData::FPrimitiveId ScenePrimitiveId : PrimitiveData.GetIdView(Filter))
			{
				const FPrimitiveSceneProxy* SceneProxy = SceneInfos[ScenePrimitiveId]->Proxy;

				FRayTracingSceneExtension::FPrimitiveRayTracingData& PrimitiveRayTracingData = PrimitiveRayTracingDatasRW[ScenePrimitiveId];

				if (PrimitiveData.DirtyState.IsAdded(ScenePrimitiveId))
				{
					FillPrimitiveRayTracingData(PrimitiveRayTracingData, SceneProxy);

					RegisterAddedPrimitive(SceneInfos[ScenePrimitiveId], PrimitiveRayTracingData);

					// Persistent ids are reused, so clear the flags left behind by the previous occupant of this slot.
					Extension.PrimitiveRayTracingFlags[ScenePrimitiveId] = ERayTracingPrimitiveFlags::None;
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

			for (SceneData::FPrimitiveId ScenePrimitiveId : PrimitiveData.GetIdView(Filter))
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
	static void InitCullingGroupData(FRayTracingSceneExtension::FRayTracingCullingGroup& CullingGroup, const FPrimitiveBounds& MemberBounds)
	{
		CullingGroup.Bounds = MemberBounds.BoxSphereBounds;
		CullingGroup.MinDrawDistance = MemberBounds.MinDrawDistance;
	}

	static void MergeCullingGroupData(FRayTracingSceneExtension::FRayTracingCullingGroup& CullingGroup, const FPrimitiveBounds& MemberBounds)
	{
		CullingGroup.Bounds = CullingGroup.Bounds + MemberBounds.BoxSphereBounds;
		CullingGroup.MinDrawDistance = FMath::Max(CullingGroup.MinDrawDistance, MemberBounds.MinDrawDistance);
	}

	void MarkCullingGroupDirty(Experimental::FHashElementId CullingGroupId)
	{
		DirtyCullingGroups.FindOrAdd(CullingGroupId.GetIndex());
	}

	void RemoveFromCullingGroup(SceneData::FPrimitiveId ScenePrimitiveId, Experimental::FHashElementId CullingGroupId)
	{
		if (!CullingGroupId.IsValid())
		{
			return;
		}

		FRayTracingSceneExtension::FRayTracingCullingGroup& CullingGroup = Extension.CullingGroups.GetByElementId(CullingGroupId).Value;
		CullingGroup.Primitives.RemoveSingleSwap(ScenePrimitiveId);

		if (CullingGroup.Primitives.IsEmpty())
		{
			// The element id may be recycled by a group created in PostSceneUpdate, which initializes its aggregate data itself.
			DirtyCullingGroups.Remove(CullingGroupId.GetIndex());
			Extension.CullingGroups.RemoveByElementId(CullingGroupId);
		}
		else
		{
			MarkCullingGroupDirty(CullingGroupId);
		}
	}

	// Links added primitives into their groups, merging their bounds incrementally, then fully recomputes the aggregate data of every group
	// that lost a member or has a member whose bounds or draw distance changed. Must run before the cached group ids are consumed.
	void UpdateCullingGroups()
	{
		FScenePrimitiveDataRenderer& PrimitiveData = Extension.Scene.PrimitiveData;

		const auto PrimitiveBounds = PrimitiveData.PrimitiveBounds.GetReadView();

		{
			const auto SceneInfos = PrimitiveData.SceneInfos.GetReadView();
			auto PrimitiveRayTracingGroupIdsRW = Extension.PrimitiveRayTracingGroupIds.GetWriteView();

			// Transform, instance and draw distance updates all reach PrimitiveBounds before the extensions' PostSceneUpdate.
			auto Filter = PrimitiveData.MakeFilter()
				.Dirty(PrimitiveData.PrimitiveBounds)
				.IncludeAdded();

			for (SceneData::FPrimitiveId ScenePrimitiveId : PrimitiveData.GetIdView(Filter))
			{
				if (PrimitiveData.DirtyState.IsAdded(ScenePrimitiveId))
				{
					// Always written, since persistent ids are reused and the slot may hold the previous occupant's group id.
					Experimental::FHashElementId CullingGroupId;

					const int32 RayTracingGroupId = SceneInfos[ScenePrimitiveId]->Proxy->GetRayTracingGroupId();
					if (RayTracingGroupId != FPrimitiveSceneProxy::InvalidRayTracingGroupId)
					{
						bool bIsAlreadyInMap = false;
						CullingGroupId = Extension.CullingGroups.FindOrAddId(RayTracingGroupId, FRayTracingSceneExtension::FRayTracingCullingGroup(), bIsAlreadyInMap);

						FRayTracingSceneExtension::FRayTracingCullingGroup& CullingGroup = Extension.CullingGroups.GetByElementId(CullingGroupId).Value;
						CullingGroup.Primitives.Add(ScenePrimitiveId);

						// Merging into a group that is also marked dirty is harmless, the full recompute below overwrites it.
						if (bIsAlreadyInMap)
						{
							MergeCullingGroupData(CullingGroup, PrimitiveBounds[ScenePrimitiveId]);
						}
						else
						{
							InitCullingGroupData(CullingGroup, PrimitiveBounds[ScenePrimitiveId]);
						}
					}

					PrimitiveRayTracingGroupIdsRW[ScenePrimitiveId] = CullingGroupId;
				}
				else if (PrimitiveRayTracingGroupIdsRW[ScenePrimitiveId].IsValid())
				{
					MarkCullingGroupDirty(PrimitiveRayTracingGroupIdsRW[ScenePrimitiveId]);
				}
			}
		}

		for (const int32 CullingGroupIndex : DirtyCullingGroups)
		{
			FRayTracingSceneExtension::FRayTracingCullingGroup& CullingGroup = Extension.CullingGroups.GetByElementId(Experimental::FHashElementId(CullingGroupIndex)).Value;
			check(!CullingGroup.Primitives.IsEmpty());

			InitCullingGroupData(CullingGroup, PrimitiveBounds[CullingGroup.Primitives[0]]);

			for (int32 MemberIndex = 1; MemberIndex < CullingGroup.Primitives.Num(); ++MemberIndex)
			{
				MergeCullingGroupData(CullingGroup, PrimitiveBounds[CullingGroup.Primitives[MemberIndex]]);
			}
		}
	}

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

		if (Nanite::UsesNaniteRayTracing(*SceneProxy))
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

	// FHashElementId::GetIndex() of the FRayTracingSceneExtension::CullingGroups entries to recompute.
	Experimental::TRobinHoodHashSet<int32> DirtyCullingGroups;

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

void FRayTracingSceneExtension::ApplyWorldOffset(const FVector& InOffset)
{
	for (auto& CullingGroupPair : CullingGroups)
	{
		CullingGroupPair.Value.Bounds.Origin += InOffset;
	}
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
