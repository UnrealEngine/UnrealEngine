// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Async/Mutex.h"
#include "Containers/PagedArray.h"
#include "HAL/PlatformTime.h"
#include "IO/IoStoreOnDemand.h"
#include "IO/IoStoreOnDemandInternals.h"
#include "IO/OnDemandError.h"
#include "IO/PackageId.h"

#ifndef UE_ONDEMAND_INSTALL_REPLAY_ENABLED
#define UE_ONDEMAND_INSTALL_REPLAY_ENABLED !UE_BUILD_SHIPPING
#endif

namespace UE::IoStore
{

#if UE_ONDEMAND_INSTALL_REPLAY_ENABLED
	enum class EOnDemandContainerFlags : uint8;

	struct FOnDemandContentInstallReplay
	{
		// TODO: Record an event for file last access

		enum class EVersion : int32
		{
			Invalid = 0,
			Initial,
			InstallLifecycle,

			LatestPlusOne,
			Latest = LatestPlusOne - 1
		};

		enum class EResult : int8
		{
			Ok,
			Cancelled,
			Error
		};

		static const FGuid CustomVersionGuid;

		struct FHeader
		{
			static const uint8 MagicSequence[16];

			bool			IsValid() const;
			static int64	Size() { return sizeof(FHeader); }

			uint8		Magic[16] = { 0 };
			EVersion	Version = EVersion::Invalid;
			uint8		Pad[12] = { 0 };
		};
		static_assert(sizeof(FHeader) == 32);

		struct FFooter
		{
			static const uint8 MagicSequence[16];

			static int64	Size() { return sizeof(FFooter); }
			bool			IsValid() const;

			uint8 Magic[16] = { 0 };
		};
		static_assert(sizeof(FFooter) == 16);

		struct FContentHandleEventData
		{
			FString DebugName;

			bool operator==(const FContentHandleEventData& Other) const = default;
		};

		struct FContentHandleDestroyedEventData
		{
			int64 ContentHandleEventId = -1;

			bool operator==(const FContentHandleDestroyedEventData& Other) const = default;
		};

		struct FInstallEventData
		{
			FString MountId;
			TArray<FString> TagSets;
			TArray<FPackageId> PackageIds;
			int64 ContentHandleEventId = -1;
			int32 Priority = 0;
			EOnDemandInstallOptions Options = EOnDemandInstallOptions::None;

			bool operator==(const FInstallEventData& Other) const = default;
		};

		struct FCancelInstallEventData
		{
			int64 InstallEventId = -1;

			bool operator==(const FCancelInstallEventData& Other) const = default;
		};

		struct FUpdatePriorityEventData
		{
			int64 InstallEventId = -1;
			int32 NewPriority = 0;

			bool operator==(const FUpdatePriorityEventData& Other) const = default;
		};

		struct FInstallDestroyedEventData
		{
			int64 InstallEventId = -1;

			bool operator==(const FInstallDestroyedEventData& Other) const = default;
		};

		struct FInstallProcessedEventData
		{
			int64 InstallEventId = -1;

			bool operator==(const FInstallProcessedEventData& Other) const = default;
		};

		struct FInstallExecutedEventData
		{
			int64 InstallEventId = -1;

			bool operator==(const FInstallExecutedEventData& Other) const = default;
		};

		struct FInstallCompletedEventData
		{
			int64 InstallEventId = -1;
			EResult Result = EResult::Ok;
			FString ErrorMessage;			// empty unless Result == Error
			uint64 ResolvedChunkCount = 0;	// chunks the install covered
			uint64 TotalContentSize = 0;	// bytes requested
			uint64 TotalInstallSize = 0;	// bytes not already cached
			uint64 DownloadedSize = 0;		// install progress; a chunk shared by several entries counts once per entry
			uint64 ChunksToDownload = 0;	// per chunk entry, like DownloadedSize
			uint64 ChunksDownloaded = 0;	// per chunk entry, like DownloadedSize
			int64 DurationMicroseconds = 0;	// includes time queued

			bool operator==(const FInstallCompletedEventData& Other) const = default;
		};

		struct FMountRequestEventData
		{
			FString MountId;
			FString FilePath;
			FString TocRelativeUrl;
			FString HostGroupName;
			EOnDemandMountOptions Options = EOnDemandMountOptions::None;
			int32 Order = 0;
			EIoErrorCode Status = EIoErrorCode::Ok;
			int64 DurationMicroseconds = 0;

			bool operator==(const FMountRequestEventData& Other) const = default;
		};

		struct FContainerMountedEventData
		{
			FString MountId;
			FString ContainerName;
			EOnDemandContainerFlags Flags = static_cast<EOnDemandContainerFlags>(0);
			int32 EntryCount = 0;

			bool operator==(const FContainerMountedEventData& Other) const = default;
		};

		struct FUnmountEventData
		{
			FString MountId;
			EIoErrorCode Status = EIoErrorCode::Ok;
			int32 UnmountedContainerCount = 0;

			bool operator==(const FUnmountEventData& Other) const = default;
		};

		// New event types must be appended, the variant index is serialized
		using FEventVariant = TVariant<
			FEmptyVariantState,
			FContentHandleEventData,
			FContentHandleDestroyedEventData,
			FInstallEventData,
			FCancelInstallEventData,
			FUpdatePriorityEventData,
			FInstallDestroyedEventData,
			FInstallProcessedEventData,
			FInstallExecutedEventData,
			FInstallCompletedEventData,
			FMountRequestEventData,
			FContainerMountedEventData,
			FUnmountEventData>;

		struct FEvent
		{
			int64 TimeOffset = 0; // Time since start of replay, in FTimespan ticks (100 ns)
			FEventVariant EventData;
		};

#if WITH_IOSTORE_ONDEMAND_TESTS
		bool operator==(const FOnDemandContentInstallReplay& Other) const;
#endif // WITH_IOSTORE_ONDEMAND_TESTS

		static TResult<FOnDemandContentInstallReplay>	Load(const FString& Filename, int64* OutFileSize = nullptr);
		static TResult<int64>							Save(const FOnDemandContentInstallReplay& Replay, const FString& Filename);

		TArray64<FEvent> Events;
	};

	class FOnDemandContentInstallReplayRecorder
	{
	private:
		static FOnDemandContentInstallReplayRecorder* Instance;

	public:
		static FOnDemandContentInstallReplayRecorder* Get();

		static void StartRecording(FOnDemandContentInstallReplayRecorder* InInstance);

		static bool StopAndSave(const FString& Filename);

		enum class EStopRecordingError : uint8
		{
			NotRecording,	// Never started or already stopped
			Invalid			// An internal error invalidated the recording
		};

		// TODO: return TResult
		TValueOrError<FOnDemandContentInstallReplay, EStopRecordingError> StopRecording();

		// Records the public content handle, no the internal implementation
		void RecordContentHandle(UPTRINT HandleId, FString&& DebugName);

		void RecordContentHandleDestroyed(UPTRINT HandleId);

		void RecordInstall(
			UPTRINT RequestId,
			UPTRINT HandleId,
			const FString& MountId,
			const TArray<FString>& TagSets,
			const TArray<FPackageId>& PackageIds,
			int32 Priority,
			EOnDemandInstallOptions Options);

		void RecordInstall(
			UPTRINT RequestId,
			UPTRINT HandleId,
			FString&& MountId,
			TArray<FString>&& TagSets,
			TArray<FPackageId>&& PackageIds,
			int32 Priority,
			EOnDemandInstallOptions Options);

		void RecordCancel(UPTRINT RequestId);

		void RecordInstallProcessed(UPTRINT RequestId);

		void RecordInstallExecuted(UPTRINT RequestId);

		void RecordUpdatePriority(UPTRINT RequestId, int32 NewPriority);

		void RecordInstallCompleted(
			UPTRINT RequestId,
			const FOnDemandInstallResult& Result,
			bool bCancelled,
			uint64 ResolvedChunkCount,
			uint64 ChunksToDownload,
			uint64 ChunksDownloaded);

		void RecordInstallDestroyed(UPTRINT RequestId);

		void RecordMountRequest(const FOnDemandMountArgs& Args, const FIoStatus& Status, double DurationInSeconds);

		void RecordContainerMounted(const FString& MountId, FString&& ContainerName, EOnDemandContainerFlags Flags, int32 EntryCount);

		void RecordUnmount(FStringView MountId, const FIoStatus& Status, int32 UnmountedContainerCount);

		bool IsValid() const { return bValid; }

	private:
		void StartRecordingInternal();

		void Reset(bool bInValid = false);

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
		TMap<UPTRINT, int64> ContentHandleEventToIndex;
		TMap<UPTRINT, int64> InstallEventToIndex;
		TPagedArray<FOnDemandContentInstallReplay::FEvent, 16384, FDefaultAllocator64> Events;
		uint64 StartTimeCycles = 0;
		bool bValid = true;
		bool bRecording = false;
	};

#endif // UE_ONDEMAND_INSTALL_REPLAY_ENABLED

} // namespace UE::IoStore
