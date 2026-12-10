// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Async/TaskGraphInterfaces.h"
#include "Containers/List.h"
#include "Containers/Map.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "Misc/MemoryReadStream.h"
#include "Templates/UniquePtr.h"
#include "VT/VirtualTextureBuiltData.h"
#include "VirtualTexturing.h"

#include <atomic>

class FUploadingVirtualTexture;
class IFileCacheHandle;

class FVirtualTextureCodec : public TIntrusiveLinkedList<FVirtualTextureCodec>
{
	friend struct FTranscodeTask;
public:
	static void RetireOldCodecs();

	~FVirtualTextureCodec();
	void Init(IMemoryReadStreamRef& HeaderData);

	// Tracks completion of FCreateCodecTask.
	inline bool IsCreationComplete() const { return !CompletedEvent || CompletedEvent->IsComplete(); }

	inline bool IsIdle() const { return IsCreationComplete() && AllTranscodeTasksComplete(); }

	void LinkGlobalHead();
	void LinkGlobalTail();

	static FVirtualTextureCodec* ListHead;
	static FVirtualTextureCodec ListTail;
	static uint32 NumCodecs;

	FGraphEventRef CompletedEvent;

	class FUploadingVirtualTexture* Owner;
	void* Contexts[VIRTUALTEXTURE_DATA_MAXLAYERS] = { nullptr };
	uint32 ChunkIndex = 0u;
	uint32 LastFrameUsed = 0u;

protected:

	// This codec may be used by transcode tasks (see FTranscodeTask),
	// which must be all complete before the codec is released by RetireOldTasks().
	inline bool AllTranscodeTasksComplete() const { return TaskRefs.load() == 0; }
	inline void BeginTranscodeTask() const { TaskRefs.fetch_add(1); }
	inline void EndTranscodeTask() const { TaskRefs.fetch_sub(1); }

	mutable std::atomic<uint32> TaskRefs {};
};

struct FVTCodecAndStatus
{
	FVTCodecAndStatus(EVTRequestPageStatus InStatus, const FVirtualTextureCodec* InCodec = nullptr) : Codec(InCodec), Status(InStatus) {}
	const FVirtualTextureCodec* Codec;
	EVTRequestPageStatus Status;
};

struct FVTDataAndStatus
{
	FVTDataAndStatus(EVTRequestPageStatus InStatus, const IMemoryReadStreamRef& InData = nullptr) : Data(InData), Status(InStatus) {}
	IMemoryReadStreamRef Data;
	EVTRequestPageStatus Status;
};

/**
 * Retry backoff for failed streaming reads, tracked per fixed size page within a chunk.
 * The map starts empty and adds pages when a read fails.
 * Retry windows are measured against the caller-provided frame number, keeping the time base in one place.
 * Use on render thread only.
 */
class FChunkPageBackoff
{
public:
	explicit FChunkPageBackoff(int32 InPageSizeBytes);

	/** True while any page the range overlaps is inside its retry window, so no new read should be issued for the range yet. */
	bool IsRangeInBackoff(uint32 InChunkIndex, uint64 InOffset, uint64 InSize, uint32 InFrameNumber) const;

	/** Extends the backoff for every page the range overlaps. Returns the largest backoff in frames now covering the range. */
	uint32 MarkRangeFailed(uint32 InChunkIndex, uint64 InOffset, uint64 InSize, uint32 InFrameNumber);

	/** Clears pages the range overlaps. A page still inside its retry window is kept, since a success inside the window came from a read issued before the failure. */
	void ClearRange(uint32 InChunkIndex, uint64 InOffset, uint64 InSize, uint32 InFrameNumber);

private:
	struct FEntry
	{
		uint32 NextRetryFrame = 0u;
		/** Current retry backoff in frames, doubled on each consecutive failure. */
		uint32 CurrentBackoff = 0u;
	};

	void GetPageSpan(uint64 InOffset, uint64 InSize, uint32& OutFirstPage, uint32& OutLastPage) const;
	void RemoveStaleEntries(uint32 InFrameNumber);

	/** Keyed by (ChunkIndex << 32) | PageIndex. */
	TMap<uint64, FEntry> Pages;
	uint32 LastStaleSweepFrame = 0u;
	int32 PageSizeBytes = 0;
};

// IVirtualTexture implementation that is uploading from CPU to GPU and gets its data from a FChunkProvider
class FUploadingVirtualTexture : public IVirtualTexture
{
public:
	FUploadingVirtualTexture(const FName& InName, FVirtualTextureBuiltData* InData, int32 FirstMipToUse);
	virtual ~FUploadingVirtualTexture();

	// IVirtualTexture interface
	virtual uint32 GetLocalMipBias(uint8 vLevel, uint32 vAddress) const override;
	virtual bool IsPageStreamed(uint8 vLevel, uint32 vAddress) const override { return true; }
	virtual FVTRequestPageResult RequestPageData(FRHICommandListBase& RHICmdList, const FVirtualTextureProducerHandle& ProducerHandle, uint8 LayerMask, uint8 vLevel, uint64 vAddress, EVTRequestPagePriority Priority) override;
	virtual IVirtualTextureFinalizer* ProducePageData(FRHICommandListBase& RHICmdList,
		ERHIFeatureLevel::Type FeatureLevel,
		EVTProducePageFlags Flags,
		const FVirtualTextureProducerHandle& ProducerHandle, uint8 LayerMask, uint8 vLevel, uint64 vAddress,
		uint64 RequestHandle,
		const FVTProduceTargetLayer* TargetLayers) override;
	virtual void GatherProducePageDataTasks(FVirtualTextureProducerHandle const& ProducerHandle, FGraphEventArray& InOutTasks) const override;
	virtual void GatherProducePageDataTasks(uint64 RequestHandle, FGraphEventArray& InOutTasks) const override;
	virtual void DumpToConsole(bool verbose) override;
	// End IVirtualTexture interface

	inline const FName& GetName() const { return Name; }
	inline const FVirtualTextureBuiltData* GetVTData() const { return Data; }

	// gets the codec for the given chunk, data is not valid until returned OutCompletionEvents are complete
	FVTCodecAndStatus GetCodecForChunk(FGraphEventArray& OutCompletionEvents, uint32 ChunkIndex, EVTRequestPagePriority Priority);

	// read a portion of a chunk
	FVTDataAndStatus ReadData(FGraphEventArray& OutCompletionEvents, uint32 ChunkIndex, size_t Offset, size_t Size, EVTRequestPagePriority Priority);

	/** Records that data in this range of the chunk failed to arrive or decode, extending the retry backoff of every page it overlaps. */
	void MarkReadFailed(uint32 InChunkIndex, uint64 InOffset, uint64 InSize);

	/** Clears the failure state covering this range so it is no longer throttled. Call on a successful read. */
	void ResetReadFailureState(uint32 InChunkIndex, uint64 InOffset, uint64 InSize);

	/** True while any part of the range is inside a retry backoff window, so no new read should be issued for it yet. */
	bool IsRangeInBackoff(uint32 InChunkIndex, uint64 InOffset, uint64 InSize) const;

private:
	friend class FVirtualTextureCodec;

	/** Per-chunk log throttling. Use on render thread only. */
	struct FChunkLogState
	{
		/** No read-failure warning is logged for this chunk before this frame. */
		uint32 NextFailLogFrame = 0u;
		/** Set once the chunk has been reported as permanently unusable, so it is only logged once. Gates nothing else. */
		bool bLoggedInvalid = false;
	};

	FName Name;
	FVirtualTextureBuiltData* Data;
	TArray< TUniquePtr<IFileCacheHandle> > HandlePerChunk;
	TArray< TUniquePtr<FVirtualTextureCodec> > CodecPerChunk;
	TArray<FChunkLogState> ChunkLogState;
	FChunkPageBackoff PageBackoff;
	int32 FirstMipOffset;

	struct FVirtualTextureChunkStreamingManager* StreamingManager;
};
