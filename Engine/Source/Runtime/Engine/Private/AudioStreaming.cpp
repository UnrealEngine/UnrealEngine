// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
AudioStreaming.cpp: Implementation of audio streaming classes.
=============================================================================*/

#include "AudioStreaming.h"
#include "Audio.h"
#include "Misc/CoreStats.h"
#include "Serialization/MemoryReader.h"
#include "HAL/PlatformFile.h"
#include "Async/AsyncFileHandle.h"

#if WITH_EDITORONLY_DATA
#include "DerivedDataCache.h"
#include "DerivedDataRequestOwner.h"
#endif

static int32 SpoofFailedStreamChunkLoad = 0;
FAutoConsoleVariableRef CVarSpoofFailedStreamChunkLoad(
	TEXT("au.SpoofFailedStreamChunkLoad"),
	SpoofFailedStreamChunkLoad,
	TEXT("Forces failing to load streamed chunks.\n")
	TEXT("0: Not Enabled, 1: Enabled"),
	ECVF_Default);

static int32 MaxConcurrentStreamsCvar = 0;
FAutoConsoleVariableRef CVarMaxConcurrentStreams(
	TEXT("au.MaxConcurrentStreams"),
	MaxConcurrentStreamsCvar,
	TEXT("Overrides the max concurrent streams.\n")
	TEXT("0: Not Overridden, >0 Overridden"),
	ECVF_Default);


/*------------------------------------------------------------------------------
	Streaming chunks from the derived data cache.
------------------------------------------------------------------------------*/

#if WITH_EDITORONLY_DATA

/** Initialization constructor. */
FAsyncStreamDerivedChunkWorker::FAsyncStreamDerivedChunkWorker(
	const FString& InDerivedDataKey,
	void* InDestChunkData,
	int32 InChunkSize,
	TFunction<void(EResult)> InOnLoadCompleted
	)
	: DerivedDataKey(InDerivedDataKey)
	, DestChunkData(InDestChunkData)
	, ExpectedChunkSize(InChunkSize)
	, bRequestFailed(false)
	, OnLoadCompleted(InOnLoadCompleted)
{
}

/** Retrieves the derived chunk from the derived data cache. */
void FAsyncStreamDerivedChunkWorker::DoWork()
{
	DECLARE_SCOPE_CYCLE_COUNTER(TEXT("FAsyncStreamDerivedChunkWorker::DoWork"), STAT_AsyncStreamDerivedChunkWorker_DoWork, STATGROUP_StreamingDetails);

	UE_LOGF(LogAudio, Verbose, "Start of ASync DDC Chunk read for key: %ls", *DerivedDataKey);

	FCompressedBuffer DerivedChunkData;
	{
		using namespace UE::DerivedData;
		FRequestOwner BlockingOwner(EPriority::Blocking);
		GetCache().GetValue({{{TEXTVIEW("Unknown Audio")}, ConvertLegacyCacheKey(DerivedDataKey)}}, BlockingOwner,
			[&DerivedChunkData](FCacheGetValueResponse&& Response)
			{
				if (Response.Status == EStatus::Ok && Response.Value.GetRawSize() > 0)
				{
					DerivedChunkData = Response.Value.GetData();
				}
			});
		BlockingOwner.Wait();
	}

	// The chunk data follows a header of ChunkSize and AudioDataSize, and is decompressed directly into the destination.
	FCompressedBufferReader Reader(DerivedChunkData);
	uint8 Header[2 * sizeof(int32)];
	if (DerivedChunkData && Reader.TryDecompressTo(MakeMemoryView(Header)))
	{
		FMemoryReaderView HeaderAr(MakeMemoryView(Header), true);
		int32 ChunkSize = 0;
		int32 AudioDataSize = 0;
		HeaderAr << ChunkSize;
		HeaderAr << AudioDataSize;

		// Currently, the legacy streaming manager loads in the entire, zero padded chunk, while the cached streaming manager only reads the audio data itself.
		checkf(AudioDataSize == ExpectedChunkSize || ChunkSize == ExpectedChunkSize, TEXT("Neither the padded chunk size (%d) nor the actual audio data size (%d) was equivalent to the ExpectedSize(%d)"), ChunkSize, AudioDataSize, ExpectedChunkSize);
		bRequestFailed = ExpectedChunkSize > 0 && !Reader.TryDecompressTo(MakeMemoryView(DestChunkData, ExpectedChunkSize), sizeof(Header));
	}
	else
	{
		bRequestFailed = true;
	}
	FPlatformMisc::MemoryBarrier();

	OnLoadCompleted(bRequestFailed ? EResult::Failed : EResult::Completed);
	UE_LOGF(LogAudio, Verbose, "End of Async DDC Chunk Load. DDC Key: %ls", *DerivedDataKey);
}

void FAsyncStreamDerivedChunkWorker::NotifyCancelled()
{
	OnLoadCompleted(EResult::Cancelled);
}

#endif // #if WITH_EDITORONLY_DATA