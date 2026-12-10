// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
Texture2DMipDataProvider_IO.h : Implementation of FTextureMipDataProvider using cooked file IO.
=============================================================================*/

#pragma once

#include "CoreMinimal.h"
#include "Streaming/TextureMipDataProvider.h"
#include "Async/AsyncFileHandle.h"
#include "IO/IoBuffer.h"
#include "Experimental/UnifiedError/UnifiedError.h"
#include "Serialization/BulkData.h"

#define UE_API RENDERASSETS_API

/**
* FTexture2DMipDataProvider_IO implements FTextureMipAllocator using file IO (cooked content).
* It support having mips stored in different files contrary to FTexture2DStreamIn_IO.
*/
class FTexture2DMipDataProvider_IO : public FTextureMipDataProvider
{
public:

	UE_API FTexture2DMipDataProvider_IO(const UTexture* InTexture, bool InPrioritizedIORequest);
	UE_API ~FTexture2DMipDataProvider_IO();

	// ********************************************************
	// ********* FTextureMipDataProvider implementation **********
	// ********************************************************

	void Init(const FTextureUpdateContext& Context, const FTextureUpdateSyncOptions& SyncOptions) final override;
	int32 GetMips(const FTextureUpdateContext& Context, int32 StartingMipIndex, const FTextureMipInfoArray& MipInfos, const FTextureUpdateSyncOptions& SyncOptions) final override;
	bool PollMips(const FTextureUpdateSyncOptions& SyncOptions) final override;
	void AbortPollMips() final override;
	void CleanUp(const FTextureUpdateSyncOptions& SyncOptions) final override;
	void Cancel(const FTextureUpdateSyncOptions& SyncOptions) final override;
	ETickThread GetCancelThread() const final override;

protected:

	// A structured with information about which file contains which mips.
	struct FIORequest
	{
		FIoFilenameHash FilenameHash = INVALID_IO_FILENAME_HASH;
		FBulkDataBatchRequest BulkDataIORequest;
		// Wraps the caller supplied destination memory the request reads into.
		FIoBuffer Buffer;
	};

	// Pending async requests created in GetMips().
	TArray<FIORequest, TInlineAllocator<MAX_TEXTURE_MIP_COUNT>> IORequests;

	// The asset name, used to log IO errors.
	FName TextureName;

	// The error the read requests failed with, if any. Anything other than Ok means the
	// requests did not all succeed, which is what PollMips reports back as failure.
	UE::UnifiedError::FResult LastIoError = MakeValue();

	// Whether async read requests must be created with high priority (executes faster). 
	bool bPrioritizedIORequest = false;
	// Whether async read requests were required to abort through AbortPollMips().
	bool bIORequestAborted = false;

	// A callback to be executed once all IO pending requests are completed.
	FBulkDataRequest::FIoCompletionCallback AsyncFileCallBack;

	// Helper to configure the AsyncFileCallBack.
	void SetAsyncFileCallback(const FTextureUpdateSyncOptions& SyncOptions);

	// Release / cancel any pending async file requests.
	void ClearIORequests();
};

#undef UE_API
