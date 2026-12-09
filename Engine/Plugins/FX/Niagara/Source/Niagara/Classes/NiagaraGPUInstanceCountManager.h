// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*==============================================================================
NiagaraGPUInstanceCountManager.h: GPU particle count handling
==============================================================================*/
#pragma once

#include "CoreMinimal.h"
#include "NiagaraCommon.h"
#include "RHI.h"
#include "NiagaraDrawIndirect.h"

class FNiagaraGpuComputeDispatchInterface;
class FNiagaraGpuReadbackManager;
class FRDGBuilder;
struct FNiagaraDrawIndirectUpdate;

// The number of GPU renderers registered in the instance count manager.
// Shared between the manager and the renderers.
class FNiagaraGPURendererCount : public FRefCountedObject
{
public:
	int32 Value = 0;
};

inline uint32 GetTypeHash(const FNiagaraDrawIndirectArgGenTaskInfo& Info)
{
	return HashCombine(Info.InstanceCountBufferOffset, HashCombine(Info.NumIndicesPerInstance, HashCombine(Info.StartIndexLocation, Info.Flags)));
}

namespace ENiagaraGPUCountUpdatePhase
{
	enum Type
	{
		PreOpaque,
		PostOpaque,
		Max
	};
}

/**
 * A manager that handles the buffer containing the GPU particle count.
 * Also provides related functionalities like the generation of the draw indirect buffer.
 */
class FNiagaraGPUInstanceCountManager
{
public:
	struct FIndirectArgSlot
	{
		FBufferRHIRef Buffer;
		FShaderResourceViewRHIRef SRV;
		uint32 Offset = INDEX_NONE;

		FIndirectArgSlot() {}
		FIndirectArgSlot(FBufferRHIRef InBuffer, FShaderResourceViewRHIRef InSRV, uint32 InOffset) : Buffer(InBuffer), SRV(InSRV), Offset(InOffset) {}
		inline bool IsValid() const { return Offset != INDEX_NONE; }
	};

	FNiagaraGPUInstanceCountManager(EShaderPlatform ShaderPlatform);
	~FNiagaraGPUInstanceCountManager();

	// Init resource for the first time.
	void InitRHI(FRHICommandListBase& RHICmdList);
	// Free resources.
	void ReleaseRHI();

	const FRWBuffer& GetInstanceCountBuffer() const
	{
		check(UsedInstanceCounts <= AllocatedInstanceCounts); // Can't resize after after the buffer gets bound.
		return CountBuffer;
	}
	
	/** Acquire an entry from the free list, assumes this comes from being presized. */
	uint32 AcquireEntry();
	/** Acquire an entry, this will either come from the free list or reallocate the buffer. */
	uint32 AcquireOrAllocateEntry(FRHICommandListImmediate& RHICmdList);

	/** Free the entry and reset it to INDEX_NONE if valid. */
	void FreeEntry(uint32& BufferOffset);
	/** Free and array of entries, you are expected to reset or change to INDEX_NONE. */
	void FreeEntryArray(TConstArrayView<uint32> EntryArray);

	bool CanAcquireCulledEntry() const
	{
		return !bAcquiredCulledCounts;
	}

	uint32 AcquireCulledEntry()
	{
		check(!bAcquiredCulledCounts);
		return RequiredCulledCounts++;
	}

	FRWBuffer* AcquireCulledCountsBuffer(FRHICommandListImmediate& RHICmdList);

	/**
	 * Call during graph setup. Registers a readback of the used counts on ReadbackManager, copied by a pass of GraphBuilder.
	 * OnCounts runs from FNiagaraGpuReadbackManager::Tick or WaitCompletion. Does nothing when no count is in use.
	 */
	void EnqueueGPUReadback(FRDGBuilder& GraphBuilder, FNiagaraGpuReadbackManager& ReadbackManager, TFunction<void(TConstArrayView<uint32>)>&& OnCounts);

	/** True from EnqueueGPUReadback until its counts are delivered. */
	bool HasPendingGPUReadback() const { return bCountReadbackInFlight; }

	/** Add a draw indirect task to generate the draw indirect args. Returns the draw indirect arg buffer offset. */
	NIAGARA_API FIndirectArgSlot AddDrawIndirect(FRHICommandListBase& RHICmdList, uint32 InstanceCountBufferOffset, uint32 NumIndicesPerInstance, uint32 StartIndexLocation, bool bIsInstancedStereoEnabled, bool bCulled, ENiagaraGpuComputeTickStage::Type ReadyTickStage);

	// Resize instance count and draw indirect buffers to ensure it is big enough to hold all draw indirect args.
	void ResizeBuffers(FRHICommandListImmediate& RHICmdList, int32 ReservedInstanceCounts);

	void FlushIndirectArgsPool(FRHICommandListBase& RHICmdList);

	// Generate the draw indirect buffers, and reset all release counts.
	void UpdateDrawIndirectBuffers(FNiagaraGpuComputeDispatchInterface* ComputeDispatchInterface, FRHICommandList& RHICmdList, ENiagaraGPUCountUpdatePhase::Type CountPhase);

	/**
	 * Call during graph setup. Consumes the CPU state of CountPhase now and adds a pass that records its update. Adds no pass when there is
	 * nothing to record. The count buffer can't be resized until the graph executes.
	 */
	void AddDrawIndirectUpdatePass(FRDGBuilder& GraphBuilder, const FNiagaraGpuComputeDispatchInterface& ComputeDispatchInterface, ENiagaraGPUCountUpdatePhase::Type CountPhase);

	static const ERHIAccess kCountBufferDefaultState;
	static const ERHIAccess kIndirectArgsDefaultState;

	bool HasEntriesPendingFree() const { return InstanceCountClearTasks.Num() > 0; }

	void CopyToMultiViewCountBuffer(FRHICommandListImmediate& RHICmdList);

	void ProcessInitInstanceCountTasks(FNiagaraGpuComputeDispatchInterface* ComputeDispatchInterface, FRHICommandList& RHICmdList);
	void AddInstanceCountInitTask(uint32 Offset, uint32 Value);

protected:
	struct FIndirectArgsPoolEntry
	{
		FRWBuffer	Buffer;

		uint32		AllocatedEntries = 0;
		uint32		UsedEntriesTotal = 0;
		uint32		UsedEntries[ENiagaraGPUCountUpdatePhase::Max] = {};
	};

	using FIndirectArgsPoolEntryPtr = TUniquePtr<FIndirectArgsPoolEntry>;

	void ReleaseCounts();

	/**
	 * Consumes the CPU state of CountPhase now (its draw indirect tasks; PreOpaque on the first view family: the pending
	 * count clears, which return to the free list; PostOpaque: the draw indirect map, the culled counts, the args pool counters and the tasks still queued for any phase) and
	 * resolves every resource OutUpdate records. RHICmdList is only used to create resources, so OutUpdate must be recorded after it in
	 * submission order, and before the count buffer is resized.
	 */
	void PrepareDrawIndirectUpdate(FRHICommandList& RHICmdList, const FNiagaraGpuComputeDispatchInterface& ComputeDispatchInterface, ENiagaraGPUCountUpdatePhase::Type CountPhase, FNiagaraDrawIndirectUpdate& OutUpdate);

	UE::FMutex AddDrawIndirectGuard;

	EShaderPlatform ShaderPlatform;

	/** The current used instance counts allocated from FNiagaraDataBuffer::AllocateGPU() */
	int32 UsedInstanceCounts = 0;
	/** The allocated instance counts in CountBuffer */
	int32 AllocatedInstanceCounts = 0;

	/** The number of culled instance counts needed from view culling */
	std::atomic<int32> RequiredCulledCounts = 0;
	/** The allocated instance counts in the culled count buffer*/
	int32 AllocatedCulledCounts = 0;
	/** Whether or not the culled counts were acquired this frame */
	bool bAcquiredCulledCounts = false;
	/** Used to track RHI access for the culled counts buffer. */
	ERHIAccess CulledCountsRHIAccess = ERHIAccess::Unknown;

	/** A buffer holding the each emitter particle count after a simulation tick. */
	FRWBuffer CountBuffer;
	FRWBuffer CulledCountBuffer;
	TArray<uint32> FreeEntries;
	bool bCountReadbackInFlight = false;

	/** Draw indirect update passes whose graph hasn't executed yet. They hold the count buffer's views, so it can't be resized meanwhile. */
	int32 NumDrawIndirectUpdatePassesPendingExecute = 0;

	/** Mirrored copy of CountBuffer for multi-view rendering. */
	int32 MultiViewAllocatedInstanceCounts = 0;
	FRWBuffer MultiViewCountBuffer;

	/** The list of all draw indirected tasks that are to be run in PrepareDrawIndirectUpdate() */
	TArray<FNiagaraDrawIndirectArgGenTaskInfo> DrawIndirectArgGenTasks[ENiagaraGPUCountUpdatePhase::Max];

	/** Set to allow de-duplication of FNiagaraDrawIndirectArgGenTaskInfo. */
	struct FNiagaraDrawIndirectArgGenSlotInfo
	{
		uint32 PoolIndex = INDEX_NONE;
		uint32 BufferOffset = INDEX_NONE;
	};
	TMap<FNiagaraDrawIndirectArgGenTaskInfo, FNiagaraDrawIndirectArgGenSlotInfo> DrawIndirectArgMap;

	/** The list of all instance count clear tasks that are to be run in PrepareDrawIndirectUpdate() */
	TArray<uint32> InstanceCountClearTasks;

	struct FInstanceCountInitTask
	{
		uint32 Offset = INDEX_NONE;
		uint32 Value = INDEX_NONE;
	};
	/** The list of initialization tasks we process in ProcessInitializationTasks. These initialize instance counts with data from the CPU. */
	TArray<uint32> InstanceCountInitTasks;

	/** Buffers holding drawindirect data to render GPU emitter renderers. */
	TArray<FIndirectArgsPoolEntryPtr> DrawIndirectPool;
	uint32 DrawIndirectLowWaterFrames = 0;

	UE::FMutex	AcquireEntryGuard;
};
