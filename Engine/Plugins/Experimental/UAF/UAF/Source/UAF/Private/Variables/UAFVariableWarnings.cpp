// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Variables/UAFVariableWarnings.h"

#include "Async/Mutex.h"
#include "Async/UniqueLock.h"
#include "Containers/Set.h"
#include "Engine/World.h"
#include "HAL/PlatformTLS.h"
#include "Templates/Tuple.h"
#include "UObject/ObjectKey.h"
#include "Variables/AnimNextVariableReference.h"

#include <atomic>

namespace UE::UAF::Private
{
	using FVariableWarningKey = TTuple<EVariableWarning, FObjectKey, FObjectKey, FName>;

	static UE::FMutex GVariableWarningLock;
	static TSet<FVariableWarningKey> GWarnedVariables;

	// Incremented on every reset, so each thread knows to clear its cache
	static std::atomic<uint32> GVariableWarningGeneration = 0;

	// Each thread remembers the warnings it has seen, so a warning that repeats every update doesn't take the shared lock
	struct FThreadVariableWarningCache
	{
		TSet<FVariableWarningKey> Warned;
		uint32 Generation = 0;
	};

	static FDelegateHandle GPostWorldInitializationHandle;
}

namespace UE::UAF
{
	bool ShouldWarnOnce(EVariableWarning InWarning, const UObject* InAsset, const FAnimNextVariableReference& InVariable)
	{
		using namespace UE::UAF::Private;

		const FVariableWarningKey Key(InWarning, FObjectKey(InAsset), FObjectKey(InVariable.GetObject()), InVariable.GetName());

		// The cache isn't trivially destructible, and the module can be unloaded while threads that used it still run
		UE_MODULE_SAFE_THREAD_LOCAL(FThreadVariableWarningCache, ThreadCache);
		const uint32 Generation = GVariableWarningGeneration.load(std::memory_order_acquire);
		if (ThreadCache.Generation != Generation)
		{
			ThreadCache.Warned.Reset();
			ThreadCache.Generation = Generation;
		}

		// Look the key up before adding it, because TSet::Add builds an element even when the key is already in the set.
		const uint32 KeyHash = GetTypeHash(Key);
		if (ThreadCache.Warned.ContainsByHash(KeyHash, Key))
		{
			return false;
		}
		ThreadCache.Warned.AddByHash(KeyHash, Key);

		// Another thread may have warned already
		UE::TUniqueLock Lock(GVariableWarningLock);
		bool bAlreadyWarned = false;
		GWarnedVariables.Add(Key, &bAlreadyWarned);
		return !bAlreadyWarned;
	}

	void ResetVariableWarnings()
	{
		using namespace UE::UAF::Private;

		UE::TUniqueLock Lock(GVariableWarningLock);
		GWarnedVariables.Reset();
		GVariableWarningGeneration.fetch_add(1, std::memory_order_release);
	}

	void InitVariableWarnings()
	{
		using namespace UE::UAF::Private;

		GPostWorldInitializationHandle = FWorldDelegates::OnPostWorldInitialization.AddLambda([](UWorld*, const UWorld::InitializationValues)
		{
			ResetVariableWarnings();
		});
	}

	void DestroyVariableWarnings()
	{
		using namespace UE::UAF::Private;

		FWorldDelegates::OnPostWorldInitialization.Remove(GPostWorldInitializationHandle);
		GPostWorldInitializationHandle.Reset();
	}
}
