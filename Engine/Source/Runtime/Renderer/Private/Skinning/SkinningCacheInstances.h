// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "RendererPrivateUtils.h"
#include "RHIGPUReadback.h"
#include "Skinning/SkinningCacheAlgorithms.h"
#include "Skinning/SkinningCacheTypes.h"
#include "SpanAllocator.h"

class FInstanceSceneDataBuffers;
class FRDGBuilder;

namespace UE::SkinningCache
{
	/** A primitive's instances in FSkinningCacheInstances, and their LOD selection rules. */
	struct FInstanceRange
	{
		uint32 FirstInstance = 0;
		uint32 NumInstances = 0;
		uint32 LayoutGeneration = 0;
		TArray<float, TInlineAllocator<8>> LODScreenSizes;
		TArray<float, TInlineAllocator<8>> LODHysteresis;
	};
}

namespace UE::SkinningInstanceLOD
{
	bool IsValidationEnabled();
}

/**
 * Per-instance state of the primitives the skinning cache serves: each instance's LOD, visibility and ray tracing priority (CPU), and the
 * state word and state index of each GPU scene instance (interleaved), which instance culling and the cache vertex shaders read (GPU). The cache owns
 * the primitive records, each with its FInstanceRange.
 *
 * Ranges: the cache's registration sets a range's LOD rules, resizes it and frees it.
 * Frame:  [render thread] ApplyVisibilityFeedback -> [selection task] SelectLODs -> [plan] PublishStates / UnpublishStates
 *         -> [first scene update] Upload -> [every render] instance culling reads GetStateBuffers and marks GetVisibilityFeedbackBuffer
 *         -> [end of render] CaptureVisibilityFeedback, applied by a later frame.
 */
class FSkinningCacheInstances
{
public:
	using FInstanceRange = UE::SkinningCache::FInstanceRange;
	using FViewSnapshot = UE::SkinningCache::Views::FViewSnapshot;
	using FGetInstanceData = TFunctionRef<const FInstanceSceneDataBuffers*(int32 PrimitiveIndex)>;

	struct FInstance
	{
		double LastVisibleSeconds = 0.0;
		float ScreenRadiusSquared = 0.0f;
		float RayTracingRadiusSquared = 0.0f;
		uint32 Slot = 0;
		uint8 LODIndex = 0;
		bool bIsVisible = true;
	};

	struct FSelection
	{
		const FInstanceRange* Range = nullptr;
		int32 PrimitiveIndex = INDEX_NONE;
		UE::SkinningCache::FLODRange SelectableLODs;
		UE::SkinningCache::FLODRange UsedLODs{ .Min = MAX_int8, .Max = 0 };
	};

	struct FStateBuffers
	{
		FRDGBufferSRVRef InstanceStates = nullptr;
		uint32 NumInstanceStates = 0;
	};

	/** A primitive's instances in GPU scene. */
	struct FSceneInstances
	{
		uint32 FirstInstanceId = 0;
		uint32 NumInstances = 0;
	};

	using FGetSceneInstances = TFunctionRef<FSceneInstances(int32 PrimitiveIndex)>;

	FSkinningCacheInstances();

	// Ranges (the cache's registration)

	static void InitLODRules(FInstanceRange& Range, const FSkeletalMeshObject& MeshObject);

	void ResizeRange(FInstanceRange& Range, uint32 NumInstances, uint8 InitialLOD);

	void FreeRange(FInstanceRange& Range);

	void SetRangeLOD(const FInstanceRange& Range, uint8 LODIndex, float ScreenRadiusSquared);

	// 1. Render thread, before the selection task

	void ApplyVisibilityFeedback(TConstArrayView<const FInstanceRange*> Ranges);

	// 2. Selection task

	void SelectLODs(TConstArrayView<FViewSnapshot> Views, int32 LODBias, TArrayView<FSelection> Selections, FGetInstanceData GetInstanceData);

	TConstArrayView<FInstance> GetInstances(const FInstanceRange& Range) const
	{
		return MakeArrayView(Instances).Slice(int32(Range.FirstInstance), int32(Range.NumInstances));
	}

	bool HasViews() const
	{
		return !ViewSnapshots.IsEmpty();
	}

	// 3. Plan

	TArrayView<uint32> PublishStates(int32 PrimitiveIndex, const FInstanceRange& Range, const FSceneInstances& SceneInstances);

	void UnpublishStates(int32 PrimitiveIndex);

	static uint32 PackState(int32 LODIndex);

	int32 GetMaxNumStates() const
	{
		return StateAllocator.GetMaxSize();
	}

	// 4. The frame's first scene update

	struct FStateCapacities
	{
		uint32 NumSceneInstances = 0;
		int32 NumStates = 0;
	};

	UE::Tasks::FTask Upload(FRDGBuilder& GraphBuilder, const FStateCapacities& Capacities, const UE::Tasks::FTask& FillTask);

	// 5. Every scene update with views

	/** Grows the instance states to cover NumSceneInstances GPU scene instance ids. */
	void ReserveInstanceStates(FRDGBuilder& GraphBuilder, uint32 NumSceneInstances);

	// 6. Every render

	FStateBuffers GetStateBuffers(FRDGBuilder& GraphBuilder) const;

	const TRefCountPtr<FRDGPooledBuffer>& GetVisibilityFeedbackBuffer() const
	{
		return VisibilityFeedbackBuffer;
	}

	void CaptureVisibilityFeedback(FRDGBuilder& GraphBuilder);

#if !UE_BUILD_SHIPPING
	TConstArrayView<uint32> GetUploadedStateWords() const
	{
		return MakeArrayView(UploadedStateWords).Left(NumUploadedStates);
	}

	/** The GPU scene instance id of each uploaded state; NoInstanceId when no instance mirrors the state. */
	TConstArrayView<uint32> GetUploadedStateInstanceIds() const
	{
		return MakeArrayView(StateInstanceIds).Left(NumUploadedStates);
	}

	/** The GPU scene instance id the latest published states assign to a primitive's instance; NoInstanceId when the instance has no published state. */
	uint32 FindPublishedInstanceId(int32 PrimitiveIndex, uint32 InstanceIndex) const;

	TRefCountPtr<FRDGPooledBuffer> GetInstanceStateBuffer() const
	{
		return InstanceStateBuffer.GetPooledBuffer();
	}
#endif

	static constexpr uint32 NoInstanceId = MAX_uint32;

private:
	/** A primitive's first state and the GPU scene instance ids that hold its states (as many as both have). */
	struct FPublishedRange
	{
		uint32 FirstState = 0;
		uint32 FirstInstanceId = 0;
		uint32 NumInstanceIds = 0;

		bool operator==(const FPublishedRange& Other) const
		{
			return FirstState == Other.FirstState
				&& FirstInstanceId == Other.FirstInstanceId
				&& NumInstanceIds == Other.NumInstanceIds;
		}
	};

	void SetStateRange(int32 PrimitiveIndex, const FPublishedRange& Range);

	struct FVisibilityFeedbackReadback
	{
		FRHIGPUBufferReadback Readback{ TEXT("Skinning.InstanceSeenReadback") };
		double Seconds = 0.0;
		uint32 LayoutGeneration = 0;
		uint32 NumWords = 0;
	};

	FSpanAllocator StateAllocator;
	TArray<FInstance> Instances;
	TArray<uint32> StateWords;
	TArray<uint32> UploadedStateWords;
	TBitArray<> StatesToUpload;
	TArray<FPublishedRange> StateRanges;
	TArray<FPublishedRange> UploadedStateRanges;
	TArray<uint32> StateInstanceIds;
	TBitArray<> OwnedInstanceIds;
	uint32 LayoutGeneration = 0;
	uint32 UploadedLayoutGeneration = 0;

	TArray<UE::SkinningCache::Views::FViewSnapshot> ViewSnapshots;
	double SceneUpdateSeconds = 0.0;

	TPersistentByteAddressBuffer<uint32> InstanceStateBuffer;
	uint32 InstanceStateCapacity = 0;
	int32 NumUploadedStates = 0;

	static constexpr int32 MaxVisibilityFeedbackReadbacks = 8;
	TRefCountPtr<FRDGPooledBuffer> VisibilityFeedbackBuffer;
	TArray<TUniquePtr<FVisibilityFeedbackReadback>> VisibilityFeedbackReadbacks;
	bool bHasVisibilityFeedbackReaders = true;
};
