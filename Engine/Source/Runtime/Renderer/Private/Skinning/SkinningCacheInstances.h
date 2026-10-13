// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "RendererPrivateUtils.h"
#include "RHIGPUReadback.h"
#include "Skinning/SkinningCacheTypes.h"
#include "SpanAllocator.h"

class FInstanceSceneDataBuffers;
class FRDGBuilder;

namespace UE::SkinningInstanceLOD
{
	/** r.Skinning.InstanceLOD: instances select their own LOD (the skinning cache's raster entries need it). */
	bool IsEnabled();

	/** r.Skinning.InstanceLOD.Validate: the instance states are read back and compared with the CPU states. */
	bool IsValidationEnabled();
}

/**
 * Per-instance state of the primitives the skinning cache serves: each instance's LOD, visibility and ray tracing priority (CPU), and the
 * state words instance culling and the cache vertex shaders read (GPU). The cache owns the primitive records, each with its FInstanceRange.
 *
 * Ranges: the cache's registration sets a range's LOD rules, resizes it and frees it.
 * Frame:  [render thread] ApplyVisibilityFeedback -> [selection task] SelectLODs -> [plan] PublishStates / UnpublishStates
 *         -> [first renderer] Upload -> [every render] instance culling reads GetStateBuffers and marks GetVisibilityFeedbackBuffer
 *         -> [end of render] CaptureVisibilityFeedback, applied by a later frame.
 */
class FSkinningCacheInstances
{
public:
	using FInstanceRange = UE::SkinningCache::Private::FInstanceRange;
	using FViewSnapshot = UE::SkinningCache::Views::FViewSnapshot;
	using FGetInstanceData = TFunctionRef<const FInstanceSceneDataBuffers*(int32 PrimitiveIndex)>;

	struct FInstance
	{
		double LastVisibleSeconds = 0.0;

		/** Scaled screen radius squared, largest over the views. */
		float ScreenSize = 0.0f;
		float RayTracingRadiusSquared = 0.0f;
		uint32 Slot = 0;

		uint8 LODIndex = 0;
		/** Drawn by a view within the visibility hold. */
		bool bIsVisible = true;
	};

	/** A primitive whose instances select LODs this frame. */
	struct FSelection
	{
		const FInstanceRange* Range = nullptr;
		int32 PrimitiveIndex = INDEX_NONE;
		UE::SkinningCache::FLODRange SelectableLODs;
		/** Output (Min > Max without instances). */
		UE::SkinningCache::FLODRange UsedLODs{ .Min = MAX_int8, .Max = 0 };
	};

	struct FStateBuffers
	{
		FRDGBufferSRVRef StateData = nullptr;
		uint32 NumStateRanges = 0;
		uint32 FirstStateWord = 0;
	};

	FSkinningCacheInstances();

	// Ranges (the cache's registration)

	/** The primitive's LOD screen sizes and hysteresis, from its mesh object. */
	static void InitLODRules(FInstanceRange& Range, const FSkeletalMeshObject& MeshObject);

	/** New instances start at InitialLOD, visible; kept instances keep their history. */
	void ResizeRange(FInstanceRange& Range, uint32 NumInstances, uint8 InitialLOD);

	void FreeRange(FInstanceRange& Range);

	// 1. Render thread, before the selection task

	/** Applies the visibility feedback readbacks that are ready to the ranges unchanged since their capture. */
	void ApplyVisibilityFeedback(TConstArrayView<const FInstanceRange*> Ranges);

	// 2. Selection task

	/** Selects every instance's LOD, visibility and priorities for Views (empty: the last views), and each selection's used LODs. */
	void SelectLODs(TConstArrayView<FViewSnapshot> Views, TArrayView<FSelection> Selections, FGetInstanceData GetInstanceData);

	TConstArrayView<FInstance> GetInstances(const FInstanceRange& Range) const
	{
		return MakeArrayView(Instances).Slice(int32(Range.FirstInstance), int32(Range.NumInstances));
	}

	bool HasViews() const
	{
		return !ViewSnapshots.IsEmpty();
	}

	// 3. Plan

	/** Points the primitive's state offset at its range and returns the range's state words to write (PackState and entry bits). */
	TArrayView<uint32> PublishStates(int32 PrimitiveIndex, const FInstanceRange& Range);

	/** The primitive has no per-instance states: instance culling selects its LOD as for any primitive. */
	void UnpublishStates(int32 PrimitiveIndex);

	static uint32 PackState(int32 LODIndex);

	// 4. The frame's first renderer

	/** Uploads the changed state offsets and words, and sizes the visibility feedback bits. */
	void Upload(FRDGBuilder& GraphBuilder);

	// 5. Every render

	FStateBuffers GetStateBuffers(FRDGBuilder& GraphBuilder) const;

	/** One bit per instance state, set by instance culling for instances in a view (after LOD filtering, before occlusion culling). */
	const TRefCountPtr<FRDGPooledBuffer>& GetVisibilityFeedbackBuffer() const
	{
		return VisibilityFeedbackBuffer;
	}

	void CaptureVisibilityFeedback(FRDGBuilder& GraphBuilder);

#if !UE_BUILD_SHIPPING
	// Validation: the uploaded words and the buffer holding them.

	TConstArrayView<uint32> GetUploadedStateWords() const
	{
		return MakeArrayView(UploadedStateWords).Left(NumUploadedStates);
	}

	TRefCountPtr<FRDGPooledBuffer> GetStateDataBuffer() const
	{
		return StateDataBuffer.GetPooledBuffer();
	}

	uint32 GetUploadedFirstStateWord() const
	{
		return 2u * UploadedRangeCapacity;
	}
#endif

private:
	void SetStateRange(int32 PrimitiveIndex, uint32 FirstState, uint32 NumStates);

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
	TArray<FUintVector2> StateRanges;
	TArray<FUintVector2> UploadedStateRanges;
	uint32 LayoutGeneration = 0;
	uint32 UploadedLayoutGeneration = 0;

	TArray<UE::SkinningCache::Views::FViewSnapshot> ViewSnapshots;
	double SceneUpdateSeconds = 0.0;

	TPersistentByteAddressBuffer<uint32> StateDataBuffer;
	uint32 UploadedRangeCapacity = 0;
	uint32 NumUploadedStateRanges = 0;
	int32 NumUploadedStates = 0;

	static constexpr int32 MaxVisibilityFeedbackReadbacks = 8;
	TRefCountPtr<FRDGPooledBuffer> VisibilityFeedbackBuffer;
	TArray<TUniquePtr<FVisibilityFeedbackReadback>> VisibilityFeedbackReadbacks;
};
