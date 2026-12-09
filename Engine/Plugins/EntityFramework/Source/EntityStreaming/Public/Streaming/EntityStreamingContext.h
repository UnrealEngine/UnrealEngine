// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "CoreMinimal.h"
#include "UObject/GCObject.h"
#include "Containers/Ticker.h"

class FLinkerInstancingContext;

/**
 * Streaming context that will do async loading of entities and their referenced assets, minimizing game thread interactions by kicking an initial
 * batch of referenced assets load requests and chaining subsequent load requests from the loading thread. When all requests are fully loaded, it
 * will call the provided completion delegate from the game thread. The context will also keep the loaded objects alive to make sure they don't get
 * garbage collected until its destruction.
 */
class FEntityStreamingContext : public FGCObject
{
public:
	enum class EResult : uint32
	{
		Failed,
		Succeeded,
		Canceled
	};

	struct FAsyncLoadCompletionDelegate
	{
		using DelegateType = TTSDelegate<void(EResult)>;
		DelegateType Delegate;

		FAsyncLoadCompletionDelegate& SetDelegate(DelegateType InDelegate) { Delegate = MoveTemp(InDelegate); return *this; }
	};

	struct FAsyncLoadSerializedDelegate
	{
		using DelegateType = TTSDelegate<void(EResult)>;
		DelegateType Delegate;		

		FAsyncLoadSerializedDelegate& SetDelegate(DelegateType InDelegate) { Delegate = MoveTemp(InDelegate); return *this; }
	};

	struct FAsyncLoadRequest
	{
		FName PackageToLoad;
		EPackageFlags PackageFlags = PKG_None;
#if WITH_EDITOR
		int32 PIEInstanceID = INDEX_NONE;
#endif // WITH_EDITOR
		bool bNeedInstancingContext = false;
	};

	/**
	 * Prepare the streaming context with all the required data.
	 * @param	InAsyncLoadRequests		List of packages to async load.
	 * @param	InContextName			Context name for garbage collection and debugging.
	 */
	FEntityStreamingContext(const TArray<FAsyncLoadRequest>& InAsyncLoadRequests, const TCHAR* InContextName);

	~FEntityStreamingContext();

	/**
	 * Initiate the loading requests of this context.
	 * @param	InCompletionDelegate	Completion delegate to invoke (on the game thread) when all load requests are completed.
	 * @param	InSerializedDelegate	Serialized delegate to invoke (on the loading thread) when all load requests are serialized (but still not post-loaded).
	 * @param	InInstancingContext		Optional instancing context used to load entities if the world is instanced.
	 * @param	InitialBatchSize		Initial load requests batch size to allow multiple in-flight load requests to maximize throughput.
	 */
	void AsyncLoad(FAsyncLoadCompletionDelegate InCompletionDelegate, FAsyncLoadSerializedDelegate InSerializedDelegate, const FLinkerInstancingContext* InInstancingContext = nullptr, uint32 InInitialBatchSize = 8);
	
	/**
	 * Cancel the pending loading requests for this context and will invoke the completion delegate (on the game thread) with EResult::Canceled.
	 */
	void Cancel();

	/**
	 * Stops the progress callbacks of the loader from reaching this context, and returns once none of them is running. The loads in flight
	 * carry on without it, and the serialized delegate is not invoked anymore. The destructor does this: call it first to learn whether the
	 * serialized delegate was invoked before it is too late for it to be.
	 * @return	True if the serialized delegate was invoked.
	 */
	bool Abandon();

	const UPackage* GetLoadedPackage(FName InPackageName) const
	{
		check(bIsCompleted);
		return LoadedPackages[InPackageName];
	}

	const TArray<TObjectPtr<UObject>>& GetLoadedObjects() const
	{
		check(bIsCompleted);
		return LoadedObjects;
	}

	const FLinkerInstancingContext* GetInstancingContext() const
	{
		return InstancingContext;
	}

private:
	void MakeProgress(FLoadPackageAsyncProgressParams& InParams);

	void NotifySerialized();

	void NotifyCompleted();

	bool KickNextLoadingRequest();

	void SetResult(EResult InResult);

	//~Begin FGCObject interface
	virtual void AddReferencedObjects(FReferenceCollector& InCollector) override;
	virtual FString GetReferencerName() const override;
	//~End FGCObject interface

	/** ThreadId of the initialization caller. */
	uint32 InitThreadId = MAX_uint32;

	/** Whether this streaming context is completed, meaning all async loading requests have been completed. */
	bool bIsCompleted = false;

	/** List of packages to load */
	TArray<FAsyncLoadRequest> AsyncLoadRequests;

	/** Map of loaded packages, so the owner of this context can lookup loaded objects. */
	TMap<FName, TObjectPtr<const UPackage>> LoadedPackages;

	/** Number of in-flight loading requests for completion, Will be incremented in the loading thread and decremented in the game thread. */
	std::atomic<int32> NumLoadingRequests = 0;

	/** Number of in-flight loading requests for serialization. Will be mainly accessed on the loading and potentially game thread. */
	std::atomic<int32> NumSerializeRequests = 0;

	/** True once the serialized delegate was invoked. */
	std::atomic<bool> bSerializedNotified = false;

	/** Result of the streaming context when done,canceled or aborted du to errors. */
	std::atomic<EResult> Result = EResult::Succeeded;

	/** The instancing context used when loading entities (assets are never instanced). */
	const FLinkerInstancingContext* InstancingContext = nullptr;

	/**
	 * Shared with the progress delegate. The loader keeps that delegate for as long as a request is in flight, which can be longer than this
	 * context lives, and invokes it from the loading thread and the game thread.
	 */
	struct FCallbackGate
	{
		/** Held while a progress callback runs. Recursive: a completion delegate can destroy the context it was invoked from. */
		FCriticalSection Mutex;

		/** Null once the context abandoned its loads. */
		FEntityStreamingContext* Context = nullptr;
	};

	TSharedPtr<FCallbackGate, ESPMode::ThreadSafe> CallbackGate;

	/** The progress delegate used to track progress of all loading requests. */
	TSharedPtr<FLoadPackageAsyncProgressDelegate> ProgressDelegate;

	/** The completion delegate that will be invoked from the game thread when all loading requets are completed. */
	TUniquePtr<FAsyncLoadCompletionDelegate> CompletionDelegate;

	/** The serialized delegate that will be invoked from the loading thread when all loading requets are serialized (but not post-loaded). */
	TUniquePtr<FAsyncLoadSerializedDelegate> SerializedDelegate;

	/** Array of loaded objects to keep alive until the context is destroyed. */
	TArray<TObjectPtr<UObject>> LoadedObjects;

	/** Game thread handle for the delayed fully loaded delegate invokation. */
	FTSTicker::FDelegateHandle MakeProgressHandle;

	/** Context name, used for debugging and garbage reference collector. */
	const FString ContextName;
};