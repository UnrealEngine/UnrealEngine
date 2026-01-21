// Copyright Epic Games, Inc. All Rights Reserved.

#include "IO/IoStoreOnDemandInternals.h"

#include "Async/UniqueLock.h"
#include "Logging/StructuredLog.h"

namespace UE::IoStore
{

////////////////////////////////////////////////////////////////////////////////
void FOnDemandMountResult::LogResult()
{
	if (!Status.IsOk())
	{
		UE_CLOGFMT(Status.GetErrorCode() != EIoErrorCode::PendingHostGroup, LogIas, Error, "Failed to mount TOC for '{0}', reason '{1}'", MountId, Status);
		UE_CLOGFMT(Status.GetErrorCode() == EIoErrorCode::PendingHostGroup, LogIas, Log, "Failed to mount TOC for '{0}', reason '{1}'", MountId, Status);
	}
}

///////////////////////////////////////////////////////////////////////////////
FOnDemandWeakContentHandle FOnDemandWeakContentHandle::FromUnsafeHandle(UPTRINT HandleId)
{
	FOnDemandInternalContentHandle& ContentHandle = *reinterpret_cast<FOnDemandInternalContentHandle*>(HandleId);
	return FOnDemandWeakContentHandle
	{
		.HandleId	= HandleId,
		.DebugName	= ContentHandle.DebugName
	};
}

FOnDemandInternalContentHandle::FOnDemandInternalContentHandle()
	: FOnDemandInternalContentHandle(FSharedString(TEXT("NoName")))
{
}

FOnDemandInternalContentHandle::FOnDemandInternalContentHandle(FSharedString InDebugName)
	: DebugName(MoveTemp(InDebugName))
{
}

///////////////////////////////////////////////////////////////////////////////
FOnDemandInternalContentHandle::~FOnDemandInternalContentHandle()
{
	if (TSharedPtr<IOnDemandIoStore, ESPMode::ThreadSafe> Pinned = IoStore.Pin(); Pinned.IsValid())
	{
		Pinned->ReleaseContent(*this);
	}
}

///////////////////////////////////////////////////////////////////////////////
FOnDemandContentHandle::FOnDemandContentHandle()
{
}

FOnDemandContentHandle::~FOnDemandContentHandle()
{
#if !UE_BUILD_SHIPPING
	if (IsValid())
	{
		if (FOnDemandContentInstallReplayRecorder* Recorder = FOnDemandContentInstallReplayRecorder::Get())
		{
			Recorder->RecordContentHandleDestroyed(Handle->HandleId());
		}
	}
#endif // !UE_BUILD_SHIPPING
}

FOnDemandContentHandle::FOnDemandContentHandle(const FOnDemandContentHandle& Other)
	: Handle(Other.Handle)
{
#if !UE_BUILD_SHIPPING
	if (IsValid())
	{
		if (FOnDemandContentInstallReplayRecorder* Recorder = FOnDemandContentInstallReplayRecorder::Get())
		{
			Recorder->RecordContentHandle(Handle->HandleId(), FString()); // Only need to record debug name on first creation
		}
	}
#endif // !UE_BUILD_SHIPPING
}

FOnDemandContentHandle& FOnDemandContentHandle::operator=(const FOnDemandContentHandle& Other)
{
	if (this == &Other)
	{
		return *this;
	}

#if !UE_BUILD_SHIPPING
	FOnDemandContentInstallReplayRecorder* Recorder = FOnDemandContentInstallReplayRecorder::Get();
	if (IsValid() && Recorder)
	{
		Recorder->RecordContentHandleDestroyed(Handle->HandleId());
	}
#endif // !UE_BUILD_SHIPPING

	Handle = Other.Handle;

#if !UE_BUILD_SHIPPING
	if (IsValid() && Recorder)
	{
		Recorder->RecordContentHandle(Handle->HandleId(), FString()); // Only need to record debug name on first creation
	}
#endif // !UE_BUILD_SHIPPING

	return *this;
}

FOnDemandContentHandle& FOnDemandContentHandle::operator=(FOnDemandContentHandle&& Other)
{
	if (this == &Other)
	{
		return *this;
	}

#if !UE_BUILD_SHIPPING
	if (IsValid())
	{
		if (FOnDemandContentInstallReplayRecorder* Recorder = FOnDemandContentInstallReplayRecorder::Get())
		{
			Recorder->RecordContentHandleDestroyed(Handle->HandleId());
		}
	}
#endif // !UE_BUILD_SHIPPING

	Handle = MoveTemp(Other.Handle);

	return *this;
}

FOnDemandContentHandle FOnDemandContentHandle::Create()
{
	FOnDemandContentHandle NewHandle;
	NewHandle.Handle = MakeShared<FOnDemandInternalContentHandle, ESPMode::ThreadSafe>();

#if !UE_BUILD_SHIPPING
	FSharedString DebugName = NewHandle.Handle->DebugName;
	if (FOnDemandContentInstallReplayRecorder* Recorder = FOnDemandContentInstallReplayRecorder::Get())
	{
		Recorder->RecordContentHandle(NewHandle.Handle->HandleId(), FString::ConstructFromPtrSize(*DebugName, DebugName.Len()));
	}
#endif // !UE_BUILD_SHIPPING

	return NewHandle;
}

FOnDemandContentHandle FOnDemandContentHandle::Create(FSharedString DebugName)
{
	FOnDemandContentHandle NewHandle;
	NewHandle.Handle = MakeShared<FOnDemandInternalContentHandle, ESPMode::ThreadSafe>(DebugName);

#if !UE_BUILD_SHIPPING
	if (FOnDemandContentInstallReplayRecorder* Recorder = FOnDemandContentInstallReplayRecorder::Get())
	{
		Recorder->RecordContentHandle(NewHandle.Handle->HandleId(), FString::ConstructFromPtrSize(*DebugName, DebugName.Len()));
	}
#endif // !UE_BUILD_SHIPPING

	return NewHandle;
}

FOnDemandContentHandle FOnDemandContentHandle::Create(FStringView DebugName)
{
	return Create(FSharedString(DebugName));
}

FString LexToString(const FOnDemandContentHandle& Handle)
{
	return Handle.IsValid() ? ::LexToString(*Handle.Handle) : TEXT("Invalid");
}

///////////////////////////////////////////////////////////////////////////////
FOnDemandInstallRequest::FOnDemandInstallRequest()
{
}

FOnDemandInstallRequest::FOnDemandInstallRequest(FWeakOnDemandIoStore InIoStore, FSharedInternalInstallRequest InternalRequest)
	: IoStore(InIoStore)
	, Request(InternalRequest)
{
	// Unfortunately, request creation is recorded by FOnDemandContentInstaller::FRequest::FInstall::FInstall()
	// because some of the information needed for the replay event is type erased and we don't have access to it here.
	// Luckily, this is a move only type, so there are no other places that RecordInstall() needs to be called.
}

FOnDemandInstallRequest::~FOnDemandInstallRequest()
{
#if !UE_BUILD_SHIPPING
	if (Request)
	{
		if (FOnDemandContentInstallReplayRecorder* Recorder = FOnDemandContentInstallReplayRecorder::Get())
		{
			Recorder->RecordInstallDestroyed(UPTRINT(Request.Get()));
		}
	}
#endif // !UE_BUILD_SHIPPING
}

FOnDemandInstallRequest::FOnDemandInstallRequest(FOnDemandInstallRequest&& Other)
	: IoStore(MoveTemp(Other.IoStore))
	, Request(MoveTemp(Other.Request))
{
}

FOnDemandInstallRequest& FOnDemandInstallRequest::operator=(FOnDemandInstallRequest&& Other)
{
	Request = MoveTemp(Other.Request);
	IoStore = MoveTemp(Other.IoStore);
	return *this;
}

FOnDemandInstallRequest::EStatus FOnDemandInstallRequest::GetStatus() const
{
	return Request.IsValid() ? Request->Status.load(std::memory_order_relaxed) : EStatus::None; 
}

void FOnDemandInstallRequest::Cancel()
{
	if (IsPending())
	{
		if (TSharedPtr<IOnDemandIoStore, ESPMode::ThreadSafe> Pinned = IoStore.Pin(); Pinned.IsValid())
		{
			Pinned->CancelInstallRequest(Request);

#if !UE_BUILD_SHIPPING
			if (FOnDemandContentInstallReplayRecorder* Recorder = FOnDemandContentInstallReplayRecorder::Get())
			{
				Recorder->RecordCancel(UPTRINT(Request.Get()));
			}
#endif // !UE_BUILD_SHIPPING
		}
	}
}

void FOnDemandInstallRequest::UpdatePriority(int32 NewPriority)
{
	if (IsPending())
	{
		if (TSharedPtr<IOnDemandIoStore, ESPMode::ThreadSafe> Pinned = IoStore.Pin(); Pinned.IsValid())
		{
			Pinned->UpdateInstallRequestPriority(Request, NewPriority);

#if !UE_BUILD_SHIPPING
			if (FOnDemandContentInstallReplayRecorder* Recorder = FOnDemandContentInstallReplayRecorder::Get())
			{
				Recorder->RecordUpdatePriority(UPTRINT(Request.Get()), NewPriority);
			}
#endif // !UE_BUILD_SHIPPING
		}
	}
}

#if !UE_BUILD_SHIPPING
FOnDemandContentInstallReplayRecorder* FOnDemandContentInstallReplayRecorder::Instance = nullptr;

FOnDemandContentInstallReplayRecorder* FOnDemandContentInstallReplayRecorder::Get()
{
	return FOnDemandContentInstallReplayRecorder::Instance;
}

void FOnDemandContentInstallReplayRecorder::StartRecording(FOnDemandContentInstallReplayRecorder* InInstance)
{
	// This should only be called by init, so no need to take the lock yet
	check(Instance == nullptr);
	Instance = InInstance;

	Instance->StartRecordingInternal();
}

void FOnDemandContentInstallReplayRecorder::StartRecordingInternal()
{
	TUniqueLock Lock(Mutex);

	Reset();
	StartTime = FDateTime::UtcNow();
}

TValueOrError<FOnDemandContentInstallReplay, void> FOnDemandContentInstallReplayRecorder::StopRecording()
{
	TUniqueLock Lock(Mutex);

	if (!IsValid())
	{
		Reset();
		return MakeError();
	}

	FOnDemandContentInstallReplay Replay;
	MoveTemp(Events).ToArray(Replay.Events);

	Reset();
	return MakeValue(MoveTemp(Replay));
}

void FOnDemandContentInstallReplayRecorder::RecordContentHandle(UPTRINT HandleId, FString&& DebugName)
{
	if (ensure(HandleId) == false)
	{
		// still valid but this shouldn't happen.
		return;
	}

	TUniqueLock Lock(Mutex);

	const int64 EventIndex = AddEvent(
		FOnDemandContentInstallReplay::FContentHandleEventData{ MoveTemp(DebugName) });

	FContentHandleRecord& Record = ContentHandleEventToIndex.FindOrAdd(HandleId, FContentHandleRecord{ EventIndex, 0 });
	++Record.RefCount;
}

void FOnDemandContentInstallReplayRecorder::RecordContentHandleDestroyed(UPTRINT HandleId)
{
	TUniqueLock Lock(Mutex);

	FContentHandleRecord* Record = ContentHandleEventToIndex.Find(HandleId);
	if (ensure(Record) == false)
	{
		bValid = false;
		return;
	}

	if (ensure(Record->RefCount != 0) == false)
	{
		bValid = false;
		return;
	}

	--Record->RefCount;

	if (Record->RefCount == 0)
	{
		int64 ContentHandleEventIndex = Record->EventIndex;
		ContentHandleEventToIndex.Remove(HandleId);

		AddEvent(FOnDemandContentInstallReplay::FContentHandleDestroyedEventData{ ContentHandleEventIndex });
	}
}

void FOnDemandContentInstallReplayRecorder::RecordInstall(
	UPTRINT RequestId, 
	UPTRINT HandleId, 
	const FString& MountId, 
	const TArray<FString>& TagSets, 
	const TArray<FPackageId>& PackageIds, 
	int32 Priority, 
	EOnDemandInstallOptions Options)
{
	RecordInstall(
		RequestId,
		HandleId,
		CopyTemp(MountId),
		CopyTemp(TagSets),
		CopyTemp(PackageIds),
		Priority,
		Options
	);
}

void FOnDemandContentInstallReplayRecorder::RecordInstall(
	UPTRINT RequestId,
	UPTRINT HandleId,
	FString&& MountId,
	TArray<FString>&& TagSets,
	TArray<FPackageId>&& PackageIds,
	int32 Priority,
	EOnDemandInstallOptions Options)
{
	if (ensure(RequestId) == false)
	{
		// still valid but this shouldn't happen.
		return;
	}

	TUniqueLock Lock(Mutex);

	int64 ContentHandleEventIndex = -1;
	if (HandleId)
	{
		// If the content handle is valid, it should exist in the lookup table
		FContentHandleRecord* Record = ContentHandleEventToIndex.Find(HandleId);
		if (ensure(Record) == false)
		{
			bValid = false;
			return;
		}

		ContentHandleEventIndex = Record->EventIndex;
	}

	// If the content handle is invalid, the install request will fail at runtime but the game
	// still made the request, so we will record it.

	const int64 EventIndex = AddEvent(
		FOnDemandContentInstallReplay::FInstallEventData
		{
			.MountId = MoveTemp(MountId),
			.TagSets = MoveTemp(TagSets),
			.PackageIds = MoveTemp(PackageIds),
			.ContentHandleEventId = ContentHandleEventIndex,
			.Priority = Priority,
			.Options = Options
		}
	);

	InstallEventToIndex.Add(RequestId, EventIndex);
}

void FOnDemandContentInstallReplayRecorder::RecordCancel(UPTRINT RequestId)
{
	TUniqueLock Lock(Mutex);

	const int64 InstallEventIndex = InstallEventToIndex.FindRef(RequestId, -1);
	if (ensure(InstallEventIndex >= 0) == false)
	{
		bValid = false;
		return;
	}

	AddEvent(FOnDemandContentInstallReplay::FCancelInstallEventData{ InstallEventIndex });
}

void FOnDemandContentInstallReplayRecorder::RecordUpdatePriority(UPTRINT RequestId, int32 NewPriority)
{
	TUniqueLock Lock(Mutex);

	const int64 InstallEventIndex = InstallEventToIndex.FindRef(RequestId, -1);
	if (ensure(InstallEventIndex >= 0) == false)
	{
		bValid = false;
		return;
	}

	AddEvent(FOnDemandContentInstallReplay::FUpdatePriorityEventData
	{
		.InstallEventId = InstallEventIndex,
		.NewPriority = NewPriority
	});
}

void FOnDemandContentInstallReplayRecorder::RecordInstallDestroyed(UPTRINT RequestId)
{
	TUniqueLock Lock(Mutex);

	int64 InstallEventIndex = -1;
	if (ensure(InstallEventToIndex.RemoveAndCopyValue(RequestId, InstallEventIndex)) == false)
	{
		bValid = false;
		return;
	}

	AddEvent(FOnDemandContentInstallReplay::FInstallDestroyedEventData{ InstallEventIndex });
}

void FOnDemandContentInstallReplayRecorder::Reset()
{
	ContentHandleEventToIndex.Empty();
	InstallEventToIndex.Empty();
	Events.Empty();
	StartTime = FDateTime();
	bValid = true;
}

int64 FOnDemandContentInstallReplayRecorder::GetTimeOffset() const
{
	const int64 TimeOffset = (FDateTime::UtcNow() - StartTime).GetTicks();
	return TimeOffset;
}
#endif // !UE_BUILD_SHIPPING

} // namespace UE::IoStore

////////////////////////////////////////////////////////////////////////////////
FString LexToString(const UE::IoStore::FOnDemandInternalContentHandle& Handle)
{
	return FString::Printf(TEXT("Id=0x%" UPTRINT_X_FMT " DebugName='%s'"), Handle.HandleId(), *Handle.DebugName);
}
