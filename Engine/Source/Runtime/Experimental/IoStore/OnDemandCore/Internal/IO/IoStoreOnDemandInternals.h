// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Async/Mutex.h"
#include "Containers/PagedArray.h"
#include "IO/IoStoreOnDemand.h"
#include "HAL/PlatformTime.h"

#ifndef WITH_IOSTORE_ONDEMAND_TESTS
#define WITH_IOSTORE_ONDEMAND_TESTS 0
#endif

#define UE_API IOSTOREONDEMANDCORE_API

namespace UE::IoStore
{

///////////////////////////////////////////////////////////////////////////////
struct FOnDemandWeakContentHandle
{
	inline bool operator==(const FOnDemandWeakContentHandle& Other) const
	{
		return HandleId == Other.HandleId;
	}

	inline bool operator!=(const FOnDemandWeakContentHandle& Other) const
	{
		return HandleId != Other.HandleId;
	}

	inline friend uint32 GetTypeHash(const FOnDemandWeakContentHandle& Handle)
	{
		return GetTypeHash(Handle.HandleId);
	}

	UE_API static FOnDemandWeakContentHandle FromUnsafeHandle(UPTRINT HandleId);

	UPTRINT			HandleId = 0;
	FSharedString	DebugName;
};

///////////////////////////////////////////////////////////////////////////////
class FOnDemandInternalContentHandle
{
public:
	FOnDemandInternalContentHandle();

	FOnDemandInternalContentHandle(FSharedString InDebugName);

	UE_API ~FOnDemandInternalContentHandle();

	UPTRINT HandleId() const { return UPTRINT(this); }

	FSharedString			DebugName;
	FWeakOnDemandIoStore	IoStore;
};

////////////////////////////////////////////////////////////////////////////////
class FOnDemandInternalInstallRequest
{
public:
	using EStatus = FOnDemandRequest::EStatus;
	
	explicit FOnDemandInternalInstallRequest(UPTRINT InInstallerRequest)
		: InstallerRequest(InInstallerRequest) { }

	UPTRINT					InstallerRequest = 0;
	std::atomic<EStatus>	Status{EStatus::Pending};
};

////////////////////////////////////////////////////////////////////////////////
class IOnDemandInternalHttpStats
{
public:
	enum { SAMPLE_COUNT = FOnDemandHttpStats::SAMPLE_COUNT };
	virtual ~IOnDemandInternalHttpStats() = default;
	virtual uint32 GetRecvKiBps() const = 0;
	virtual void GetRecvKiBps(uint32 (&Out)[SAMPLE_COUNT]) const = 0;
	virtual uint32 GetTotalRecvKiB() const = 0;
	virtual uint32 GetTimeToFirstByteMs() const = 0;
};

#if !UE_BUILD_SHIPPING
struct FOnDemandContentInstallReplay
{
	// TODO: record mounting/unmounting containers

	struct FContentHandleEventData
	{
		FString DebugName;
	};

	struct FContentHandleDestroyedEventData
	{
		int64 ContentHandleEventId = -1;
	};

	struct FInstallEventData
	{
		FString MountId;
		TArray<FString> TagSets;
		TArray<FPackageId> PackageIds;
		int64 ContentHandleEventId = -1;
		int32 Priority = 0;
		EOnDemandInstallOptions Options = EOnDemandInstallOptions::None;
	};

	struct FCancelInstallEventData
	{
		int64 InstallEventId = -1;
	};

	struct FUpdatePriorityEventData
	{
		int64 InstallEventId = -1;
		int32 NewPriority = 0;
	};

	struct FInstallDestroyedEventData
	{
		int64 InstallEventId = 0;
	};

	using FEventVariant = TVariant<
		FContentHandleEventData,
		FContentHandleDestroyedEventData,
		FInstallEventData,
		FCancelInstallEventData,
		FUpdatePriorityEventData,
		FInstallDestroyedEventData>;

	struct FEvent
	{
		int64 TimeOffset = 0; // Time since start of replay
		FEventVariant EventData;
	};

	TArray<FEvent> Events;
};

class FOnDemandContentInstallReplayRecorder
{
private:
	static FOnDemandContentInstallReplayRecorder* Instance;

public:
	UE_API static FOnDemandContentInstallReplayRecorder* Get();

	UE_API static void StartRecording(FOnDemandContentInstallReplayRecorder* InInstance);

	UE_API TValueOrError<FOnDemandContentInstallReplay, void> StopRecording();

	// Records the public content handle, no the internal implementation
	UE_API void RecordContentHandle(UPTRINT HandleId, FString&& DebugName);

	UE_API void RecordContentHandleDestroyed(UPTRINT HandleId);

	UE_API void RecordInstall(
		UPTRINT RequestId,
		UPTRINT HandleId,
		const FString& MountId,
		const TArray<FString>& TagSets,
		const TArray<FPackageId>& PackageIds,
		int32 Priority,
		EOnDemandInstallOptions Options);

	UE_API void RecordInstall(
		UPTRINT RequestId,
		UPTRINT HandleId,
		FString&& MountId,
		TArray<FString>&& TagSets,
		TArray<FPackageId>&& PackageIds,
		int32 Priority,
		EOnDemandInstallOptions Options);

	UE_API void RecordCancel(UPTRINT RequestId);

	UE_API void RecordUpdatePriority(UPTRINT RequestId, int32 NewPriority);

	UE_API void RecordInstallDestroyed(UPTRINT RequestId);

	bool IsValid() const { return bValid; }

private:
	void StartRecordingInternal();

	void Reset();

	int64 GetTimeOffset() const;

	template<typename EventType>
	int64 AddEvent(EventType&& InEvent)
	{
		const int64 TimeOffset = GetTimeOffset();
		const int64 EventIndex = Events.Add(
			FOnDemandContentInstallReplay::FEvent
			{
				.TimeOffset = TimeOffset,
				.EventData = FOnDemandContentInstallReplay::FEventVariant(
					TInPlaceType<EventType>(), MoveTemp(InEvent))
			}
		);
		return EventIndex;
	}

private:

	FMutex Mutex;

	struct FContentHandleRecord
	{
		int64 EventIndex = -1;
		uint64 RefCount = 0;
	};

	TMap<UPTRINT, FContentHandleRecord> ContentHandleEventToIndex;
	TMap<UPTRINT, int64> InstallEventToIndex;
	TPagedArray<FOnDemandContentInstallReplay::FEvent, 4096> Events;
	FDateTime StartTime;
	bool bValid = true;
};
#endif // !UE_BUILD_SHIPPING

} // namespace UE::IoStore

////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
UE_API FString LexToString(const UE::IoStore::FOnDemandInternalContentHandle& Handle);

#undef UE_API
