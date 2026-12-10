// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "CoreMinimal.h"
#include "Async/Mutex.h"
#include "Misc/PackagePath.h"
#include "Containers/SpscQueue.h"
#include "UObject/UObjectGlobals.h"

struct FStreamableHandle;

/**
 * Interface that controls async loading behavior.
 */
class IStreamableAsyncLoader : public TSharedFromThis<IStreamableAsyncLoader>
{
public:
public:
	virtual ~IStreamableAsyncLoader() = default;

	/**
	* Adds a package for load to the existing queue. The package request may be started or queued until the call to `StartAsyncLoadRequests`.
	* @param	InPackagePath				The package to be loaded.
	* @param	InCompletionDelegate		Completion callback to be called per when the package is fully loaded. Called on the game thread.
	* @param	InPriority					Priority of the request
	*/
	virtual int32 AddAsyncLoadRequest(const FPackagePath& InPackagePath, FLoadPackageAsyncDelegate&& InCompletionDelegate, TAsyncLoadPriority InPriority) = 0;
	
	/**
	* Starts async load requests if not started earlier.
	*/
	virtual void StartAsyncLoadRequests() = 0;
};

/**
 * Default loader that starts async load requests when added.
 */
class FStreamableAsyncLoader final : public IStreamableAsyncLoader
{
public:
	// Begin IStreamableAsyncLoader interface.
	int32 AddAsyncLoadRequest(const FPackagePath& InPackagePath, FLoadPackageAsyncDelegate&& InCompletionDelegate, TAsyncLoadPriority InPriority) override;
	void StartAsyncLoadRequests() override;
	// End IStreamableAsyncLoader interface.
};

/**
 * Loader kicks a subset of requests in `StartAsyncLoadRequests` while chaining subsequent load requests on a pipe executing on worker threads.
 * @see s.StreamableJITAsyncLoadingInitialBatchingFactor
 */
class FStreamableJustInTimeAsyncLoader final : public IStreamableAsyncLoader
{
public:
	FStreamableJustInTimeAsyncLoader(TWeakPtr<FStreamableHandle> Handle);
	~FStreamableJustInTimeAsyncLoader() override;

	// Begin IStreamableAsyncLoader interface.
	int32 AddAsyncLoadRequest(const FPackagePath& InPackagePath, FLoadPackageAsyncDelegate&& InCompletionDelegate, TAsyncLoadPriority InPriority) override;
	void StartAsyncLoadRequests() override;
	// End IStreamableAsyncLoader interface.

private:
	struct FStreamableJITAsyncLoadRequest
	{
		FPackagePath PackagePath;
		FLoadPackageAsyncDelegate CompletionDelegate;
	};
	using FStreamableJITAsyncLoadRequests = TSpscQueue<FStreamableJITAsyncLoadRequest>;

	// Can be called on any thread. Serialized and Failed progress is forwarded to the pipe.
	void MakeProgress(const FLoadPackageAsyncProgressParams& InParams);

	// Called on the pipe to kick the next request, or clean up once there is nothing left to kick.
	void ChainNextLoadingRequest();

	// Called on the pipe.
	bool KickNextLoadingRequest();

	// Can be called on game thread (for initial batch) followed by subsequent calls being made on the pipe.
	void KickLoadingRequest(const FStreamableJITAsyncLoadRequest& AsyncLoadRequest, const TSharedPtr<FLoadPackageAsyncProgressDelegate>& InProgressDelegate);

	void UpdateHandleState();
	
	void Cancel();
	void Cleanup();
		
	FStreamableJITAsyncLoadRequests AsyncLoadRequests;

	// Written on the game thread in StartAsyncLoadRequests before the first request is kicked.
	// After that it is only read or reset on the pipe (see Cleanup), so the game thread must not read it once a request is kicked.
	TSharedPtr<FLoadPackageAsyncProgressDelegate> ProgressDelegate;
	std::atomic<TAsyncLoadPriority> Priority = 0;
	std::atomic<int32> TotalRemainingRequests = 0;

	// Do not pin off the game thread.
	// We cannot take ownership of the object on the async loading thread or the pipe as FStreamableHandles are not thread safe.
	TWeakPtr<FStreamableHandle> OwningHandle;

	std::atomic<bool> bIsCancelled = false;
};
