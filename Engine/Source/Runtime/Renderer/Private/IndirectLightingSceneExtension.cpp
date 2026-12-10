// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "IndirectLightingSceneExtension.h"
#include "PrecomputedLightVolume.h"
#include "RenderUtils.h"
#include "SceneCore.h"
#include "ScenePrivate.h"
#include "SceneRendering.h"
#include "VolumetricLightmapSceneExtension.h"

IMPLEMENT_SCENE_EXTENSION(FIndirectLightingSceneExtension);

FIndirectLightingSceneExtension::FIndirectLightingSceneExtension(FScene& InScene)
	: ISceneExtension(InScene)
	, Cache(InScene.GetShaderPlatform())
	, UniformBuffers(InScene.PrimitiveData)
	, Allocations(InScene.PrimitiveData)
{
}

FIndirectLightingSceneExtension::~FIndirectLightingSceneExtension()
{
	Cache.ReleaseResource();
}

bool FIndirectLightingSceneExtension::ShouldCreateExtension(FScene& InScene)
{
	return IsStaticLightingAllowed();
}

ISceneExtensionUpdater* FIndirectLightingSceneExtension::CreateUpdater()
{
	return new FIndirectLightingSceneExtensionUpdater(*this);
}

void FIndirectLightingSceneExtension::UpdateCache(FRHICommandListBase& RHICmdList, FSceneRenderer& Renderer, bool bAllowUnbuiltPreview)
{
	AllocationUpdateTask.Wait();
	Cache.UpdateCache(RHICmdList, &Scene, Renderer, bAllowUnbuiltPreview);
}

void FIndirectLightingSceneExtension::StartUpdateCachePrimitivesTask(FSceneRenderer& Renderer, bool bAllowUnbuiltPreview, FILCUpdatePrimTaskData& OutTaskData)
{
	AllocationUpdateTask.Wait();
	Cache.StartUpdateCachePrimitivesTask(&Scene, Renderer, bAllowUnbuiltPreview, OutTaskData);
}

void FIndirectLightingSceneExtension::FinalizeCacheUpdates(FRHICommandListBase& RHICmdList, FSceneRenderer& Renderer, FILCUpdatePrimTaskData& TaskData)
{
	Cache.FinalizeCacheUpdates(RHICmdList, &Scene, Renderer, TaskData);
}

TUniformBufferRef<FIndirectLightingCacheUniformParameters> FIndirectLightingSceneExtension::GetUniformBuffer(SceneData::FPrimitiveId ScenePrimitiveId) const
{
	if (UniformBuffers.Contains(ScenePrimitiveId))
	{
		return UniformBuffers[ScenePrimitiveId];
	}
	return TUniformBufferRef<FIndirectLightingCacheUniformParameters>();
}

const FIndirectLightingCacheAllocation* FIndirectLightingSceneExtension::GetAllocation(SceneData::FPrimitiveId ScenePrimitiveId) const
{
	AllocationUpdateTask.Wait();
	if (Allocations.IsValidId(ScenePrimitiveId))
	{
		return Allocations[ScenePrimitiveId];
	}
	return nullptr;
}

bool FIndirectLightingSceneExtension::NeedsBufferUpdate(SceneData::FPrimitiveId ScenePrimitiveId) const
{
	return BufferDirty.IsValidIndex(ScenePrimitiveId) && BufferDirty[ScenePrimitiveId];
}

void FIndirectLightingSceneExtension::MarkBufferDirty(SceneData::FPrimitiveId ScenePrimitiveId)
{
	BufferDirty.PadToId(ScenePrimitiveId);
	BufferDirty[ScenePrimitiveId] = true;
}

bool FIndirectLightingSceneExtension::HasPrecomputedLightVolumes(const FScene* Scene)
{
	const FIndirectLightingSceneExtension* Extension = Scene ? Scene->GetExtensionPtr<FIndirectLightingSceneExtension>() : nullptr;
	return Extension && Extension->HasPrecomputedLightVolumes();
}

void FIndirectLightingSceneExtension::AddPrecomputedLightVolume(const FPrecomputedLightVolume* Volume)
{
	PrecomputedLightVolumes.Add(Volume);
	Cache.SetLightingCacheDirty(&Scene, Volume);
}

void FIndirectLightingSceneExtension::RemovePrecomputedLightVolume(const FPrecomputedLightVolume* Volume)
{
	PrecomputedLightVolumes.Remove(Volume);
	Cache.SetLightingCacheDirty(&Scene, Volume);
}

void FIndirectLightingSceneExtension::ApplyWorldOffset(const FVector& InOffset)
{
	for (const FPrecomputedLightVolume* Volume : PrecomputedLightVolumes)
	{
		const_cast<FPrecomputedLightVolume*>(Volume)->ApplyWorldOffset(InOffset);
	}

	Cache.SetLightingCacheDirty(&Scene, nullptr);
}

void FIndirectLightingSceneExtension::SetAllocation(SceneData::FPrimitiveId ScenePrimitiveId, const FIndirectLightingCacheAllocation* Allocation)
{
	Allocations.GetWriteView()[ScenePrimitiveId] = Allocation;
}

void FIndirectLightingSceneExtension::UpdateBufferContents(FRHICommandListBase& RHICmdList, const FPrimitiveSceneInfo* PrimitiveSceneInfo)
{
	const SceneData::FPrimitiveId ScenePrimitiveId = PrimitiveSceneInfo->GetSceneDataId();
	if (!NeedsBufferUpdate(ScenePrimitiveId))
	{
		return;
	}

	QUICK_SCOPE_CYCLE_COUNTER(STAT_UpdateIndirectLightingCacheBuffer);

	const FPrimitiveSceneProxy* Proxy = PrimitiveSceneInfo->Proxy;
	const FIndirectLightingCacheAllocation* Allocation = GetAllocation(ScenePrimitiveId);
	FVolumetricLightmapSceneExtension& VolumetricLightmapExtension = Scene.GetExtension<FVolumetricLightmapSceneExtension>();

	if (Scene.GetFeatureLevel() < ERHIFeatureLevel::SM5
		&& VolumetricLightmapExtension.HasData()
		&& (Proxy->IsMovable() || Proxy->NeedsUnbuiltPreviewLighting() || Proxy->GetLightmapType() == ELightmapType::ForceVolumetric)
		&& Proxy->WillEverBeLit())
	{
		UpdateBufferContents(RHICmdList, PrimitiveSceneInfo, nullptr, nullptr, Proxy->GetBounds().Origin, Scene.GetFrameNumber(), &VolumetricLightmapExtension);
	}
	// The update is invalid if the lighting cache allocation was not in a functional state.
	else if (Allocation && Cache.IsInitialized() && Allocation->bHasEverUpdatedSingleSample)
	{
		UpdateBufferContents(RHICmdList, PrimitiveSceneInfo, &Cache, Allocation, FVector(0, 0, 0), 0, nullptr);
	}
	else
	{
		// Fallback to the global empty buffer parameters
		UpdateBufferContents(RHICmdList, PrimitiveSceneInfo, nullptr, nullptr, FVector(0.0f, 0.0f, 0.0f), 0, nullptr);
	}

	BufferDirty[ScenePrimitiveId] = false;
}

void FIndirectLightingSceneExtension::UpdatePrimitiveBuffers(FRHICommandListBase& RHICmdList, TConstArrayView<FViewInfo> Views)
{
	for (const FViewInfo& View : Views)
	{
		for (const FPrimitiveSceneInfo* PrimitiveSceneInfo : View.DirtyIndirectLightingCacheBufferPrimitives)
		{
			// A primitive listed by several views is updated once: the first update clears its dirty state.
			UpdateBufferContents(RHICmdList, PrimitiveSceneInfo);
		}
	}
}

void FIndirectLightingSceneExtension::UpdateBufferContents(
	FRHICommandListBase& RHICmdList,
	const FPrimitiveSceneInfo* PrimitiveSceneInfo,
	const FIndirectLightingCache* LightingCache,
	const FIndirectLightingCacheAllocation* LightingAllocation,
	FVector VolumetricLightmapLookupPosition,
	uint32 SceneFrameNumber,
	FVolumetricLightmapSceneExtension* VolumetricLightmapSceneData)
{
	FIndirectLightingCacheUniformParameters Parameters;

	GetIndirectLightingCacheParameters(
		Scene.GetFeatureLevel(),
		Parameters,
		LightingCache,
		LightingAllocation,
		VolumetricLightmapLookupPosition,
		SceneFrameNumber,
		VolumetricLightmapSceneData);

	// Updating the contents does not mutate array state, so a ref copy avoids a per-element write scope.
	TUniformBufferRef<FIndirectLightingCacheUniformParameters> UniformBuffer = GetUniformBuffer(PrimitiveSceneInfo->GetSceneDataId());
	if (UniformBuffer)
	{
		UniformBuffer.UpdateUniformBufferImmediate(RHICmdList, Parameters);
	}
}

void FIndirectLightingSceneExtension::AddAllocationUpdateTask(FRDGBuilder& GraphBuilder)
{
	if (!IsIndirectLightingCacheAllowed(Scene.GetFeatureLevel()))
	{
		return;
	}

	auto Params = Scene.PrimitiveData.MakeParameters()
		.Read(Scene.PrimitiveData.SceneInfos)
		.Read(Scene.PrimitiveData.PendingAddToScene)
		.Write(Allocations);

	AllocationUpdateTask = SceneData::AddSetupTask(GraphBuilder, Params, [this]
	{
		auto AllocationsRW = Allocations.GetWriteView();

		auto Filter = Scene.PrimitiveData.MakeFilter()
			.Dirty(Scene.PrimitiveData.PendingAddToScene);

		for (SceneData::FPrimitiveId ScenePrimitiveId : Scene.PrimitiveData.GetIdView(Filter))
		{
			FPrimitiveSceneInfo* PrimitiveSceneInfo = Scene.GetPrimitiveSceneInfo(ScenePrimitiveId);
			if (PrimitiveSceneInfo == nullptr)
			{
				continue;
			}

			const FPrimitiveSceneProxy* Proxy = PrimitiveSceneInfo->Proxy;

			// If we are attaching a primitive that should be statically lit but has unbuilt lighting,
			// Allocate space in the indirect lighting cache so that it can be used for previewing indirect lighting
			if (Proxy->HasStaticLighting() && Proxy->NeedsUnbuiltPreviewLighting())
			{
				FIndirectLightingCacheAllocation* PrimitiveAllocation = Cache.FindPrimitiveAllocation(PrimitiveSceneInfo->PrimitiveComponentId);
				if (!PrimitiveAllocation)
				{
					PrimitiveAllocation = Cache.AllocatePrimitive(PrimitiveSceneInfo, true);
				}
				PrimitiveAllocation->SetDirty();
				AllocationsRW[ScenePrimitiveId] = PrimitiveAllocation;
			}
		}
	});
}

void FIndirectLightingSceneExtensionUpdater::PreSceneUpdate(FRDGBuilder& GraphBuilder, const FScenePreUpdateChangeSet& ChangeSet)
{
	FScene& Scene = Extension->Scene;

	for (SceneData::FPrimitiveId ScenePrimitiveId : Scene.PrimitiveData.GetIdView(Scene.PrimitiveData.MakeFilter().OnlyDeleted()))
	{
		// Persistent IDs are recycled; the dirty state must not leak to the next occupant.
		if (Extension->BufferDirty.IsValidIndex(ScenePrimitiveId))
		{
			Extension->BufferDirty[ScenePrimitiveId] = false;
		}
	}
}

void FIndirectLightingSceneExtensionUpdater::PostSceneUpdate(FRDGBuilder& GraphBuilder, const FScenePostUpdateChangeSet& ChangeSet)
{
	FScene& Scene = Extension->Scene;

	// Pre-pad so marks from the allocation-update task and the per-frame cache update never reallocate the bit array under concurrent readers.
	if (Scene.GetMaxPersistentPrimitiveIndex() > 0)
	{
		Extension->BufferDirty.PadToId(SceneData::FPrimitiveId{ Scene.GetMaxPersistentPrimitiveIndex() - 1 });
	}

	// Create indirect lighting cache uniform buffers before mesh draw commands are (re)cached, as they get stored inside cached mesh commands.
	if (IsIndirectLightingCacheAllowed(Scene.GetFeatureLevel()))
	{
		auto UniformBuffersRW = Extension->UniformBuffers.GetWriteView();

		auto Filter = Scene.PrimitiveData.MakeFilter()
			.IncludeAdded()
			.Dirty(Scene.PrimitiveData.PendingAddStaticMeshes);

		for (SceneData::FPrimitiveId ScenePrimitiveId : Scene.PrimitiveData.GetIdView(Filter))
		{
			FPrimitiveSceneInfo* PrimitiveSceneInfo = Scene.GetPrimitiveSceneInfo(ScenePrimitiveId);
			if (PrimitiveSceneInfo == nullptr)
			{
				continue;
			}

			const FPrimitiveSceneProxy* Proxy = PrimitiveSceneInfo->Proxy;
			if (Proxy->WillEverBeLit()
				&& ((Proxy->HasStaticLighting() && Proxy->NeedsUnbuiltPreviewLighting()) || (Proxy->IsMovable() && Proxy->GetIndirectLightingCacheQuality() != ILCQ_Off) || Proxy->GetLightmapType() == ELightmapType::ForceVolumetric))
			{
				TUniformBufferRef<FIndirectLightingCacheUniformParameters>& UniformBuffer = UniformBuffersRW[ScenePrimitiveId];
				if (!UniformBuffer)
				{
					FIndirectLightingCacheUniformParameters Parameters;

					GetIndirectLightingCacheParameters(
						Scene.GetFeatureLevel(),
						Parameters,
						nullptr,
						nullptr,
						FVector(0.0f, 0.0f, 0.0f),
						0,
						nullptr);

					UniformBuffer = TUniformBufferRef<FIndirectLightingCacheUniformParameters>::CreateUniformBufferImmediate(Parameters, UniformBuffer_MultiFrame, EUniformBufferValidation::None);
				}
			}
		}
	}

	// Buffer contents track the allocation and primitive position: refresh whenever the primitive is (re)added to the scene.
	// Marked synchronously (not in the task) so view relevance sees the bits this frame, matching the old inline timing.
	{
		auto Filter = Scene.PrimitiveData.MakeFilter()
			.Dirty(Scene.PrimitiveData.PendingAddToScene);

		for (SceneData::FPrimitiveId ScenePrimitiveId : Scene.PrimitiveData.GetIdView(Filter))
		{
			// Dirty bits can name IDs freed later in the same update.
			if (Scene.GetPrimitiveSceneInfo(ScenePrimitiveId) != nullptr)
			{
				Extension->MarkBufferDirty(ScenePrimitiveId);
			}
		}
	}

	Extension->AddAllocationUpdateTask(GraphBuilder);
}
