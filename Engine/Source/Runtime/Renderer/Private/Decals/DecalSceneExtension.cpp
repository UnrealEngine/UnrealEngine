// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Decals/DecalSceneExtension.h"

#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Decals/DecalBatching.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "LogRenderer.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialRenderProxy.h"
#include "Math/UnrealMathUtility.h"
#include "PrimitiveSceneInfo.h"
#include "PrimitiveSceneProxy.h"
#include "RenderCore.h"
#include "RenderingThread.h"
#include "ScenePrivate.h"
#include "SceneProxies/DecalSceneProxy.h"
#include "SceneRendering.h"

static TAutoConsoleVariable<float> CVarDecalFadeScreenSizeMultiplier(
	TEXT("r.Decal.FadeScreenSizeMult"),
	1.0f,
	TEXT("Control the per decal fade screen size. Multiplies with the per-decal screen size fade threshold.")
	TEXT("  Smaller means decals fade less aggressively.")
	);

IMPLEMENT_SCENE_EXTENSION(FDecalSceneExtension);

static void GetDefaultDecalSceneParameters(FDecalSceneParameters& OutParameters, FRDGBuilder& GraphBuilder)
{
	OutParameters.FadeScreenSizeMultiplier = 1.0f;
}

IMPLEMENT_SCENE_UB_STRUCT(FDecalSceneParameters, DecalSettings, GetDefaultDecalSceneParameters);


namespace DecalSortKey
{
	// Bit layout, see DecalSceneExtension.h
	static constexpr int32 PriorityShift = 44;
	static constexpr int32 KindShift = 43;
	static constexpr int32 MeshVertexShaderShift = 27;
	static constexpr uint64 MeshVertexShaderMask = 0xFFFF;
	static constexpr uint64 MeshPixelShaderMask = 0x7FFFFFF;
	static constexpr int32 NoNormalShift = 42;
	static constexpr int32 BlendShift = 25;
	static constexpr uint64 BlendMask = 0x1FFFF;
	static constexpr int32 MaterialShift = 14;
	static constexpr uint64 MaterialMask = 0x7FF;
	static constexpr uint64 TieBreakMask = 0x3FFF;

	uint64 EncodePriority(const int32 InPriority)
	{
		const int64 Clamped = FMath::Clamp<int64>(InPriority, MinPriority, MaxPriority);
		return uint64(Clamped - int64(MinPriority));
	}

	uint64 MakeMeshDecalKey(const int32 InPriority, const uint32 InVertexShaderHash, const uint32 InPixelShaderHash)
	{
		return (EncodePriority(InPriority) << PriorityShift)
			| ((uint64(InVertexShaderHash) & MeshVertexShaderMask) << MeshVertexShaderShift)
			| (uint64(InPixelShaderHash) & MeshPixelShaderMask);
	}

	uint64 MakeProjectedDecalKey(const int32 InSortOrder, const FDecalBlendDesc InBlendDesc, const uint32 InMaterialHash, const uint32 InTieBreak)
	{
		// Former projected decal order inside one sort order: normal writers first, then by blend description (larger
		// Packed first), then by material. Packed is BlendMode (8 bits, values below 16), RenderStageMask (7 stages) and
		// 6 write flags, compacted to 17 bits in the same order.
		const uint64 Packed = uint64(InBlendDesc.Packed);
		const uint64 CompactBlend = (((Packed >> 16) & 0x3F) << 11) | (((Packed >> 8) & 0x7F) << 4) | (Packed & 0xF);
		const uint64 BlendBits = BlendMask - CompactBlend;

		return (EncodePriority(InSortOrder) << PriorityShift)
			| (uint64(1) << KindShift)
			| (uint64(InBlendDesc.bWriteNormal ? 0 : 1) << NoNormalShift)
			| (BlendBits << BlendShift)
			| ((uint64(InMaterialHash) & MaterialMask) << MaterialShift)
			| (uint64(InTieBreak) & TieBreakMask);
	}

	uint32 GetMaterialHash(const FMaterialRenderProxy& InMaterialRenderProxy)
	{
		return GetTypeHash(InMaterialRenderProxy.GetMaterialName());
	}
}


FDecalSceneExtension::FDecalSceneExtension(FScene& InScene)
	: ISceneExtension(InScene)
	, DecalPrimitives(InScene.PrimitiveData)
{
}

bool FDecalSceneExtension::ShouldCreateExtension(FScene& InScene)
{
	return true;
}

ISceneExtensionUpdater* FDecalSceneExtension::CreateUpdater()
{
	return new FUpdater(*this);
}

ISceneExtensionRenderer* FDecalSceneExtension::CreateRenderer(FSceneRendererBase& InSceneRenderer, const FEngineShowFlags& EngineShowFlags)
{
	return new FRenderer(InSceneRenderer);
}

FScenePrimitiveData::TFilteredIdView FDecalSceneExtension::GetDecalPrimitives() const
{
	return Scene.PrimitiveData.GetIdView(Scene.PrimitiveData.MakeFilter().All(DecalPrimitives));
}

bool FDecalSceneExtension::IsDecalPrimitive(SceneData::FPrimitiveId InPrimitiveId) const
{
	return DecalPrimitives.IsValidId(InPrimitiveId) && DecalPrimitives.Contains(InPrimitiveId);
}

const FDecalPrimitiveData& FDecalSceneExtension::GetDecalPrimitiveData(SceneData::FPrimitiveId InPrimitiveId) const
{
	check(IsDecalPrimitive(InPrimitiveId));
	return DecalPrimitives[InPrimitiveId];
}

uint64 FDecalSceneExtension::GetSortKey(const int32 InSortOrder, const FPrimitiveComponentId InPrimitiveComponentId, const FMaterialRenderProxy& InMaterialRenderProxy, const FDecalBlendDesc InBlendDesc)
{
	return DecalSortKey::MakeProjectedDecalKey(InSortOrder, InBlendDesc, DecalSortKey::GetMaterialHash(InMaterialRenderProxy), InPrimitiveComponentId.PrimIDValue);
}

void FDecalSceneExtension::RequestStaticMeshUpdatesWithOwners()
{
	FScenePrimitiveDataRenderer& PrimitiveData = Scene.PrimitiveData;
	if (NumDecals == 0 || !PrimitiveData.PrimitivesNeedingStaticMeshUpdate.AreAnyDirty())
	{
		return;
	}

	TArray<SceneData::FPrimitiveId, TInlineAllocator<16>> DecalPrimitiveIds;
	for (const SceneData::FPrimitiveId PrimitiveId : GetDecalPrimitives())
	{
		const FPrimitiveComponentId OwnerComponentId = DecalPrimitives[PrimitiveId].VisibilityOwnerComponentId;
		if (!OwnerComponentId.IsValid())
		{
			continue;
		}

		const SceneData::FPrimitiveId OwnerPrimitiveId = Scene.GetPersistentPrimitiveIndex(OwnerComponentId);
		if (OwnerPrimitiveId.IsValid() && PrimitiveData.PrimitivesNeedingStaticMeshUpdate.IsDirty(OwnerPrimitiveId))
		{
			DecalPrimitiveIds.Add(PrimitiveId);
		}
	}

	if (DecalPrimitiveIds.IsEmpty())
	{
		return;
	}

	FScenePrimitiveData::FDataArrayDirty::FWriteView NeedsStaticMeshUpdateRW = PrimitiveData.PrimitivesNeedingStaticMeshUpdate.GetWriteView();
	for (const SceneData::FPrimitiveId PrimitiveId : DecalPrimitiveIds)
	{
		NeedsStaticMeshUpdateRW.MarkDirty(PrimitiveId);
	}
}

void FDecalSceneExtension::FUpdater::PreSceneUpdate(FRDGBuilder& GraphBuilder, const FScenePreUpdateChangeSet& ChangeSet)
{
	FScenePrimitiveDataRenderer& PrimitiveData = SceneExtension.Scene.PrimitiveData;
	// Instance allocations are freed later in the scene update, so removed primitives still have theirs here.
	const auto InstanceDataAllocations = PrimitiveData.InstanceDataAllocations.GetReadView();

	// The flags of removed primitives reset when their ids are freed, after this callback.
	bool bAnyRemoved = false;
	for (const SceneData::FPrimitiveId PrimitiveId : PrimitiveData.GetIdView(PrimitiveData.MakeFilter().OnlyDeleted().All(SceneExtension.DecalPrimitives)))
	{
		DEC_DWORD_STAT_BY(STAT_SceneDecals, InstanceDataAllocations[PrimitiveId].NumInstanceSceneDataEntries);
		--SceneExtension.NumDecals;
		bAnyRemoved = true;
	}

	// Removing a decal changes the path traced image (formerly FScene::AddOrRemoveDecal_RenderThread).
	if (bAnyRemoved)
	{
		SceneExtension.Scene.InvalidatePathTracedOutput();
	}
}

void FDecalSceneExtension::FUpdater::PostSceneUpdate(FRDGBuilder& GraphBuilder, const FScenePostUpdateChangeSet& ChangeSet)
{
	FScenePrimitiveDataRenderer& PrimitiveData = SceneExtension.Scene.PrimitiveData;
	const auto Proxies = PrimitiveData.PrimitiveSceneProxies.GetReadView();
	const auto InstanceDataAllocations = PrimitiveData.InstanceDataAllocations.GetReadView();

	{
		auto DecalPrimitivesRW = SceneExtension.DecalPrimitives.GetWriteView();
		for (const SceneData::FPrimitiveId PrimitiveId : PrimitiveData.GetIdView(PrimitiveData.MakeFilter().IncludeAdded()))
		{
			const FPrimitiveSceneProxy* Proxy = Proxies[PrimitiveId];
			if (!Proxy->IsProjectedDecal())
			{
				continue;
			}

			const FDecalSceneProxy* DecalProxy = static_cast<const FDecalSceneProxy*>(Proxy);
			FDecalPrimitiveData& Data = DecalPrimitivesRW[PrimitiveId];
			Data.Material = DecalProxy->GetDecalMaterial();
			Data.VisibilityOwnerComponentId = DecalProxy->GetVisibilityOwnerComponentId();
			Data.SortOrder = DecalProxy->GetSortOrder();
			// The stat counts decals, an instance each (the instance count of a decal primitive is fixed).
			INC_DWORD_STAT_BY(STAT_SceneDecals, InstanceDataAllocations[PrimitiveId].NumInstanceSceneDataEntries);
			++SceneExtension.NumDecals;
		}
	}

	if (SceneExtension.NumDecals == 0)
	{
		return;
	}

	// Before the scene update locks the static mesh update requests of this update.
	SceneExtension.RequestStaticMeshUpdatesWithOwners();

	// Adds, moves and CPU instance updates (FDecalSceneProxy::UpdateInstances, through the add to scene pass) write the
	// transform and invalidate the path traced image. Custom primitive data and compute instance writes do not write it,
	// some owners send them every frame.
	const auto MovedDecalPrimitives = PrimitiveData.GetIdView(PrimitiveData.MakeFilter().Dirty(PrimitiveData.Transforms).All(SceneExtension.DecalPrimitives));
	if (MovedDecalPrimitives.begin() != MovedDecalPrimitives.end())
	{
		SceneExtension.Scene.InvalidatePathTracedOutput();
	}
}

void FDecalSceneExtension::FRenderer::PreVisibilityTasks(FRDGBuilder& GraphBuilder)
{
	// Hidden and show-only lists name components. 
	// A decal primitive drawn for another primitive component (Niagara emitters) follows that component.
	// It joins the lists its owner is in, under its own id, before the visibility setup turns the lists into primitive masks.
	FSceneRenderer& SceneRenderer = static_cast<FSceneRenderer&>(GetSceneRenderer());
	const FDecalSceneExtension& Extension = SceneRenderer.Scene->GetExtension<FDecalSceneExtension>();
	if (Extension.GetNumDecals() == 0)
	{
		return;
	}

	for (FViewInfo* View : SceneRenderer.AllViews)
	{
		const bool bHasHiddenPrimitives = View->HiddenPrimitives.Num() > 0;
		const bool bHasShowOnlyPrimitives = View->ShowOnlyPrimitives.IsSet();
		if (!bHasHiddenPrimitives && !bHasShowOnlyPrimitives)
		{
			continue;
		}

		for (const SceneData::FPrimitiveId PrimitiveId : Extension.GetDecalPrimitives())
		{
			const FPrimitiveComponentId OwnerComponentId = Extension.GetDecalPrimitiveData(PrimitiveId).VisibilityOwnerComponentId;
			if (!OwnerComponentId.IsValid())
			{
				continue;
			}

			const FPrimitiveComponentId DecalComponentId = SceneRenderer.Scene->GetPrimitiveSceneInfo(PrimitiveId)->PrimitiveComponentId;
			if (bHasHiddenPrimitives && View->HiddenPrimitives.Contains(OwnerComponentId))
			{
				View->HiddenPrimitives.Add(DecalComponentId);
			}
			if (bHasShowOnlyPrimitives && View->ShowOnlyPrimitives->Contains(OwnerComponentId))
			{
				View->ShowOnlyPrimitives->Add(DecalComponentId);
			}
		}
	}
}

void FDecalSceneExtension::FRenderer::UpdateSceneUniformBuffer(FRDGBuilder& GraphBuilder, FSceneUniformBuffer& SceneUniforms)
{
	FDecalSceneParameters Parameters;
	Parameters.FadeScreenSizeMultiplier = CVarDecalFadeScreenSizeMultiplier.GetValueOnRenderThread();
	SceneUniforms.Set(SceneUB::DecalSettings, Parameters);
}


#if !UE_BUILD_SHIPPING

namespace UE::DecalSceneExtension::Private
{
	/** Logs the decal primitives of the world's scene: counts, a histogram primitives x instances and the first 64 primitives. */
	static void DumpDecalPrimitives(UWorld* InWorld)
	{
		FScene* RenderScene = (InWorld && InWorld->Scene) ? InWorld->Scene->GetRenderScene() : nullptr;
		if (!RenderScene)
		{
			UE_LOGF(LogRenderer, Display, "r.Decal.Dump: no render scene");
			return;
		}
		// Owners of decal primitives without a UDecalComponent (FastGeo, Mass), game thread count.
		UE_LOGF(LogRenderer, Display, "r.Decal.Dump: %d live decal primitive owners", FDecalPrimitive::GetNumLive());
		ENQUEUE_RENDER_COMMAND(DumpDecalPrimitives)(
			[RenderScene](FRHICommandListBase&)
			{
				FDecalSceneExtension const* Extension = RenderScene->GetExtensionPtr<FDecalSceneExtension>();
				if (!Extension)
				{
					UE_LOGF(LogRenderer, Display, "r.Decal.Dump: no decal scene extension");
					return;
				}
				int32 NumInstances = 0;
				int32 NumMultiInstance = 0;
				int32 NumListed = 0;
				TMap<int32, int32> PrimitivesByInstanceCount;
				const auto Proxies = RenderScene->PrimitiveData.PrimitiveSceneProxies.GetReadView();
				const auto InstanceDataAllocations = RenderScene->PrimitiveData.InstanceDataAllocations.GetReadView();
				for (const SceneData::FPrimitiveId PrimitiveId : Extension->GetDecalPrimitives())
				{
					const FDecalPrimitiveData& Data = Extension->GetDecalPrimitiveData(PrimitiveId);
					const FPrimitiveSceneProxy* Proxy = Proxies[PrimitiveId];
					const int32 Count = InstanceDataAllocations[PrimitiveId].NumInstanceSceneDataEntries;
					NumInstances += Count;
					NumMultiInstance += Count > 1 ? 1 : 0;
					++PrimitivesByInstanceCount.FindOrAdd(Count);
					if (NumListed++ < 64)
					{
						UE_LOGF(LogRenderer, Display, "r.Decal.Dump:   primitive %d owner %ls, %d instances, sort order %d, material %ls", PrimitiveId.Index,
							*Proxy->GetOwnerName().ToString(), Count, Data.SortOrder, Data.Material ? *Data.Material->GetName() : TEXT("none"));
					}
				}
				PrimitivesByInstanceCount.KeySort(TLess<int32>());
				FString Histogram;
				for (const TPair<int32, int32>& Pair : PrimitivesByInstanceCount)
				{
					Histogram += FString::Printf(TEXT("%s%dx%d"), Histogram.IsEmpty() ? TEXT("") : TEXT(", "), Pair.Value, Pair.Key);
				}
				UE_LOGF(LogRenderer, Display, "r.Decal.Dump: %d decal primitives, %d decal instances, %d multi-instance primitives, primitives x instances: %ls",
					Extension->GetNumDecals(), NumInstances, NumMultiInstance, *Histogram);
			});
	}

	static FAutoConsoleCommandWithWorld GDumpDecalPrimitivesCommand(
		TEXT("r.Decal.Dump"),
		TEXT("Logs the decal primitives of the world's scene: counts (decal instances, multi-instance primitives), a histogram primitives x instances and the first 64 primitives (owner, instance count, sort order, material)."),
		FConsoleCommandWithWorldDelegate::CreateStatic(&DumpDecalPrimitives));
}
#endif // !UE_BUILD_SHIPPING
