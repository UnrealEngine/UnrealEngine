// Copyright Epic Games, Inc. All Rights Reserved.

#include "Delegates/DelegateBase.h"

#if UE_DELEGATE_CHECK_LIFETIME
#include "Modules/ModuleManager.h"

DEFINE_LOG_CATEGORY_STATIC(LogDelegates, Log, All);

struct FDelegateRegistration
{
	FDelegateRegistration(FDelegateHandle InRegisteredHandle, FName InRegisteredFunctionName)
		: RegisteredHandle(InRegisteredHandle), RegisteredFunctionName(InRegisteredFunctionName)
	{}

	FDelegateHandle RegisteredHandle;
	FName RegisteredFunctionName;
};

using FMulticastRegistrations = TArray<FDelegateRegistration>;
using FMulticastModuleUsers = TMap<FName, FMulticastRegistrations>;

static FCriticalSection GLiveMulticastSetLock;
static TMap<FMulticastDelegateSafetyLayer*, FMulticastModuleUsers> GLiveMulticastMap;
static TAtomic<bool> GIsRemovingDelegates = false;

static bool GEnableDelegateLifetimeChecks = !UE_BUILD_SHIPPING;
static FAutoConsoleVariableRef EnableDelegateLifetimeChecksCVar(
	TEXT("Delegates.EnableDelegateLifetimeChecks"),
	GEnableDelegateLifetimeChecks,
	TEXT("When set, enable the lifetime checking and automatic unregistration of delegates subscribed to multicast delegates."),
	ECVF_Default);

TMpscQueue<FMulticastDelegateSafetyLayer*>& GDestroyedMulticastQueue()
{
	static TMpscQueue<FMulticastDelegateSafetyLayer*> StaticQueue;
	return StaticQueue;
}

FMulticastDelegateSafetyLayer::~FMulticastDelegateSafetyLayer()
{
	if (GEnableDelegateLifetimeChecks)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(~FMulticastDelegateSafetyLayer);

		checkf(!GIsRemovingDelegates, TEXT("Multicast destruction during delegate lifetime checks is unsafe!"));
		GDestroyedMulticastQueue().Enqueue(this);
	}
}

void FMulticastDelegateSafetyLayer::RegisterDelegateInstance(FDelegateHandle DelegateHandle, FName ModuleName, FName CallsiteName)
{
	if (GEnableDelegateLifetimeChecks)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(RegisterDelegateInstance);

		if (ModuleName != NAME_None)
		{
			FScopeLock Lock(&GLiveMulticastSetLock);
			FMulticastModuleUsers& MulticastModuleUsers = GLiveMulticastMap.FindOrAdd(this);
			FMulticastRegistrations& MulticastRegistrations = MulticastModuleUsers.FindOrAdd(ModuleName);
			MulticastRegistrations.Emplace(FDelegateRegistration(DelegateHandle, CallsiteName));
		}
	}
}

static void RemoveDestroyedMulticastsFromLiveSet()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(RemoveDestroyedMulticastsFromLiveSet);

	FScopeLock Lock(&GLiveMulticastSetLock);

	FMulticastDelegateSafetyLayer* MulticastToDequeue;
	while (GDestroyedMulticastQueue().Dequeue(MulticastToDequeue))
	{
		GLiveMulticastMap.Remove(MulticastToDequeue);
	}
}

void FMulticastDelegateSafetyLayer::RemoveAllDelegatesInModules(TConstArrayView<FName> ModuleNames)
{
	if (GEnableDelegateLifetimeChecks)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(RemoveAllDelegatesInModules);

		int32 RemovedCount = 0;
		int32 PendingDestroyedMulticastsCount = 0;

		RemoveDestroyedMulticastsFromLiveSet();

		FScopeLock Lock(&GLiveMulticastSetLock);

		// First, remove all flushed multicasts. After this point, we won't check for more and assume no multicasts is destroyed in this time frame.
		// This should be a safe assumption because almost all multicasts use the default unsafe policy, but it is checked in the destructor anyway.
		GIsRemovingDelegates = true;

		{
			TRACE_CPUPROFILER_EVENT_SCOPE(RemoveAllDelegatesInModules/Flush);

			FMulticastDelegateSafetyLayer* MulticastToDequeue;
			while (GDestroyedMulticastQueue().Dequeue(MulticastToDequeue))
			{
				GLiveMulticastMap.Remove(MulticastToDequeue);
				PendingDestroyedMulticastsCount++;
			}
		}

		// Now find all live delegate registrations for each of those modules, report them, and suppress them if needed.
		for (auto LiveMulticastIt = GLiveMulticastMap.CreateIterator(); LiveMulticastIt; ++LiveMulticastIt)
		{
			FMulticastDelegateSafetyLayer* Multicast = LiveMulticastIt.Key();
			FMulticastModuleUsers& MulticastModuleUsers = LiveMulticastIt.Value();

			for (FName ModuleName : ModuleNames)
			{
				if (const FMulticastRegistrations* MulticastRegistrations = MulticastModuleUsers.Find(ModuleName))
				{
					for (const FDelegateRegistration& DelegateRegistration : *MulticastRegistrations)
					{
						if (Multicast->RemoveDelegateInstanceWrapper(DelegateRegistration.RegisteredHandle))
						{
							const FString ReportedMessage = FString::Printf(TEXT("stale delegate in %s: %s"), *ModuleName.ToString(), *DelegateRegistration.RegisteredFunctionName.ToString());
							UE_LOG(LogDelegates, Error, TEXT("RemoveAllDelegatesInModules: %s"), *ReportedMessage);
							ensureAlwaysMsgf(false, TEXT("%s"), *ReportedMessage);
							RemovedCount++;
						}
					}

					MulticastModuleUsers.Remove(ModuleName);
				}
			}

			if (MulticastModuleUsers.Num() == 0)
			{
				LiveMulticastIt.RemoveCurrent();
			}
		}

		GIsRemovingDelegates = false;

#if !UE_BUILD_SHIPPING

		int32 TrackedDelegateInstances = 0;
		size_t AllocatedSize = GLiveMulticastMap.GetAllocatedSize();
		for (const TPair<FMulticastDelegateSafetyLayer*, FMulticastModuleUsers>& LiveMulticast : GLiveMulticastMap)
		{
			AllocatedSize += LiveMulticast.Value.GetAllocatedSize();
			for (const TPair<FName, FMulticastRegistrations>& MulticastModuleUser : LiveMulticast.Value)
			{
				TrackedDelegateInstances += MulticastModuleUser.Value.Num();
				AllocatedSize += MulticastModuleUser.Value.GetAllocatedSize();
			}
		}

		UE_LOG(LogDelegates, Verbose, TEXT("RemoveAllDelegatesInModules: %d multicasts, %d in queue, %d instances, %dKB used for tracking"),
			GLiveMulticastMap.Num(), PendingDestroyedMulticastsCount, TrackedDelegateInstances, AllocatedSize / 1024);

#endif // !UE_BUILD_SHIPPING
	}
}

#endif // UE_DELEGATE_CHECK_LIFETIME

void* UE::Core::Private::DelegateAllocate(size_t Size, FDelegateAllocation& Allocation)
{
	int32 NewDelegateSize = FMath::DivideAndRoundUp((int32)Size, (int32)sizeof(FAlignedInlineDelegateType));
	if (Allocation.DelegateSize != NewDelegateSize)
	{
		Allocation.DelegateAllocator.ResizeAllocation(0, NewDelegateSize, sizeof(FAlignedInlineDelegateType));
		Allocation.DelegateSize = NewDelegateSize;
	}

	return Allocation.DelegateAllocator.GetAllocation();
}
