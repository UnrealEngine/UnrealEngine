// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Async/Future.h"
#include "Containers/Ticker.h"
#include "Experimental/BuildListRetriever.h"
#include "ShaderAuditZenTransfer.h"
#include "ShaderAuditSession.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include "Widgets/ShaderAuditBuildBackend.h"

#include <atomic>

namespace UE::ShaderAudit
{
	/**
	 * Zen source: staged builds of the current project from the Zen build catalog, one branch at a time.
	 * Expanding a row reads one build manifest per cook platform and shows that platform's shader formats as soon as it is read.
	 * If no staged build of a cook platform lists SHKs, the packaged builds of the same CL are tried.
	 * Load downloads the exact files into the local cache, SHKs first, and bytecode only after every SHK is confirmed.
	 */
	class FShaderAuditZenBackend final : public FShaderAuditBuildBackend
	{
	public:
		FShaderAuditZenBackend();
		virtual ~FShaderAuditZenBackend() override;

		/** Calls OnDone on the game thread with whether the Zen catalog has staged builds for the current project. */
		static void QueryAvailability(TUniqueFunction<void(bool bAvailable)>&& OnDone);

		virtual EShaderAuditBuildSource GetSource() const override
		{
			return EShaderAuditBuildSource::Zen;
		}

		/**
		 * Lists cached builds, then the Zen builds of the selected stream once the catalog is known.
		 * Reuses a catalog refreshed in the last few seconds, such as the one from the availability check.
		 */
		virtual void Start() override
		{
			ScanLocalCache();
			RequestCatalog(30.0);
		}

		virtual void Refresh() override
		{
			ScanLocalCache();
			RequestCatalog(0.0);
		}

		virtual void Reset() override;
		/** Queues SHK discovery for the group if it has not run yet. */
		virtual void OnGroupExpanded(const FString& GroupKey) override;
		virtual TSharedPtr<SWidget> MakeSettingsWidget() override
		{
			return MakeLocalCacheSettingsRow();
		}
		virtual void Load(const FString& GroupKey, const FString& FormatKey) override;
		virtual bool CanLoadFormat(const FString& GroupKey, const FString& FormatKey) const override;
		virtual bool IsFormatLoading(const FString& GroupKey, const FString& FormatKey) const override;
		/** True while a format is waiting in the Zen load queue. */
		virtual bool IsFormatQueued(const FString& GroupKey, const FString& FormatKey) const override;
		virtual bool CanCancelFormat(const FString& GroupKey, const FString& FormatKey) const override;
		virtual void CancelFormat(const FString& GroupKey, const FString& FormatKey) override;
		virtual TOptional<float> GetFormatProgress(const FString& GroupKey, const FString& FormatKey) const override;
		virtual FText GetStatusText() const override;

		virtual TArray<FString> GetBranchOptions() const override
		{
			return Streams;
		}

		virtual bool CanShowAllBranches() const override
		{
			return false;
		}

		virtual FString GetDefaultBranch() const override
		{
			return SelectedStream;
		}

		virtual void SelectBranch(const FString& Branch) override;
		/** Zen groups follow the queried stream; cached groups match the stream by normalized branch name. */
		virtual bool IsGroupInBranch(const FNasBuildGroup& Group, const FString& Branch) const override;

		virtual FShaderAuditRowLabel GetGroupBranchLabel(const FNasBuildGroup& Group) const override;
		virtual FShaderAuditRowLabel GetGroupFormatsLabel(const FNasBuildGroup& Group) const override;
		virtual FShaderAuditRowLabel GetGroupStatusLabel(const FNasBuildGroup& Group) const override;
		virtual FShaderAuditRowLabel GetFormatStatusLabel(const FNasBuildGroup& Group, const FString& FormatKey) const override;

		virtual bool IsBusy() const override
		{
			return IsLoadRunning() || !PendingLoads.IsEmpty();
		}

		virtual bool HasWorkInFlight() const override;

		/** Stops only the download; discovery is small and runs only for rows the user expanded. */
		virtual void Cancel() override;

		virtual TOptional<float> GetProgress() const override;

	protected:
		virtual FText GetSourceDisplayName() const override;
		virtual bool ShouldKeepEmptyGroup(const FString& GroupKey) const override
		{
			return ArtifactsByGroup.Contains(GroupKey);
		}

	private:
		struct FArtifact
		{
			FString Namespace;
			UE::Zen::Build::FBuildServiceInstance::FBuildRecord Record;
			FDateTime CreatedAt;
		};

		struct FZenFile
		{
			FCbObjectId BuildId;
			FString Namespace;
			FString Bucket;
			UE::Zen::Build::FBuildServiceInstance::FBuildFile File;
			FDateTime CreatedAt;
		};

		struct FZenFormat
		{
			TArray<FZenFile> SHKFiles;
			TArray<FZenFile> BytecodeFiles;
		};

		struct FDiscoveryAttempt
		{
			uint64 Id = 0;
			TSharedPtr<std::atomic<bool>, ESPMode::ThreadSafe> CancelToken;
			int32 PlatformsDone = 0;
			int32 NumPlatforms = 0;
		};

		struct FArtifactQuery
		{
			FString Namespace;
			FString Bucket;
			FCbObjectId BuildId;
			FString Target;
			FDateTime CreatedAt;
		};

		/** Artifacts of one cook platform, tried in order until one lists SHKs. */
		struct FPlatformDiscovery
		{
			TArray<FArtifactQuery> Candidates;
			/** Row shown until the platform's formats are listed. */
			FString PlaceholderKey;
			int32 NextCandidate = 0;
			bool bPackagedListed = false;
		};

		struct FDiscoveryState
		{
			FString GroupKey;
			FString BuildGroupBranch;
			uint64 AttemptId = 0;
			uint32 Generation = 0;
			int32 Changelist = 0;
			TSharedPtr<std::atomic<bool>, ESPMode::ThreadSafe> CancelToken;
			TArray<FPlatformDiscovery> Platforms;
			int32 Remaining = 0;
			int32 NumFormats = 0;
			bool bMetadataUnavailable = false;
		};

		struct FLoadFile
		{
			FZenFile Source;
			/** Final local cache path; written only after the staged file is validated. */
			FString DestPath;
		};

		enum class ELoadStatus : uint8
		{
			Running,
			Succeeded,
			Failed,
			Canceled
		};

		struct FLoadRequest
		{
			TArray<FZenFile> SHKFiles;
			TArray<FZenFile> BytecodeFiles;
			FString GroupKey;
			FString FormatKey;
			FString BaseFormatKey;
			FString CacheBranch;
			FString TargetType;
			FString DestDir;
			int32 Changelist = 0;
			uint32 Generation = 0;
			uint32 Epoch = 0;
			uint64 EstimatedBytes = 0;
			FSessionCacheOptions Options;
		};

		struct FLoadState
		{
			TSharedPtr<UE::Zen::Build::FBuildServiceInstance> Service;
			/** SHKs first, then bytecode. */
			TArray<FLoadFile> Files;
			/** Group whose cache folder receives the files. */
			FString GroupKey;
			FString FormatKey;
			FString StagingRoot;
			TUniquePtr<FShaderAuditZenTransfer> Transfer;
			/** Moves the finished transfer's file into the cache off the game thread; a cross-volume move copies the file. */
			TFuture<bool> Publish;
			int32 NextFileIndex = 0;
			uint64 TotalBytes = 0;
			uint64 CompletedBytes = 0;
			FString Error;
			uint32 Epoch = 0;
			ELoadStatus Status = ELoadStatus::Running;
			bool bCancelRequested = false;
		};

		static constexpr int32 MaxListRequestsInFlight = 8;

		/** Finds the Zen project name and branches for the current project. */
		static bool GetProjectStreams(FString& OutZenProject, TArray<FString>& OutStreams);

		TSharedRef<FShaderAuditZenBackend> AsZenShared()
		{
			return StaticCastSharedRef<FShaderAuditZenBackend>(AsShared());
		}

		/** Drops the Zen rows and keeps the cached ones. */
		void ClearRows();
		/** Starts queued discovery, oldest first, while the process-wide cap allows. */
		void PumpDiscovery();
		/** Queues a group for discovery. A new batch starts when nothing is queued or in flight. */
		void EnqueueDiscovery(const FString& GroupKey);
		void MarkDiscoveryComplete(const FString& GroupKey);
		int32 CountCookPlatforms(const FString& GroupKey) const;
		int32 GetNumDiscoveriesPending() const
		{
			return DiscoveryQueue.Num() + DiscoveryAttempts.Num();
		}
		void RequestCatalog(double MaxAgeSeconds);
		void OnCatalogReady(bool bConnected);
		void QueryBuilds();
		void TryStartBuildQuery(uint32 QueryGeneration);
		void MergeBuildGroups(const TArray<TSharedRef<UE::Zen::Build::FBuildListRetriever::FBuildGroup>>& BuildGroups, const FString& Stream);
		void CancelDiscovery();
		bool IsDiscoveryAttemptCurrent(const FDiscoveryState& State) const;
		void StartDiscovery(const FString& GroupKey);
		/** Lists the next candidate of one cook platform, lists the packaged builds once the staged ones are exhausted, or finishes it. */
		void DiscoverPlatform(const TSharedRef<FDiscoveryState>& State, int32 PlatformIndex);
		void FinishDiscovery(const TSharedRef<FDiscoveryState>& State);
		bool TryMakeArtifactQuery(const FString& Namespace, const UE::Zen::Build::FBuildServiceInstance::FBuildRecord& Record,
			const FDateTime& FallbackCreatedAt, int32 Changelist, const FString& BuildGroupBranch, FArtifactQuery& OutQuery) const;

		bool IsLoadRunning() const
		{
			return ActiveLoad.IsValid() && ActiveLoad->Status == ELoadStatus::Running;
		}

		bool TickLoad(float DeltaTime);
		/** Loads wait while a cache operation or any progress window runs, because both pump Slate. */
		bool IsLoadBlocked() const;
		bool TickLoadQueue(float DeltaTime);
		void ScheduleLoadPump();
		void PumpLoadQueue();
		void StartPreparedLoad(FLoadRequest&& Request);
		bool IsLoadRequestCurrent(const FLoadRequest& Request) const;
		bool HasQueuedBaseFormat(const FString& GroupKey, const FString& BaseFormatKey) const;
		void ClearPendingLoads();
		void RemoveLoadRequestAccounting(const FLoadRequest& Request);
		double GetActiveLoadedBytes() const;
		TOptional<float> GetActiveLoadProgress() const;
		void SetLoadError(const FString& GroupKey, const FString& FormatKey, FString&& Error);
		ELoadStatus AdvanceLoad();
		void CancelLoad();
		void FinishLoad(ELoadStatus Status, FString&& Error);
		FString GetLoadMessage() const;

		void SetStatus(FString&& Message)
		{
			StatusMessage = MoveTemp(Message);
		}

		/** Project name as spelled in the Zen buckets. */
		FString ZenProject;
		TArray<FString> Streams;
		FString SelectedStream;
		/** Stream of the rows currently listed. */
		FString QueriedStream;
		FString StatusMessage;

		/** Bumped on Reset and on each build query. Callbacks from older generations are dropped. */
		uint32 Generation = 0;
		uint32 LoadEpoch = 0;
		bool bCatalogInFlight = false;
		enum class EBuildQueryState : uint8
		{
			Idle,
			/** The shared retriever runs one query at a time; wait until it accepts this one. */
			WaitingForRetriever,
			Running,
		};
		EBuildQueryState BuildQueryState = EBuildQueryState::Idle;
		/** A query not answered within BuildQueryTimeoutSeconds of QueryBuilds goes back to Idle. */
		static constexpr double BuildQueryTimeoutSeconds = 60.0;
		double BuildQueryStartSeconds = 0.0;
		/** Results from another stream re-send the query once per QueryBuilds. */
		bool bQueryReissued = false;
		FTSTicker::FDelegateHandle QueryRetryHandle;
		FTSTicker::FDelegateHandle PumpRetryHandle;

		TMap<FString, TArray<FArtifact>> ArtifactsByGroup;
		/**
		 * Branch from the buildgroup metadata agreed on by every artifact of a group, e.g. ++Project+Release-1.0.
		 * Zen stream names lose this spelling. Absent when missing or conflicting.
		 */
		TMap<FString, FString> BuildGroupBranchByGroup;
		TSet<FString> DiscoveryComplete;
		TMap<FString, FDiscoveryAttempt> DiscoveryAttempts;
		TArray<FString> DiscoveryQueue;
		/** Cook platforms of the current batch; queued builds count their cook platforms until discovery starts. */
		int32 DiscoveryPlatformsDone = 0;
		int32 DiscoveryPlatformsTotal = 0;
		uint64 NextAttemptId = 0;
		TMap<FString, TMap<FString, FZenFormat>> ManifestFormats;

		TUniquePtr<FLoadState> ActiveLoad;
		TArray<FLoadRequest> PendingLoads;
		uint32 LoadBatchEpoch = 0;
		uint64 BatchTotalBytes = 0;
		uint64 BatchCompletedBytes = 0;
		int32 BatchTotalFormats = 0;
		int32 BatchCompletedFormats = 0;
		FTSTicker::FDelegateHandle LoadPumpHandle;
		FTSTicker::FDelegateHandle LoadTickHandle;
		FString LastLoadError;
		FString LastLoadErrorGroupKey;
		FString LastLoadErrorFormatKey;
	};
}
