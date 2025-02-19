// Copyright Epic Games, Inc. All Rights Reserved.
// Copyright (C) Microsoft. All rights reserved.

/*=============================================================================
	GPUSkinCache.h: Performs skinning on a compute shader into a buffer to avoid vertex buffer skinning.
=============================================================================*/

// Requirements
// * Compute shader support (with Atomics)
// * Project settings needs to be enabled (r.SkinCache.CompileShaders)
// * feature need to be enabled (r.SkinCache.Mode)

// Features
// * Skeletal mesh, 4 / 8 weights per vertex, 16/32 index buffer
// * Supports Morph target animation (morph target blending is not done by this code)
// * Saves vertex shader computations when we render an object multiple times (EarlyZ, velocity, shadow, BasePass, CustomDepth, Shadow masking)
// * Fixes velocity rendering (needed for MotionBlur and TemporalAA) for WorldPosOffset animation and morph target animation
// * RecomputeTangents results in improved tangent space for WorldPosOffset animation and morph target animation
// * fixed amount of memory per Scene (r.SkinCache.SceneMemoryLimitInMB)
// * Velocity Rendering for MotionBlur and TemporalAA (test Velocity in BasePass)
// * r.SkinCache.Mode and r.SkinCache.RecomputeTangents can be toggled at runtime

// TODO:
// * Test: Tessellation
// * Quality/Optimization: increase TANGENT_RANGE for better quality or accumulate two components in one 32bit value
// * Bug: UpdateMorphVertexBuffer needs to handle SkinCacheObjects that have been rejected by the SkinCache (e.g. because it was running out of memory)
// * Refactor: Unify the 3 compute shaders to use the same C++ setup code for the variables
// * Optimization: Dispatch calls can be merged for better performance, stalls between Dispatch calls can be avoided (DX11 back door, DX12, console API)
// * Feature: Cloth is not supported yet (Morph targets is a similar code)
// * Feature: Support Static Meshes ?

#pragma once

#include "CoreMinimal.h"
#include "Stats/Stats.h"
#include "HAL/IConsoleManager.h"
#include "RHI.h"
#include "RHIUtilities.h"
#include "RenderGraphDefinitions.h"
#include "RenderResource.h"
#include "ShaderParameters.h"
#include "UniformBuffer.h"
#include "GPUSkinPublicDefs.h"
#include "VertexFactory.h"
#include "CanvasTypes.h"
#include "CachedGeometry.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "Engine/SkinnedAssetCommon.h"

enum class EGPUSkinCacheDispatchFlags : uint8;
enum class EGPUSkinCacheBufferBits : uint8;

class FGPUSkinPassthroughVertexFactory;
class FGPUBaseSkinVertexFactory;
class FMorphVertexBuffer;
class FSkeletalMeshObject;
class FSkeletalMeshLODRenderData;
class FSkeletalMeshObjectGPUSkin;
class FSkeletalMeshVertexClothBuffer;
class FVertexOffsetBuffers;
struct FClothSimulData;
struct FSkelMeshRenderSection;
struct FVertexBufferAndSRV;
struct FRayTracingGeometrySegment;

extern bool ShouldWeCompileGPUSkinVFShaders(EShaderPlatform Platform, ERHIFeatureLevel::Type FeatureLevel);

extern ENGINE_API bool GPUSkinCacheNeedsDuplicatedVertices();

extern ENGINE_API ESkinCacheDefaultBehavior GetSkinCacheDefaultBehavior();

// Is it actually enabled?
extern ENGINE_API int32 GEnableGPUSkinCache;
extern int32 GSkinCacheRecomputeTangents;

class FGPUSkinCacheEntry;

struct FClothSimulEntry
{
	FVector3f Position;
	FVector3f Normal;

	/**
	 * Serializer
	 *
	 * @param Ar - archive to serialize with
	 * @param V - vertex to serialize
	 * @return archive that was used
	 */
	friend FArchive& operator<<(FArchive& Ar, FClothSimulEntry& V)
	{
		Ar << V.Position
		   << V.Normal;
		return Ar;
	}
};

enum class EGPUSkinCacheEntryMode
{
	Raster,
	RayTracing
};

class FGPUSkinCache
{
public:
	struct FRWBufferTracker;

	enum ESkinCacheInitSettings
	{
		// max 256 bones as we use a byte to index
		MaxUniformBufferBones = 256,
		// Controls the output format on GpuSkinCacheComputeShader.usf
		RWTangentXOffsetInFloats = 0,	// Packed U8x4N
		RWTangentZOffsetInFloats = 1,	// Packed U8x4N

		// 3 ints for normal, 3 ints for tangent, 1 for orientation = 7, rounded up to 8 as it should result in faster math and caching
		IntermediateAccumBufferNumInts = 8,
	};

	struct FDispatchEntry
	{
		FGPUSkinCacheEntry* SkinCacheEntry = nullptr;
		uint32 Section = 0;
	};

	struct FSortedDispatchEntry
	{
		int32 ShaderIndex;
		int32 BatchIndex;
	};

	FGPUSkinCache() = delete;
	ENGINE_API FGPUSkinCache(ERHIFeatureLevel::Type InFeatureLevel, bool bInRequiresMemoryLimit, UWorld* InWorld);
	ENGINE_API ~FGPUSkinCache();

	static void UpdateSkinWeightBuffer(FGPUSkinCacheEntry* Entry);
	static void SetEntryGPUSkin(FGPUSkinCacheEntry* Entry, FSkeletalMeshObject* Skin);

	bool ProcessEntry(
		EGPUSkinCacheEntryMode Mode,
		FRHICommandList& RHICmdList, 
		FGPUBaseSkinVertexFactory* VertexFactory,
		FGPUSkinPassthroughVertexFactory* TargetVertexFactory, 
		const FSkelMeshRenderSection& BatchElement, 
		FSkeletalMeshObject* Skin,
		const FMorphVertexBuffer* MorphVertexBuffer, 
		const FSkeletalMeshVertexClothBuffer* ClothVertexBuffer, 
		const FClothSimulData* SimData,
		const FMatrix44f& ClothToLocal,
		float ClothBlendWeight, 
		FVector3f ClothScale,
		uint32 RevisionNumber, 
		int32 Section,
		int32 LOD,
		bool bRecreating,
		FGPUSkinCacheEntry*& InOutEntry
		);

	/** Dequeue a skin cache entry from the pending skin cache dispatches */
	static void Dequeue(FGPUSkinCacheEntry* SkinCacheEntry);
	
	static void Release(FGPUSkinCacheEntry*& SkinCacheEntry);

	static bool IsEntryValid(FGPUSkinCacheEntry* SkinCacheEntry, int32 Section);
	static FColor GetVisualizationDebugColor(const FName& GPUSkinCacheVisualizationMode, FGPUSkinCacheEntry* Entry, FGPUSkinCacheEntry* RayTracingEntry, uint32 SectionIndex);
	ENGINE_API void DrawVisualizationInfoText(const FName& GPUSkinCacheVisualizationMode, FScreenMessageWriter& ScreenMessageWriter) const;

	ENGINE_API uint64 GetExtraRequiredMemoryAndReset();

	static bool IsGPUSkinCacheRayTracingSupported();

	enum
	{
		NUM_BUFFERS = 2,
	};

	struct FSkinCacheRWBuffer
	{
		FRWBuffer	Buffer;
		ERHIAccess	AccessState = ERHIAccess::Unknown;	// Keep track of current access state
		mutable uint32	LastTransitionFence = 0;

		void Release()
		{
			Buffer.Release();
			AccessState = ERHIAccess::Unknown;
		}

		bool UpdateFence(uint32 NextTransitionFence)
		{
			const bool bUpdateRequired = LastTransitionFence != NextTransitionFence;
			LastTransitionFence = NextTransitionFence;
			return bUpdateRequired;
		}

		// Update the access state and return transition info
		FRHITransitionInfo UpdateAccessState(ERHIAccess NewState)
		{
			ERHIAccess OldState = AccessState;
			AccessState = NewState;
			return FRHITransitionInfo(Buffer.UAV.GetReference(), OldState, AccessState);
		}
	};

	struct FRWBuffersAllocation
	{
		friend struct FRWBufferTracker;

		static uint64 CalculateRequiredMemory(EGPUSkinCacheBufferBits BufferBits, uint32 NumVertices, uint32 IntermediateAccumulatedTangentsSize);

		FRWBuffersAllocation(FRHICommandList& RHICmdList, EGPUSkinCacheBufferBits BufferBits, uint32 NumVertices, uint32 IntermediateAccumulatedTangentsSize, const FName& OwnerName);
		~FRWBuffersAllocation();

		void AllocateTangents();

		uint64 GetNumBytes() const
		{
			return CalculateRequiredMemory(BufferBits, NumVertices, IntermediateAccumulatedTangentsSize);
		}

		FSkinCacheRWBuffer* GetTangentBuffer();

		FSkinCacheRWBuffer* GetIntermediateTangentBuffer();

		FSkinCacheRWBuffer* GetIntermediateAccumulatedTangentBuffer()
		{
			return IntermediateAccumulatedTangentsSize > 0 ? &IntermediateAccumulatedTangents : nullptr;
		}

		bool HasPreviousBuffer() const;

		FSkinCacheRWBuffer& GetPositionBuffer()
		{
			return PositionBuffers[0];
		}

		void RemoveAllFromTransitionArray(TSet<FSkinCacheRWBuffer*>& BuffersToTransition);

	private:
		// Output of the GPU skinning (ie Pos, Normals)
		FSkinCacheRWBuffer PositionBuffers[NUM_BUFFERS];

		FSkinCacheRWBuffer Tangents;
		FSkinCacheRWBuffer IntermediateTangents;
		FSkinCacheRWBuffer IntermediateAccumulatedTangents;	// Intermediate buffer used to accumulate results of triangle pass to be passed onto vertex pass

		const uint32 NumVertices;
		const uint32 IntermediateAccumulatedTangentsSize;
		EGPUSkinCacheBufferBits BufferBits;

		static const uint32 PosBufferBytesPerElement = 4;
		static const uint32 TangentBufferBytesPerElement = 8;
	};

	struct FRWBufferTracker
	{
		FRWBuffersAllocation* Allocation;

		FRWBufferTracker()
			: Allocation(nullptr)
		{
			Reset();
		}

		void Reset()
		{
			for (int32 Index = 0; Index < NUM_BUFFERS; ++Index)
			{
				Revisions[Index] = 0;
				BoneBuffers[Index] = nullptr;
			}
		}

		inline uint32 GetNumBytes() const
		{
			return IntCastChecked<uint32>(Allocation->GetNumBytes());
		}

		FSkinCacheRWBuffer* Find(const FVertexBufferAndSRV& BoneBuffer, uint32 Revision)
		{
			for (int32 Index = 0; Index < NUM_BUFFERS; ++Index)
			{
				if (Revisions[Index] == Revision && BoneBuffers[Index] == &BoneBuffer)
				{
					return &Allocation->PositionBuffers[Index];
				}
			}

			return nullptr;
		}

		FSkinCacheRWBuffer* GetTangentBuffer()
		{
			return Allocation ? Allocation->GetTangentBuffer() : nullptr;
		}

		FSkinCacheRWBuffer* GetIntermediateTangentBuffer()
		{
			return Allocation ? Allocation->GetIntermediateTangentBuffer() : nullptr;
		}

		FSkinCacheRWBuffer* GetIntermediateAccumulatedTangentBuffer()
		{
			return Allocation ? Allocation->GetIntermediateAccumulatedTangentBuffer() : nullptr;
		}

		// Allocates an element that's not the "Used" element passed in (or if Used is NULL, allocates any element).  Optionally adds element to "AllocatedItems" if non-null.
		FSkinCacheRWBuffer* AllocateUnused(const FVertexBufferAndSRV& BoneBuffer, uint32 Revision, const FSkinCacheRWBuffer* Used, TArray<FSkinCacheRWBuffer*>* AllocatedItems)
		{
			int32 UnusedIndex = Used == &Allocation->PositionBuffers[0] ? 1 : 0;
			Revisions[UnusedIndex] = Revision;
			BoneBuffers[UnusedIndex] = &BoneBuffer;

			FSkinCacheRWBuffer* Result = &Allocation->PositionBuffers[UnusedIndex];
			if (AllocatedItems)
			{
				AllocatedItems->Add(Result);
			}
			return Result;
		}

		// On recreate of the render state where the GPU skin cache entry is preserved, the bone buffer will have been reallocated,
		// even though the transforms didn't change.  We need to force the Find() call above to treat the data as up-to-date, which
		// can be accomplished by updating the BoneBuffer pointer for the previous Revision, so it matches again.
		void UpdatePreviousBoneBuffer(const FVertexBufferAndSRV& PreviousBoneBuffer, uint32 PreviousRevision)
		{
			for (int32 Index = 0; Index < NUM_BUFFERS; ++Index)
			{
				if (Revisions[Index] == PreviousRevision)
				{
					BoneBuffers[Index] = &PreviousBoneBuffer;
					break;
				}
			}
		}

	private:
		uint32 Revisions[NUM_BUFFERS];
		const FVertexBufferAndSRV* BoneBuffers[NUM_BUFFERS];
	};

	FGPUSkinCacheEntry const* GetSkinCacheEntry(uint32 ComponentId) const;
	static FRWBuffer* GetPositionBuffer(FGPUSkinCacheEntry const* Entry, uint32 SectionIndex);
	static FRWBuffer* GetPreviousPositionBuffer(FGPUSkinCacheEntry const* Entry, uint32 SectionIndex);
	static FRWBuffer* GetTangentBuffer(FGPUSkinCacheEntry const* Entry, uint32 SectionIndex);

	UE_DEPRECATED(5.6, "GetUpdatedFrame is no longer used")
	static uint32 GetUpdatedFrame(FGPUSkinCacheEntry const*, uint32) { return 0; }

#if RHI_RAYTRACING
	void ProcessRayTracingGeometryToUpdate(FRHICommandList& RHICmdList, FGPUSkinCacheEntry* SkinCacheEntry);
#endif // RHI_RAYTRACING

	ENGINE_API UE::Tasks::FTask DoDispatch(FRDGBuilder& GraphBuilder, const UE::Tasks::FTask& PrerequisitesTask = {});
	ENGINE_API void DoDispatch(FRHICommandList& RHICmdList);

	inline ERHIFeatureLevel::Type GetFeatureLevel() const { return FeatureLevel; }

	inline bool HasWork() const { return !BatchDispatches.IsEmpty(); }

protected:
	void WaitForDispatchSetupTask()
	{
		check(IsInRenderingThread());
		if (DispatchSetupTask.IsValid())
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(WaitForGPUSkinCache);
			DispatchSetupTask.Wait();
			DispatchSetupTask = {};
		}
	}

	struct FDispatchSetupContext
	{
		TArray<FSkinCacheRWBuffer*> BuffersToTransition;
		TArray<FSortedDispatchEntry> SortedDispatches;
		TArray<FRHIUnorderedAccessView*> SkinningBuffersToOverlap;

		FRHICommandList* RHICmdListDispatch = nullptr;

		struct
		{
			int32 NumRayTracingDispatches = 0;
			int32 NumRayTracingBuffers = 0;
			int32 NumBuffers = 0;

		} Stats;
	};

	void DispatchSetupForeground(FRHICommandList& RHICmdList, FDispatchSetupContext& SetupContext);
	void DispatchSetupBackground(FRHICommandList& RHICmdList, FDispatchSetupContext& SetupContext);
	void DispatchPassExecute(FRHICommandList& RHICmdList, FDispatchSetupContext& SetupContext);

	void TransitionBuffers(FRHICommandList& RHICmdList, TArray<FSkinCacheRWBuffer*>& Buffers, ERHIAccess ToState);
	void TransitionBufferUAVs(FRHICommandList& RHICmdList, const TArray<FSkinCacheRWBuffer*>& InBuffers, TArray<FRHIUnorderedAccessView*>& OutUAVs);
	void TransitionAllToReadable(FRHICommandList& RHICmdList, TConstArrayView<FSkinCacheRWBuffer*> BuffersToTransitionToRead);

	TArray<FRWBuffersAllocation*> Allocations;
	TArray<FGPUSkinCacheEntry*> Entries;
	TSet<FGPUSkinCacheEntry*> PendingProcessRTGeometryEntries;
	TArray<FDispatchEntry> BatchDispatches;

	FRWBuffersAllocation* TryAllocBuffer(FRHICommandList& RHICmdList, EGPUSkinCacheBufferBits BufferBits, uint32 NumVertices, uint32 InIntermediateAccumulatedTangentsSize, const FName& OwnerName);
	void DispatchUpdateSkinTangents(FRHICommandList& RHICmdList, FGPUSkinCacheEntry* Entry, int32 SectionIndex, FSkinCacheRWBuffer*& StagingBuffer, bool bTrianglePass);

	void PrepareUpdateSkinning(FGPUSkinCacheEntry* Entry, int32 Section, FDispatchSetupContext& Context);

	void DispatchUpdateSkinning(
		FRHICommandList& RHICmdList, 
		FGPUSkinCacheEntry* Entry, 
		int32 Section,
		TArray<FSkinCacheRWBuffer*>& BuffersToTransitionToRead
		);

	void Cleanup();
	static void ReleaseSkinCacheEntry(FGPUSkinCacheEntry* SkinCacheEntry);
	void InvalidateAllEntries();
	uint64 UsedMemoryInBytes;
	uint64 ExtraRequiredMemory;
	int32 FlushCounter;
	bool bRequiresMemoryLimit;

	// For recompute tangents, holds the data required between compute shaders
	TArray<FSkinCacheRWBuffer> StagingBuffers;
	int32 CurrentStagingBufferIndex;

	ERHIFeatureLevel::Type FeatureLevel;
	UWorld* World;

	UE::Tasks::FTask DispatchSetupTask;

	static void CVarSinkFunction();
	static FAutoConsoleVariableSink CVarSink;

	bool IncrementDispatchCounter(FRHICommandList& RHICmdList);
	int32 DispatchCounter = 0;

	uint32 GetNextTransitionFence() { return ++TransitionFence; }
	uint32 TransitionFence = 0;

	void PrintMemorySummary() const;
	FString GetSkeletalMeshObjectName(const FSkeletalMeshObject* GPUSkin) const;
	FDebugName GetSkeletalMeshObjectDebugName(const FSkeletalMeshObject* GPUSkin) const;
};

DECLARE_STATS_GROUP(TEXT("GPU Skin Cache"), STATGROUP_GPUSkinCache, STATCAT_Advanced);
DECLARE_DWORD_COUNTER_STAT_EXTERN(TEXT("Num Sections Skinned"), STAT_GPUSkinCache_TotalNumChunks, STATGROUP_GPUSkinCache,);
DECLARE_DWORD_COUNTER_STAT_EXTERN(TEXT("Num Vertices Skinned"), STAT_GPUSkinCache_TotalNumVertices, STATGROUP_GPUSkinCache,);
DECLARE_MEMORY_STAT_EXTERN(TEXT("Total Memory Bytes Used"), STAT_GPUSkinCache_TotalMemUsed, STATGROUP_GPUSkinCache, );
DECLARE_MEMORY_STAT_EXTERN(TEXT("Intermediate buffer for Recompute Tangents"), STAT_GPUSkinCache_TangentsIntermediateMemUsed, STATGROUP_GPUSkinCache, );
DECLARE_DWORD_COUNTER_STAT_EXTERN(TEXT("Num Triangles for Recompute Tangents"), STAT_GPUSkinCache_NumTrianglesForRecomputeTangents, STATGROUP_GPUSkinCache, );
DECLARE_DWORD_COUNTER_STAT_EXTERN(TEXT("Num Sections Processed"), STAT_GPUSkinCache_NumSectionsProcessed, STATGROUP_GPUSkinCache, );
