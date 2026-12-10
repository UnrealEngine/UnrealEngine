// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
Texture2DMipDataProvider_IO.cpp : Implementation of FTextureMipDataProvider using cooked file IO.
=============================================================================*/

#include "Streaming/Texture2DMipDataProvider_IO.h"
#include "Texture2DMipMap.h"
#include "IO/IoBuffer.h"
#include "RenderAssetUpdate.h"
#include "Streaming/Texture2DUpdate.h"
#include "Engine/Texture.h"
#include "HAL/PlatformFile.h"
#include "Textures/TextureResource.h"
#include "ProfilingDebugging/IoStoreTrace.h"
#include "Streaming/IoStoreStreamingMetadata.h"

FTexture2DMipDataProvider_IO::FTexture2DMipDataProvider_IO(const UTexture* InTexture, bool InPrioritizedIORequest)
	: FTextureMipDataProvider(InTexture, ETickState::Init, ETickThread::Async)
	, bPrioritizedIORequest(InPrioritizedIORequest)
{
	if (InTexture)
	{
		TextureName = InTexture->GetFName();
	}
}

FTexture2DMipDataProvider_IO::~FTexture2DMipDataProvider_IO()
{
	check(!IORequests.Num());
}

void FTexture2DMipDataProvider_IO::Init(const FTextureUpdateContext& Context, const FTextureUpdateSyncOptions& SyncOptions)
{
	IORequests.AddDefaulted(CurrentFirstLODIdx);

	// If this resource has optional LODs and we are streaming one of them.
	if (ResourceState.NumNonOptionalLODs < ResourceState.MaxNumLODs && PendingFirstLODIdx < ResourceState.LODCountToFirstLODIdx(ResourceState.NumNonOptionalLODs))
	{
		// Generate the FilenameHash of each optional LOD before the first one requested, so that we can handle properly PAK unmount events.
		// Note that streamer only stores the hash for the first optional mip.
		for (int32 MipIdx = 0; MipIdx < PendingFirstLODIdx; ++MipIdx)
		{
			const FTexture2DMipMap& OwnerMip = *Context.MipsView[MipIdx];
			IORequests[MipIdx].FilenameHash = OwnerMip.BulkData.GetIoFilenameHash();
		}
	}
	
	// Otherwise validate each streamed in mip.
	for (int32 MipIdx = PendingFirstLODIdx; MipIdx < CurrentFirstLODIdx; ++MipIdx)
	{
		const FTexture2DMipMap& OwnerMip = *Context.MipsView[MipIdx];
		if (OwnerMip.BulkData.IsStoredCompressedOnDisk())
		{
			// Compression at the package level is no longer supported
			continue;
		}
		else if (OwnerMip.BulkData.GetBulkDataSize() <= 0)
		{
			// Invalid bulk data size.
			continue;
		}
		else
		{
			IORequests[MipIdx].FilenameHash = OwnerMip.BulkData.GetIoFilenameHash();
		}
	}

	AdvanceTo(ETickState::GetMips, ETickThread::Async);
}

int32 FTexture2DMipDataProvider_IO::GetMips(
	const FTextureUpdateContext& Context, 
	int32 StartingMipIndex, 
	const FTextureMipInfoArray& MipInfos, 
	const FTextureUpdateSyncOptions& SyncOptions)
{
	SetAsyncFileCallback(SyncOptions);
	check(SyncOptions.Counter);
	
	while (StartingMipIndex < CurrentFirstLODIdx && MipInfos.IsValidIndex(StartingMipIndex))
	{
		const FTexture2DMipMap& OwnerMip = *Context.MipsView[StartingMipIndex];
		const FTextureMipInfo& MipInfo = MipInfos[StartingMipIndex];

		// Check the validity of the filename.
		if (IORequests[StartingMipIndex].FilenameHash == INVALID_IO_FILENAME_HASH)
		{
			break;
		}

		// If Data size is specified, check compatibility for safety
		if (MipInfo.DataSize && (uint64)OwnerMip.BulkData.GetBulkDataSize() > MipInfo.DataSize)
		{
			break;
		}
		
		// Ensure there is some valid place to read into.
		if (!MipInfo.DestData)
		{
			break;
		}

		// Increment as we push the requests. If a request completes immediately, then it will call the callback
		// but that won't do anything because the tick would not try to acquire the lock since it is already locked.
		SyncOptions.Counter->Increment();

		const int32 IoDispatcherPriority = GetTextureStreamingIoDispatcherPriority(bPrioritizedIORequest);

		// Register asset metadata for prioritization BEFORE issuing the IO
		// request. Issuing the batch hands the request to the dispatcher
		// thread, which can reach the HTTP backend's GetPriority concurrently
		// with this caller-thread code; if we registered after issuing, the
		// first GetPriority pass would see an empty registry and miss the
		// rule match. Static/skeletal-mesh streaming follows the same order.
		// For textures, mip index IS the LOD index (0 = highest quality,
		// larger = lower quality). Pass INDEX_NONE for MipLevel to avoid
		// duplicating the LODLevel value.
		UE::IoStore::RegisterStreamingAssetChunk(
			OwnerMip.BulkData.CreateChunkId(),
			UE::IoStore::StreamingAssetTypes::Texture2D,
			/*LODLevel*/ StartingMipIndex,
			/*SizeKB*/ static_cast<int32>(OwnerMip.BulkData.GetBulkDataSize() / 1024),
			/*MipLevel*/ INDEX_NONE,
			/*DesiredLODLevel*/ PendingFirstLODIdx);

		TRACE_IOSTORE_METADATA_SCOPE_TAG("Texture2DMip");
		FIORequest& IORequest = IORequests[StartingMipIndex];
		IORequest.Buffer = FIoBuffer(FIoBuffer::Wrap, MipInfo.DestData, OwnerMip.BulkData.GetBulkDataSize());

		FBulkDataBatchRequest::FBatchBuilder Batch = FBulkDataBatchRequest::NewBatch(1);
		Batch.Read(
			OwnerMip.BulkData,
			0,
			OwnerMip.BulkData.GetBulkDataSize(),
			IoDispatcherPriority,
			IORequest.Buffer,
			/*bHardwareTargetBuffer*/ false);
		Batch.Issue(FBulkDataRequest::FIoCompletionCallback(AsyncFileCallBack), IORequest.BulkDataIORequest);

		++StartingMipIndex;
	}

	AdvanceTo(ETickState::PollMips, ETickThread::Async);
	return StartingMipIndex;
}

bool FTexture2DMipDataProvider_IO::PollMips(const FTextureUpdateSyncOptions& SyncOptions)
{
	// Notify that some files have possibly been unmounted / missing.
	if (LastIoError.HasError() && !bIORequestAborted)
	{
		if (UE::RenderAssetStreaming::ShouldInvalidateMountedStateOnIoError(LastIoError.GetError()))
		{
			for (FIORequest& IORequest : IORequests)
			{
				UStreamableRenderAsset::MarkMountedStateDirty(IORequest.FilenameHash);
			}

			UE_LOGF(LogContentStreaming, Warning, "[%ls] Texture stream in request failed due to IO error [%ls] (Mip %d-%d).",
				*TextureName.ToString(), *LastIoError.GetError().CreateErrorMessage().ToString(), ResourceState.AssetLODBias + PendingFirstLODIdx, ResourceState.AssetLODBias + CurrentFirstLODIdx - 1);
		}
		else
		{
			UE_LOGF(LogContentStreaming, Verbose, "[%ls] Texture stream in request failed due to IO error [%ls] (Mip %d-%d).",
				*TextureName.ToString(), *LastIoError.GetError().CreateErrorMessage().ToString(), ResourceState.AssetLODBias + PendingFirstLODIdx, ResourceState.AssetLODBias + CurrentFirstLODIdx - 1);
		}
	}

	ClearIORequests();
	AdvanceTo(ETickState::Done, ETickThread::None);

	return !LastIoError.HasError();
}

void FTexture2DMipDataProvider_IO::AbortPollMips() 
{
	for (FIORequest& IORequest : IORequests)
	{
		if (!IORequest.BulkDataIORequest.IsNone())
		{
			// Calling Cancel() here will trigger the AsyncFileCallBack and precipitate the execution of Cancel().
			IORequest.BulkDataIORequest.Cancel();
			bIORequestAborted = true;
		}
	}
}


void FTexture2DMipDataProvider_IO::CleanUp(const FTextureUpdateSyncOptions& SyncOptions)
{
	AdvanceTo(ETickState::Done, ETickThread::None);
}

void FTexture2DMipDataProvider_IO::Cancel(const FTextureUpdateSyncOptions& SyncOptions)
{
	ClearIORequests();
}

FTextureMipDataProvider::ETickThread FTexture2DMipDataProvider_IO::GetCancelThread() const
{
	return IORequests.Num() ? FTextureMipDataProvider::ETickThread::Async : FTextureMipDataProvider::ETickThread::None;
}

void FTexture2DMipDataProvider_IO::SetAsyncFileCallback(const FTextureUpdateSyncOptions& SyncOptions)
{
	FThreadSafeCounter* Counter = SyncOptions.Counter;
	FTextureUpdateSyncOptions::FCallback RescheduleCallback = SyncOptions.RescheduleCallback;
	check(Counter && RescheduleCallback);

	AsyncFileCallBack = [this, Counter, RescheduleCallback](UE::UnifiedError::FResult&& Error)
	{
		if (Error.HasError())
		{
			LastIoError = MoveTemp(Error);
		}

		// At this point task synchronization would hold the number of pending requests.
		// Decrement last: reaching zero is what lets PollMips run, so LastIoError must already be
		// written by the time another request's callback observes the counter hitting zero.
		Counter->Decrement();

		if (Counter->GetValue() == 0)
		{
#if !UE_BUILD_SHIPPING
			// On some platforms the IO is too fast to test cancelation requests timing issues.
			if (GRenderAssetStreamingExtraIOLatency > 0)
			{
				FPlatformProcess::Sleep(GRenderAssetStreamingExtraIOLatency * .001f); // Slow down the streaming.
			}
#endif
			RescheduleCallback();
		}
	};
}

void FTexture2DMipDataProvider_IO::ClearIORequests()
{
	for (FIORequest& IORequest : IORequests)
	{
		// If requests are not yet completed, cancel and wait.
		if (!IORequest.BulkDataIORequest.IsNone() && !IORequest.BulkDataIORequest.IsCompleted())
		{
			IORequest.BulkDataIORequest.Cancel();
			IORequest.BulkDataIORequest.Wait();
		}
	}
	IORequests.Empty();
}
