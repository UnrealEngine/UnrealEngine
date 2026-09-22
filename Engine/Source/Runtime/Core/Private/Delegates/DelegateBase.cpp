// Copyright Epic Games, Inc. All Rights Reserved.

#include "Delegates/DelegateBase.h"

#if UE_DELEGATE_CHECK_LIFETIME
#include "Containers/TransactionallySafeMpscQueue.h"
#include "HAL/IConsoleManager.h"
#include "Misc/ScopeLock.h"
#include "Misc/TransactionallySafeCriticalSection.h"
#include "Modules/ModuleManager.h"

DEFINE_LOG_CATEGORY_STATIC(LogDelegates, Log, All);

struct FTrackedDelegateEntry
{
	FTrackedDelegateEntry(void* InDelegateAddress, FName InCallingFunctionName)
		: DelegateAddress(InDelegateAddress)
		, CallingFunctionName(InCallingFunctionName)
	{
	}

	void* DelegateAddress;
	FName CallingFunctionName;
};

using FDelegatesRegistrationsToCallingFunctions = TMap<FDelegateHandle, FTrackedDelegateEntry>;
using FMulticastRegistrationsPerModule = TMap<FName, FDelegatesRegistrationsToCallingFunctions>;

static bool GMulticastDelegateTrackerDataDestroyed = false;

struct FMulticastDelegateTrackerData
{
	~FMulticastDelegateTrackerData()
	{
		GMulticastDelegateTrackerDataDestroyed = true;
	}

	FMulticastRegistrationsPerModule LiveRegistrationsPerModule;
	FTransactionallySafeCriticalSection LiveRegistrationsPerModuleLock;
	TTransactionallySafeMpscQueue<FDelegateHandle> UnregisteredDelegates;
};

FMulticastDelegateTrackerData& GMulticastDelegateTrackerData()
{
	static FMulticastDelegateTrackerData StaticData;
	return StaticData;
}

static bool GEnableDelegateLifetimeChecks = !UE_BUILD_SHIPPING;
static FAutoConsoleVariableRef EnableDelegateLifetimeChecksCVar(
	TEXT("Delegates.EnableDelegateLifetimeChecks"),
	GEnableDelegateLifetimeChecks,
	TEXT("When set, enable the lifetime checking of module-bound delegate instances subscribed to multicast delegates."),
	ECVF_Default);

void FMulticastDelegateTracker::RegisterDelegateInstance(void* DelegateAddress, FDelegateHandle DelegateHandle, FName ModuleName, const ANSICHAR* CallingFunctionName)
{
	if (ModuleName != NAME_None && GEnableDelegateLifetimeChecks && !GMulticastDelegateTrackerDataDestroyed)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(RegisterDelegateInstance);

		FMulticastDelegateTrackerData& TrackerData = GMulticastDelegateTrackerData();

		UE::TScopeLock Lock(TrackerData.LiveRegistrationsPerModuleLock);
		FDelegatesRegistrationsToCallingFunctions& MulticastRegistrations = TrackerData.LiveRegistrationsPerModule.FindOrAdd(ModuleName);
		MulticastRegistrations.Add(DelegateHandle, FTrackedDelegateEntry(DelegateAddress, FName(CallingFunctionName)));
	}
}

void FMulticastDelegateTracker::UnregisterDelegateInstance(FDelegateHandle DelegateHandle)
{
	if (GEnableDelegateLifetimeChecks && !GMulticastDelegateTrackerDataDestroyed)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(UnregisterDelegateInstance);

		GMulticastDelegateTrackerData().UnregisteredDelegates.Enqueue(DelegateHandle);
	}
}

static void RemoveDestroyedMulticastsFromLiveSet()
{
	if (GMulticastDelegateTrackerDataDestroyed)
	{
		return;
	}

	TRACE_CPUPROFILER_EVENT_SCOPE(RemoveDestroyedMulticastsFromLiveSet);

	FMulticastDelegateTrackerData& TrackerData = GMulticastDelegateTrackerData();
	UE::TScopeLock Lock(TrackerData.LiveRegistrationsPerModuleLock);

	FDelegateHandle DelegateRegistrationToRemove;
	while (TrackerData.UnregisteredDelegates.Dequeue(DelegateRegistrationToRemove))
	{
		for (TPair<FName, FDelegatesRegistrationsToCallingFunctions>& ModuleAndRegistrations : TrackerData.LiveRegistrationsPerModule)
		{
			if (FTrackedDelegateEntry* FoundEntry = ModuleAndRegistrations.Value.Find(DelegateRegistrationToRemove))
			{
				UE_LOGF(LogDelegates, Verbose, "unregistered from %ls: %ls", *ModuleAndRegistrations.Key.ToString(), *FoundEntry->CallingFunctionName.ToString());
				ModuleAndRegistrations.Value.Remove(DelegateRegistrationToRemove);
				break;
			}
		}
	}
}

bool FMulticastDelegateTracker::CheckForStaleDelegatesInModules(TConstArrayView<FName> ModuleNames)
{
	bool bSuccessful = true;

	if (GEnableDelegateLifetimeChecks && !GMulticastDelegateTrackerDataDestroyed)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(CheckForStaleDelegatesInModules);

		RemoveDestroyedMulticastsFromLiveSet();

		FMulticastDelegateTrackerData& TrackerData = GMulticastDelegateTrackerData();
		UE::TScopeLock Lock(TrackerData.LiveRegistrationsPerModuleLock);

		// Now find all live delegate registrations for each of those modules, and report them
		for (FName ModuleName : ModuleNames)
		{
			if (FDelegatesRegistrationsToCallingFunctions* Registrations = TrackerData.LiveRegistrationsPerModule.Find(ModuleName))
			{
				for (const TPair<FDelegateHandle, FTrackedDelegateEntry>& DelegateRegistration : *Registrations)
				{
					const FTrackedDelegateEntry& Entry = DelegateRegistration.Value;
					const FString ReportedMessage = FString::Printf(TEXT("stale delegate %p in %s: %s"), Entry.DelegateAddress, *ModuleName.ToString(), *Entry.CallingFunctionName.ToString());
					UE_LOGF(LogDelegates, Error, "%ls", *ReportedMessage);
					ensureAlwaysMsgf(false, TEXT("%s"), *ReportedMessage);
					bSuccessful = false;
				}
			}
		}

		// Clear tracking data for every module we've checked so far
		for (FName ModuleName : ModuleNames)
		{
			TrackerData.LiveRegistrationsPerModule.Remove(ModuleName);
		}

#if !UE_BUILD_SHIPPING

		int32 TrackedDelegateInstances = 0;
		size_t AllocatedSize = TrackerData.LiveRegistrationsPerModule.GetAllocatedSize();
		for (const TPair<FName, FDelegatesRegistrationsToCallingFunctions>& ModuleAndRegistrations : TrackerData.LiveRegistrationsPerModule)
		{
			AllocatedSize += ModuleAndRegistrations.Value.GetAllocatedSize();
			TrackedDelegateInstances += ModuleAndRegistrations.Value.Num();
		}

		UE_LOGF(LogDelegates, Verbose, "CheckForStaleDelegatesInModules: %d modules, %d tracked registrations, %" SIZE_T_FMT "KB used for tracking",
			TrackerData.LiveRegistrationsPerModule.Num(), TrackedDelegateInstances, AllocatedSize / 1024);

#endif // !UE_BUILD_SHIPPING
	}

	return bSuccessful;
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
