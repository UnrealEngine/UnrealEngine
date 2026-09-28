// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Containers/BitArray.h"
#include "SceneRenderingAllocator.h"
#include "SpanAllocator.h"
#include "Containers/Map.h"
#include "SceneExtensions.h"
#include "RendererPrivateUtils.h"
#include "Matrix3x4.h"
#include "Delegates/DelegateCombinations.h"
#include "Delegates/Delegate.h"
#include "GameTime.h"
#include "SkinningSceneExtensionInterface.h"

// Selects the suballocator backing the skinning GPU buffers (bone map/hierarchy, transforms, retargeting, etc.).
// Set to 0 uses FSpanAllocator
// Set to 1 uses TLSF adapter (same element-offset interface, grows on demand). Shared by the skinning scene extension and the anim-sequence / anim-bank transform providers.
#ifndef SKINNING_USE_TLSF_ALLOCATOR
#define SKINNING_USE_TLSF_ALLOCATOR 0
#endif

#if SKINNING_USE_TLSF_ALLOCATOR
#include "GpuTlsfSpanAllocatorAdapter.h"
using FSkinningSpanAllocator = FGpuTlsfSpanAllocatorAdapter;
#else
using FSkinningSpanAllocator = FSpanAllocator;
#endif

struct FSkeletonBatch
{
	FSkinningAssetBatchKey BatchKey;
	uint32 MaxBoneTransforms = 0u;
	uint32 UniqueAnimationCount = 0u;
	uint32 BatchIndex = (uint32)INDEX_NONE;
};

enum class EDirtyBoneTransforms : uint8
{
	None     = 0,
	Current  = 1 << 0,
	Previous = 1 << 1,
	All      = Current | Previous
};
ENUM_CLASS_FLAGS(EDirtyBoneTransforms);

enum class ESkinningProviderPhase : uint8
{
	// Runs early, during FScene::Update (FUpdater::PostGPUSceneUpdate). Default for all providers.
	SceneUpdate,

	// Runs later, in the renderer (FRenderer::UpdateSceneUniformBuffer), after visibility is known.
	// For providers that depend on per-view visibility/culling state.
	Renderer
};

enum class ESkinningActiveSlotsMode : uint8
{
	// Every slot is active. Default.
	AllSlots,

	// The provider marks the slots it writes with FProviderContext::SetActiveSlot every frame it runs; unmarked slots are
	// inactive. Only for primitive providers in the SceneUpdate phase.
	Reported
};

class FSkinningSceneExtensionProxy;
class FRDGScatterUploadBuilder;

/** Active slot bits of one provided transform allocation for one frame, one per slot (animation index). */
using FSkinningActiveSlotBits = TBitArray<SceneRenderingBitArrayAllocator>;

class FSkinningTransformProvider : public ISceneExtension
{
	DECLARE_SCENE_EXTENSION(RENDERER_API, FSkinningTransformProvider);

public:
	typedef FGuid FProviderId;

	struct FProviderRange
	{
		FProviderId Id;
		uint32 Count;
		uint32 Offset;
	};

	struct FProviderIndirection
	{
		FProviderIndirection(uint32 InIndex, uint32 InCurrentTransformOffset, uint32 InPreviousTransformOffset, uint32 InBoneMapOffset, EDirtyBoneTransforms InDirtyBoneTransforms)
			: Index(InIndex)
			, CurrentTransformOffset(InCurrentTransformOffset)
			, PreviousTransformOffset(InPreviousTransformOffset)
			, BoneMapOffset(InBoneMapOffset)
			, DirtyBoneTransforms(InDirtyBoneTransforms)
		{}

		uint32 Index = 0;
		uint32 CurrentTransformOffset = 0;
		uint32 PreviousTransformOffset = 0;
		uint32 BoneMapOffset = 0;
		EDirtyBoneTransforms DirtyBoneTransforms = EDirtyBoneTransforms::None;
	};

	struct FProviderContext
	{
		FProviderContext(
			const TConstArrayView<FPrimitiveSceneInfo*> InPrimitives,
			const TConstArrayView<FSkinningSceneExtensionProxy*> InProxies,
			const TConstArrayView<FProviderIndirection> InIndirections,
			const TConstArrayView<FSkeletonBatch> InSkeletonBatches,
			const FGameTime& InCurrentTime,
			FRDGBuilder& InGraphBuilder,
			FRDGScatterUploadBuilder& InScatterUploadBuilder,
			FRDGBufferRef InTransformBuffer,
			FRDGBufferSRVRef InBoneMapBufferSRV,
			FRDGBufferSRVRef InBatchAnimSlotUsageSRV = nullptr,
			TConstArrayView<FSkinningActiveSlotBits*> InActiveSlots = {}
		)
		: Primitives(InPrimitives)
		, Proxies(InProxies)
		, Indirections(InIndirections)
		, SkeletonBatches(InSkeletonBatches)
		, ActiveSlots(InActiveSlots)
		, CurrentTime(InCurrentTime)
		, GraphBuilder(InGraphBuilder)
		, ScatterUploadBuilder(InScatterUploadBuilder)
		, TransformBuffer(InTransformBuffer)
		, BoneMapBufferSRV(InBoneMapBufferSRV)
		, BatchAnimSlotUsageSRV(InBatchAnimSlotUsageSRV)
		{
		}

		/**
		 * Marks a slot (animation index) of the primitive's transform allocation as active this frame. Ignored unless the provider
		 * uses ESkinningActiveSlotsMode::Reported and the bits are collected, or when the slot is out of range. Only valid during the
		 * provider's callback.
		 */
		void SetActiveSlot(uint32 Index, uint32 Slot) const
		{
			if (ActiveSlots.IsValidIndex(Index) && ActiveSlots[Index] && ActiveSlots[Index]->IsValidIndex(int32(Slot)))
			{
				(*ActiveSlots[Index])[Slot] = true;
			}
		}

		TConstArrayView<FPrimitiveSceneInfo*> Primitives;
		TConstArrayView<FSkinningSceneExtensionProxy*> Proxies;
		TConstArrayView<FProviderIndirection> Indirections;
		TConstArrayView<FSkeletonBatch> SkeletonBatches;
		TConstArrayView<FSkinningActiveSlotBits*> ActiveSlots;

		const FGameTime& CurrentTime;
		FRDGBuilder& GraphBuilder;
		FRDGScatterUploadBuilder& ScatterUploadBuilder;
		FRDGBufferRef TransformBuffer;
		FRDGBufferSRVRef BoneMapBufferSRV;
		FRDGBufferSRVRef BatchAnimSlotUsageSRV;
	};

	DECLARE_DELEGATE_OneParam(FOnProvideTransforms, FProviderContext&);

public:
	using ISceneExtension::ISceneExtension;

	static bool ShouldCreateExtension(FScene& InScene);

	RENDERER_API void RegisterProvider(const FProviderId& Id, const FOnProvideTransforms& Delegate, bool bUsesSkeletonBatches, ESkinningProviderPhase Phase = ESkinningProviderPhase::SceneUpdate, ESkinningActiveSlotsMode ActiveSlotsMode = ESkinningActiveSlotsMode::AllSlots);
	RENDERER_API void UnregisterProvider(const FProviderId& Id);

	void Broadcast(const TConstArrayView<FProviderRange> Ranges, FProviderContext& Context);

	inline bool HasProviders() const
	{
		return !Providers.IsEmpty();
	}

	inline TArray<FProviderId> GetProviderIds() const
	{
		TArray<FProviderId> Ids;
		Ids.Reserve(Providers.Num());
		for (const FTransformProvider& Provider : Providers)
		{
			Ids.Add(Provider.Id);
		}
		return Ids;
	}

	inline TArray<FProviderId> GetPrimitiveProviderIds(ESkinningProviderPhase Phase) const
	{
		TArray<FProviderId> Ids;
		Ids.Reserve(Providers.Num());
		for (const FTransformProvider& Provider : Providers)
		{
			if (!Provider.bUsesSkeletonBatches && Provider.Phase == Phase)
			{
				Ids.Add(Provider.Id);
			}
		}
		return Ids;
	}

	inline TArray<FProviderId> GetSkeletonProviderIds(ESkinningProviderPhase Phase) const
	{
		TArray<FProviderId> Ids;
		Ids.Reserve(Providers.Num());
		for (const FTransformProvider& Provider : Providers)
		{
			if (Provider.bUsesSkeletonBatches && Provider.Phase == Phase)
			{
				Ids.Add(Provider.Id);
			}
		}
		return Ids;
	}

	/** Changes whenever a provider registers or unregisters. */
	uint32 GetRegistrationSerial() const
	{
		return RegistrationSerial;
	}

	/** AllSlots for unknown providers. */
	inline ESkinningActiveSlotsMode GetActiveSlotsMode(const FProviderId& Id) const
	{
		for (const FTransformProvider& Provider : Providers)
		{
			if (Provider.Id == Id)
			{
				return Provider.bReportsActiveSlots ? ESkinningActiveSlotsMode::Reported : ESkinningActiveSlotsMode::AllSlots;
			}
		}
		return ESkinningActiveSlotsMode::AllSlots;
	}

	inline bool ShouldRunInPhase(const FProviderId& Id, ESkinningProviderPhase Phase) const
	{
		for (const FTransformProvider& Provider : Providers)
		{
			if (Provider.Id == Id)
			{
				return Provider.Phase == Phase;
			}
		}
		return false;
	}

	inline bool HasProviders(ESkinningProviderPhase Phase) const
	{
		for (const FTransformProvider& Provider : Providers)
		{
			if (Provider.Phase == Phase)
			{
				return true;
			}
		}
		return false;
	}

private:
	struct FTransformProvider
	{
		FProviderId Id;
		FOnProvideTransforms Delegate;
		uint8 bUsesSkeletonBatches : 1 = false;
		uint8 bReportsActiveSlots : 1 = false;
		ESkinningProviderPhase Phase = ESkinningProviderPhase::SceneUpdate;
	};

	TArray<FTransformProvider> Providers;
	uint32 RegistrationSerial = 0;
};

RENDERER_API const FSkinningTransformProvider::FProviderId& GetRefPoseProviderId();
RENDERER_API const FSkinningTransformProvider::FProviderId& GetMeshObjectProviderId();

RENDERER_API FRDGBufferDesc GetCompressedBoneTransformBufferDesc(int32 NumTransforms);
RENDERER_API FRDGBufferRef GetDefaultCompressedBoneTransformBuffer(FRDGBuilder& GraphBuilder);
RENDERER_API FRDGBufferSRVRef GetCompressedBoneTransformSRV(FRDGBuilder& GraphBuilder, FRDGBuffer* Buffer);
RENDERER_API FRDGBufferUAVRef GetCompressedBoneTransformUAV(FRDGBuilder& GraphBuilder, FRDGBuffer* Buffer);