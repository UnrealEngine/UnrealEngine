// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "OnDemandContentInstallReplay.h"

#include "Async/UniqueLock.h"
#include "HAL/FileManager.h"
#include "Misc/DateTime.h"
#include "Misc/Paths.h"
#include "Misc/Timespan.h"

#if WITH_IOSTORE_ONDEMAND_TESTS
#include "Misc/ScopedTemporaryDirectory.h"
#include "OnDemandIoStore.h" // EOnDemandContainerFlags, only forward declared in the replay header
#include "TestHarness.h"
#include "TestMacros/Assertions.h"
#include <catch2/generators/catch_generators.hpp>
#endif

namespace UE::IoStore
{

////////////////////////////////////////////////////////////////////////////////
#if UE_ONDEMAND_INSTALL_REPLAY_ENABLED
const FGuid FOnDemandContentInstallReplay::CustomVersionGuid(0x945E86CB, 0x453E4132, 0x9F036DF2, 0x0D9A930E);

const uint8 FOnDemandContentInstallReplay::FHeader::MagicSequence[16] = { 'R', 'E', 'P', 'L', 'A', 'Y', 'I', 'N', 'S', 'T', 'A', 'L', 'L', 'H', 'D' };
const uint8 FOnDemandContentInstallReplay::FFooter::MagicSequence[16] = { 'R', 'E', 'P', 'L', 'A', 'Y', 'I', 'N', 'S', 'T', 'A', 'L', 'L', 'F', 'T' };

bool FOnDemandContentInstallReplay::FHeader::IsValid() const
{
	if (FMemory::Memcmp(&Magic, &FHeader::MagicSequence, sizeof(FHeader::MagicSequence)) != 0)
	{
		return false;
	}

	if (static_cast<uint32>(Version) > static_cast<uint32>(EVersion::Latest))
	{
		return false;
	}

	return true;
}

bool FOnDemandContentInstallReplay::FFooter::IsValid() const
{
	return FMemory::Memcmp(Magic, FFooter::MagicSequence, sizeof(FFooter::MagicSequence)) == 0;
}

FArchive& operator<<(FArchive& Ar, FOnDemandContentInstallReplay::FContentHandleEventData& EventData)
{
	Ar << EventData.DebugName;
	return Ar;
}

FArchive& operator<<(FArchive& Ar, FOnDemandContentInstallReplay::FContentHandleDestroyedEventData& EventData)
{
	Ar << EventData.ContentHandleEventId;
	return Ar;
}

FArchive& operator<<(FArchive& Ar, FOnDemandContentInstallReplay::FInstallEventData& EventData)
{
	Ar << EventData.MountId;
	Ar << EventData.TagSets;
	Ar << EventData.PackageIds;
	Ar << EventData.ContentHandleEventId;
	Ar << EventData.Priority;
	Ar << EventData.Options;
	return Ar;
}

FArchive& operator<<(FArchive& Ar, FOnDemandContentInstallReplay::FCancelInstallEventData& EventData)
{
	Ar << EventData.InstallEventId;
	return Ar;
}

FArchive& operator<<(FArchive& Ar, FOnDemandContentInstallReplay::FUpdatePriorityEventData& EventData)
{
	Ar << EventData.InstallEventId;
	Ar << EventData.NewPriority;
	return Ar;
}

FArchive& operator<<(FArchive& Ar, FOnDemandContentInstallReplay::FInstallDestroyedEventData& EventData)
{
	Ar << EventData.InstallEventId;
	return Ar;
}

FArchive& operator<<(FArchive& Ar, FOnDemandContentInstallReplay::FEvent& Event)
{
	Ar << Event.TimeOffset;
	Ar << Event.EventData;
	return Ar;
}

FArchive& operator<<(FArchive& Ar, FOnDemandContentInstallReplay::FInstallCompletedEventData& Event)
{
	Ar << Event.InstallEventId;
	Ar << Event.Result;
	Ar << Event.ErrorMessage;
	Ar << Event.ResolvedChunkCount;
	Ar << Event.TotalContentSize;
	Ar << Event.TotalInstallSize;
	Ar << Event.DownloadedSize;
	Ar << Event.ChunksToDownload;
	Ar << Event.ChunksDownloaded;
	Ar << Event.DurationMicroseconds;
	return Ar;
}

FArchive& operator<<(FArchive& Ar, FOnDemandContentInstallReplay::FInstallProcessedEventData& EventData)
{
	Ar << EventData.InstallEventId;
	return Ar;
}

FArchive& operator<<(FArchive& Ar, FOnDemandContentInstallReplay::FInstallExecutedEventData& EventData)
{
	Ar << EventData.InstallEventId;
	return Ar;
}

FArchive& operator<<(FArchive& Ar, FOnDemandContentInstallReplay::FMountRequestEventData& EventData)
{
	Ar << EventData.MountId;
	Ar << EventData.FilePath;
	Ar << EventData.TocRelativeUrl;
	Ar << EventData.HostGroupName;
	Ar << EventData.Options;
	Ar << EventData.Order;
	Ar << EventData.Status;
	Ar << EventData.DurationMicroseconds;
	return Ar;
}

FArchive& operator<<(FArchive& Ar, FOnDemandContentInstallReplay::FContainerMountedEventData& EventData)
{
	Ar << EventData.MountId;
	Ar << EventData.ContainerName;
	Ar << EventData.Flags;
	Ar << EventData.EntryCount;
	return Ar;
}

FArchive& operator<<(FArchive& Ar, FOnDemandContentInstallReplay::FUnmountEventData& EventData)
{
	Ar << EventData.MountId;
	Ar << EventData.Status;
	Ar << EventData.UnmountedContainerCount;
	return Ar;
}

#if WITH_IOSTORE_ONDEMAND_TESTS
struct FOnDemandContentInstallReplayEventDataEqualityVistor
{
	const FOnDemandContentInstallReplay::FEventVariant& EventData;

	bool operator()(const FEmptyVariantState& OtherData) const
	{
		CHECK(false);
		ensure(false);
		return true;
	}

	template<typename TVistedType>
	bool operator()(const TVistedType& OtherData) const
	{
		return EventData.Get<TVistedType>() == OtherData;
	}
};

bool FOnDemandContentInstallReplay::operator==(const FOnDemandContentInstallReplay& Other) const
{
	if (Events.Num() != Other.Events.Num())
	{
		return false;
	}

	for (int32 Index = 0; const FEvent& Event : Events)
	{
		const FEvent& OtherEvent = Other.Events[Index++];

		if (Event.TimeOffset != OtherEvent.TimeOffset)
		{
			return false;
		}

		if (Event.EventData.GetIndex() != OtherEvent.EventData.GetIndex())
		{
			return false;
		}

		FOnDemandContentInstallReplayEventDataEqualityVistor Vistor{ .EventData = Event.EventData };
		bool bEventDataResult = Visit(Vistor, OtherEvent.EventData);
		if (bEventDataResult == false)
		{
			return false;
		}
	}

	return true;
}
#endif // WITH_IOSTORE_ONDEMAND_TESTS

TResult<FOnDemandContentInstallReplay> FOnDemandContentInstallReplay::Load(const FString& Filename, int64* OutFileSize)
{
	using namespace UE::IoStore::OnDemand;

	IFileManager& Ifm = IFileManager::Get();

	TUniquePtr<FArchive> Ar(Ifm.CreateFileReader(*Filename));
	if (Ar.IsValid() == false)
	{
		return MakeError(InstallReplayLoadError());
	}

	FHeader Header;
	Ar->Serialize(reinterpret_cast<uint8*>(&Header), FHeader::Size());
	if (Ar->IsError() || Header.IsValid() == false)
	{
		return MakeError(InstallReplayLoadError());
	}

	Ar->SetCustomVersion(CustomVersionGuid, static_cast<int32>(Header.Version), "InstallReplayVersion");

	FOnDemandContentInstallReplay Replay;
	*Ar << Replay.Events;

	FFooter Footer;
	Ar->Serialize(reinterpret_cast<uint8*>(&Footer), FFooter::Size());
	if (Ar->IsError() || Footer.IsValid() == false)
	{
		return MakeError(InstallReplayLoadError());
	}

	if (OutFileSize != nullptr)
	{
		*OutFileSize = Ar->Tell();
	}

	return MakeValue(MoveTemp(Replay));
}

TResult<int64> FOnDemandContentInstallReplay::Save(const FOnDemandContentInstallReplay& Replay, const FString& Filename)
{
	using namespace UE::IoStore::OnDemand;

	IFileManager& Ifm = IFileManager::Get();

	TUniquePtr<FArchive> Ar(Ifm.CreateFileWriter(*Filename));
	if (Ar.IsValid() == false)
	{
		return MakeError(InstallReplaySaveError());
	}

	FHeader Header;
	FMemory::Memcpy(&Header.Magic, &FHeader::MagicSequence, sizeof(FHeader::MagicSequence));
	Header.Version = EVersion::Latest;

	Ar->SetCustomVersion(CustomVersionGuid, static_cast<int32>(Header.Version), "InstallReplayVersion");

	Ar->Serialize(reinterpret_cast<uint8*>(&Header), FHeader::Size());
	if (Ar->IsError())
	{
		const uint32 LastError = FPlatformMisc::GetLastError();
		Ar.Reset();
		Ifm.Delete(*Filename);
		return MakeError(InstallReplaySaveError());
	}

	FOnDemandContentInstallReplay& NonConst = const_cast<FOnDemandContentInstallReplay&>(Replay);
	*Ar << NonConst.Events;

	if (Ar->IsError())
	{
		Ar.Reset();
		Ifm.Delete(*Filename);
		return MakeError(InstallReplaySaveError());
	}

	FFooter Footer;
	FMemory::Memcpy(&Footer.Magic, &FFooter::MagicSequence, sizeof(FFooter::MagicSequence));
	Ar->Serialize(reinterpret_cast<uint8*>(&Footer), FFooter::Size());
	if (Ar->IsError())
	{
		const uint32 LastError = FPlatformMisc::GetLastError();
		Ar.Reset();
		Ifm.Delete(*Filename);
		return MakeError(InstallReplaySaveError());
	}

	const int64 FileSize = Ar->TotalSize();
	if (Ar->Close() == false)
	{
		const uint32 LastError = FPlatformMisc::GetLastError();
		Ar.Reset();
		Ifm.Delete(*Filename);
		return MakeError(InstallReplaySaveError());
	}

	return MakeValue(FileSize);
}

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

bool FOnDemandContentInstallReplayRecorder::StopAndSave(const FString& InFilename)
{
	if (FOnDemandContentInstallReplayRecorder* Recorder = FOnDemandContentInstallReplayRecorder::Get())
	{
		TValueOrError<FOnDemandContentInstallReplay, EStopRecordingError> Result = Recorder->StopRecording();
		if (Result.HasError())
		{
			// Stopping a recorder that was already stopped is not an error, e.g. iad.RecordReplayStop followed by -Iad.SaveReplayOnExit
			if (Result.GetError() == EStopRecordingError::Invalid)
			{
				UE_LOGF(LogIoStoreOnDemand, Error, "Internal Error occurred while recording replay!");
			}
		}
		else
		{
			FOnDemandContentInstallReplay Replay = Result.StealValue();

			FString Filename = InFilename;
			if (Filename.IsEmpty())
			{
				Filename = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("IoStoreOnDemand"),
					FString::Printf(TEXT("InstallReplay_%s.bin"), *FDateTime::Now().ToString()));
			}

			Filename = FPaths::ConvertRelativePathToFull(Filename);

			TResult<int64> SaveResult = FOnDemandContentInstallReplay::Save(Replay, Filename);
			if (SaveResult.HasError())
			{
				UE_LOGF(LogIoStoreOnDemand, Error, "Failed to save install replay to '%ls' (%ls)",
					*Filename, *SaveResult.GetError().GetErrorMessage(true).ToString());
			}
			else
			{
				UE_LOGF(LogIoStoreOnDemand, Display, "Saved install replay (%lld events, %lld bytes) to '%ls'",
					Replay.Events.Num(), SaveResult.GetValue(), *Filename);
				return true;
			}
		}
	}

	return false;
}

void FOnDemandContentInstallReplayRecorder::StartRecordingInternal()
{
	TUniqueLock Lock(Mutex);

	constexpr bool bRecorderValid = true;
	Reset(bRecorderValid);
	StartTimeCycles = FPlatformTime::Cycles64();
	bRecording = true;
}

TValueOrError<FOnDemandContentInstallReplay, FOnDemandContentInstallReplayRecorder::EStopRecordingError> FOnDemandContentInstallReplayRecorder::StopRecording()
{
	TUniqueLock Lock(Mutex);

	if (!bRecording)
	{
		return MakeError(EStopRecordingError::NotRecording);
	}

	if (!IsValid())
	{
		Reset();
		return MakeError(EStopRecordingError::Invalid);
	}

	FOnDemandContentInstallReplay Replay;
	MoveTemp(Events).ToArray(Replay.Events);

	Reset();
	return MakeValue(MoveTemp(Replay));
}

void FOnDemandContentInstallReplayRecorder::RecordContentHandle(UPTRINT HandleId, FString&& DebugName)
{
	TUniqueLock Lock(Mutex);

	if (ensure(HandleId) == false)
	{
		bValid = false;
	}

	if (!IsValid())
	{
		return;
	}

	const int64 EventIndex = AddEvent(
		FOnDemandContentInstallReplay::FContentHandleEventData{ MoveTemp(DebugName) });

	ContentHandleEventToIndex.Add(HandleId, EventIndex);
}

void FOnDemandContentInstallReplayRecorder::RecordContentHandleDestroyed(UPTRINT HandleId)
{
	TUniqueLock Lock(Mutex);

	if (!IsValid())
	{
		return;
	}

	int64 ContentHandleEventIndex = -1;
	if (ensure(ContentHandleEventToIndex.RemoveAndCopyValue(HandleId, ContentHandleEventIndex)) == false)
	{
		bValid = false;
		return;
	}

	AddEvent(FOnDemandContentInstallReplay::FContentHandleDestroyedEventData{ ContentHandleEventIndex });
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
	TUniqueLock Lock(Mutex);

	if (ensure(RequestId) == false)
	{
		bValid = false;
	}

	if (!IsValid())
	{
		return;
	}

	const int64 ContentHandleEventIndex = ContentHandleEventToIndex.FindRef(HandleId, -1);
	if (ensure(ContentHandleEventIndex >= 0) == false)
	{
		bValid = false;
		return;
	}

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

	if (!IsValid())
	{
		return;
	}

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

	if (!IsValid())
	{
		return;
	}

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

void FOnDemandContentInstallReplayRecorder::RecordInstallProcessed(UPTRINT RequestId)
{
	TUniqueLock Lock(Mutex);

	if (!IsValid())
	{
		return;
	}

	const int64 InstallEventIndex = InstallEventToIndex.FindRef(RequestId, -1);
	if (ensure(InstallEventIndex >= 0) == false)
	{
		bValid = false;
		return;
	}

	AddEvent(FOnDemandContentInstallReplay::FInstallProcessedEventData{ InstallEventIndex });
}

void FOnDemandContentInstallReplayRecorder::RecordInstallExecuted(UPTRINT RequestId)
{
	TUniqueLock Lock(Mutex);

	if (!IsValid())
	{
		return;
	}

	const int64 InstallEventIndex = InstallEventToIndex.FindRef(RequestId, -1);
	if (ensure(InstallEventIndex >= 0) == false)
	{
		bValid = false;
		return;
	}

	AddEvent(FOnDemandContentInstallReplay::FInstallExecutedEventData{ InstallEventIndex });
}

void FOnDemandContentInstallReplayRecorder::RecordInstallCompleted(UPTRINT RequestId, const FOnDemandInstallResult& Result, bool bCancelled,
	uint64 ResolvedChunkCount, uint64 ChunksToDownload, uint64 ChunksDownloaded)
{
	TUniqueLock Lock(Mutex);

	if (!IsValid())
	{
		return;
	}

	const int64 InstallEventIndex = InstallEventToIndex.FindRef(RequestId, -1);
	if (ensure(InstallEventIndex >= 0) == false)
	{
		bValid = false;
		return;
	}

	AddEvent(FOnDemandContentInstallReplay::FInstallCompletedEventData
		{
			.InstallEventId = InstallEventIndex,
			.Result = bCancelled ? FOnDemandContentInstallReplay::EResult::Cancelled :
						(Result.IsOk() ? FOnDemandContentInstallReplay::EResult::Ok : FOnDemandContentInstallReplay::EResult::Error),
			.ErrorMessage = (!bCancelled && Result.Error.IsSet()) ? Result.Error->GetErrorMessage(true).ToString() : FString(),
			.ResolvedChunkCount = ResolvedChunkCount,
			.TotalContentSize = Result.Progress.TotalContentSize,
			.TotalInstallSize = Result.Progress.TotalInstallSize,
			.DownloadedSize = Result.Progress.CurrentInstallSize,
			.ChunksToDownload = ChunksToDownload,
			.ChunksDownloaded = ChunksDownloaded,
			.DurationMicroseconds = static_cast<int64>(Result.DurationInSeconds * 1'000'000.0)
		});
}

void FOnDemandContentInstallReplayRecorder::RecordInstallDestroyed(UPTRINT RequestId)
{
	TUniqueLock Lock(Mutex);

	if (!IsValid())
	{
		return;
	}

	int64 InstallEventIndex = -1;
	if (ensure(InstallEventToIndex.RemoveAndCopyValue(RequestId, InstallEventIndex)) == false)
	{
		bValid = false;
		return;
	}

	AddEvent(FOnDemandContentInstallReplay::FInstallDestroyedEventData{ InstallEventIndex });
}

void FOnDemandContentInstallReplayRecorder::RecordMountRequest(const FOnDemandMountArgs& Args, const FIoStatus& Status, double DurationInSeconds)
{
	// Mount events are referenced by MountId rather than event index, so the event can be built before taking the lock
	FOnDemandContentInstallReplay::FMountRequestEventData EventData
	{
		.MountId				= Args.MountId,
		.FilePath				= Args.FilePath,
		.TocRelativeUrl			= Args.TocRelativeUrl,
		.HostGroupName			= Args.HostGroupName.IsNone() ? FString() : Args.HostGroupName.ToString(),
		.Options				= Args.Options,
		.Order					= Args.Order,
		.Status					= Status.GetErrorCode(),
		.DurationMicroseconds	= static_cast<int64>(DurationInSeconds * 1'000'000.0)
	};

	TUniqueLock Lock(Mutex);

	if (!IsValid())
	{
		return;
	}

	AddEvent(MoveTemp(EventData));
}

void FOnDemandContentInstallReplayRecorder::RecordContainerMounted(const FString& MountId, FString&& ContainerName, EOnDemandContainerFlags Flags, int32 EntryCount)
{
	FOnDemandContentInstallReplay::FContainerMountedEventData EventData
	{
		.MountId		= MountId,
		.ContainerName	= MoveTemp(ContainerName),
		.Flags			= Flags,
		.EntryCount		= EntryCount
	};

	TUniqueLock Lock(Mutex);

	if (!IsValid())
	{
		return;
	}

	AddEvent(MoveTemp(EventData));
}

void FOnDemandContentInstallReplayRecorder::RecordUnmount(FStringView MountId, const FIoStatus& Status, int32 UnmountedContainerCount)
{
	FOnDemandContentInstallReplay::FUnmountEventData EventData
	{
		.MountId					= FString(MountId),
		.Status						= Status.GetErrorCode(),
		.UnmountedContainerCount	= UnmountedContainerCount
	};

	TUniqueLock Lock(Mutex);

	if (!IsValid())
	{
		return;
	}

	AddEvent(MoveTemp(EventData));
}

void FOnDemandContentInstallReplayRecorder::Reset(bool bInValid /*= false*/)
{
	ContentHandleEventToIndex.Empty();
	InstallEventToIndex.Empty();
	Events.Empty();
	StartTimeCycles = 0;
	bValid = bInValid;
	bRecording = false;
}

int64 FOnDemandContentInstallReplayRecorder::GetTimeOffset() const
{
	// FDateTime::UtcNow() only has millisecond resolution on some platforms, so use the high resolution
	// monotonic clock and store the result as FTimespan ticks (100 ns)
	const double Seconds = FPlatformTime::ToSeconds64(FPlatformTime::Cycles64() - StartTimeCycles);
	return static_cast<int64>(Seconds * static_cast<double>(ETimespan::TicksPerSecond));
}

#endif // UE_ONDEMAND_INSTALL_REPLAY_ENABLED

} // namespace UE::IoStore

////////////////////////////////////////////////////////////////////////////////
#if WITH_IOSTORE_ONDEMAND_TESTS && UE_ONDEMAND_INSTALL_REPLAY_ENABLED

TEST_CASE("IoStore::OnDemand::InstallReplay", "[IoStoreOnDemand][InstallReplay]")
{
	const FString TestBaseDir = "TestTmpDir";

	SECTION("SaveLoadRoundtrip")
	{
		using namespace UE;
		using namespace UE::IoStore;

		FOnDemandContentInstallReplay ExpectedReplay;
		ExpectedReplay.Events.Emplace(FOnDemandContentInstallReplay::FEvent
			{
				.TimeOffset = 1,
				.EventData{
					TInPlaceType<FOnDemandContentInstallReplay::FContentHandleEventData>(),
					FOnDemandContentInstallReplay::FContentHandleEventData
					{
						.DebugName = TEXT("ContentHandle")
					}
				}
			});
		ExpectedReplay.Events.Emplace(FOnDemandContentInstallReplay::FEvent
			{
				.TimeOffset = 2,
				.EventData{
					TInPlaceType<FOnDemandContentInstallReplay::FInstallEventData>(),
					FOnDemandContentInstallReplay::FInstallEventData
					{
						.MountId = TEXT("MountId"),
						.TagSets{ TEXT("TagA"), TEXT("TagB") },
						.PackageIds{ FPackageId::FromValue(0xABAB) },
						.ContentHandleEventId = 0,
						.Priority = 1,
						.Options = EOnDemandInstallOptions::InstallSoftReferences
					}
				}
			});
		ExpectedReplay.Events.Emplace(FOnDemandContentInstallReplay::FEvent
			{
				.TimeOffset = 3,
				.EventData{
					TInPlaceType<FOnDemandContentInstallReplay::FUpdatePriorityEventData>(),
					FOnDemandContentInstallReplay::FUpdatePriorityEventData
					{
						.InstallEventId = 1,
						.NewPriority = 3
					}
				}
			});
		ExpectedReplay.Events.Emplace(FOnDemandContentInstallReplay::FEvent
			{
				.TimeOffset = 4,
				.EventData{
					TInPlaceType<FOnDemandContentInstallReplay::FInstallProcessedEventData>(),
					FOnDemandContentInstallReplay::FInstallProcessedEventData
					{
						.InstallEventId = 1
					}
				}
			});
		ExpectedReplay.Events.Emplace(FOnDemandContentInstallReplay::FEvent
			{
				.TimeOffset = 4,
				.EventData{
					TInPlaceType<FOnDemandContentInstallReplay::FInstallExecutedEventData>(),
					FOnDemandContentInstallReplay::FInstallExecutedEventData
					{
						.InstallEventId = 1
					}
				}
			});
		ExpectedReplay.Events.Emplace(FOnDemandContentInstallReplay::FEvent
			{
				.TimeOffset = 4,
				.EventData{
					TInPlaceType<FOnDemandContentInstallReplay::FCancelInstallEventData>(),
					FOnDemandContentInstallReplay::FCancelInstallEventData
					{
						.InstallEventId = 1
					}
				}
			});
		ExpectedReplay.Events.Emplace(FOnDemandContentInstallReplay::FEvent
			{
				.TimeOffset = 4,
				.EventData{
					TInPlaceType<FOnDemandContentInstallReplay::FInstallCompletedEventData>(),
					FOnDemandContentInstallReplay::FInstallCompletedEventData
					{
						.InstallEventId = 1,
						.Result = FOnDemandContentInstallReplay::EResult::Error,
						.ErrorMessage = TEXT("Error"),
						.ResolvedChunkCount = 10,
						.TotalContentSize = 1000,
						.TotalInstallSize = 600,
						.DownloadedSize = 300,
						.ChunksToDownload = 6,
						.ChunksDownloaded = 3,
						.DurationMicroseconds = 12345
					}
				}
			});
		ExpectedReplay.Events.Emplace(FOnDemandContentInstallReplay::FEvent
			{
				.TimeOffset = 5,
				.EventData{
					TInPlaceType<FOnDemandContentInstallReplay::FInstallDestroyedEventData>(),
					FOnDemandContentInstallReplay::FInstallDestroyedEventData
					{
						.InstallEventId = 1
					}
				}
			});
		ExpectedReplay.Events.Emplace(FOnDemandContentInstallReplay::FEvent
			{
				.TimeOffset = 6,
				.EventData{
					TInPlaceType<FOnDemandContentInstallReplay::FContentHandleDestroyedEventData>(),
					FOnDemandContentInstallReplay::FContentHandleDestroyedEventData
					{
						.ContentHandleEventId = 0
					}
				}
			});
		// Non-default values in every field, so a missing or misordered field in a serializer fails the comparison
		ExpectedReplay.Events.Emplace(FOnDemandContentInstallReplay::FEvent
			{
				.TimeOffset = 7,
				.EventData{
					TInPlaceType<FOnDemandContentInstallReplay::FMountRequestEventData>(),
					FOnDemandContentInstallReplay::FMountRequestEventData
					{
						.MountId = TEXT("MountId"),
						.FilePath = TEXT("Path/To/container.uondemandtoc"),
						.TocRelativeUrl = TEXT("Toc/Relative/Url"),
						.HostGroupName = TEXT("HostGroup"),
						.Options = EOnDemandMountOptions::WithSoftReferences,
						.Order = 42,
						.Status = EIoErrorCode::PendingHostGroup,
						.DurationMicroseconds = 1234
					}
				}
			});
		ExpectedReplay.Events.Emplace(FOnDemandContentInstallReplay::FEvent
			{
				.TimeOffset = 8,
				.EventData{
					TInPlaceType<FOnDemandContentInstallReplay::FContainerMountedEventData>(),
					FOnDemandContentInstallReplay::FContainerMountedEventData
					{
						.MountId = TEXT("MountId"),
						.ContainerName = TEXT("ContainerName"),
						.Flags = EOnDemandContainerFlags::InstallOnDemand | EOnDemandContainerFlags::Mounted,
						.EntryCount = 17
					}
				}
			});
		ExpectedReplay.Events.Emplace(FOnDemandContentInstallReplay::FEvent
			{
				.TimeOffset = 9,
				.EventData{
					TInPlaceType<FOnDemandContentInstallReplay::FUnmountEventData>(),
					FOnDemandContentInstallReplay::FUnmountEventData
					{
						.MountId = TEXT("MountId"),
						.Status = EIoErrorCode::InvalidParameter,
						.UnmountedContainerCount = 3
					}
				}
			});

		FScopedTemporaryDirectory _(TestBaseDir);
		const FString Filename = TestBaseDir / TEXT("test.installreplay");

		TResult<int64> SaveResult = FOnDemandContentInstallReplay::Save(ExpectedReplay, Filename);
		CHECK(SaveResult.HasValue());

		int64 BytesLoaded = 0;
		TResult<FOnDemandContentInstallReplay> LoadResult = FOnDemandContentInstallReplay::Load(Filename, &BytesLoaded);
		CHECK(LoadResult.HasValue());

		CHECK(SaveResult.GetValue() == BytesLoaded);

		CHECK(ExpectedReplay == LoadResult.GetValue());
	}
}

#endif // WITH_IOSTORE_ONDEMAND_TESTS && UE_ONDEMAND_INSTALL_REPLAY_ENABLED
