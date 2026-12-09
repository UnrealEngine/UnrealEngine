// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/ShaderAuditZenBackend.h"

#include "Async/Async.h"
#include "Containers/StringConv.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/App.h"
#include "Misc/CString.h"
#include "Misc/Guid.h"
#include "Templates/UnrealTemplate.h"
#include "Misc/Paths.h"
#include "Misc/StringBuilder.h"
#include "NasSHKScanner.h"
#include "Serialization/CompactBinary.h"
#include "Serialization/CompactBinaryWriter.h"
#include "ShaderAuditCore.h"
#include "ShaderAuditProgress.h"
#include "ShaderAuditSession.h"
#include "ShaderAuditZenDownload.h"

#define LOCTEXT_NAMESPACE "NasSHKBrowser"

namespace UE::ShaderAudit
{
	namespace ZenBackendPrivate
	{
		/**
		 * ListBuildContents calls in flight across all backends. Each is one zen.exe process holding one task worker,
		 * and a canceled call keeps running, so a new backend must count the calls of the one it replaced.
		 * Game thread only.
		 */
		int32 GListRequestsInFlight = 0;

		/** Exact manifest files for one format key; paths are relative to the build root and never stat'd. */
		struct FZenManifestFormat
		{
			TArray<UE::Zen::Build::FBuildServiceInstance::FBuildFile> SHKFiles;
			TArray<UE::Zen::Build::FBuildServiceInstance::FBuildFile> BytecodeFiles;
		};

		FString NormalizeZenBranchName(const FString& Branch)
		{
			FString Normalized = Branch;
			Normalized.RemoveFromStart(TEXT("//"));
			while (Normalized.RemoveFromStart(TEXT("+")))
			{
			}
			return Normalized.Replace(TEXT("/"), TEXT("-")).Replace(TEXT("+"), TEXT("-")).Replace(TEXT("."), TEXT("-")).ToLower();
		}

		FString GetBuildGroup(const UE::Zen::Build::FBuildServiceInstance::FBuildRecord& Record)
		{
			FCbFieldView Field = Record.Metadata.FindIgnoreCase("buildgroup");
			return Field.IsString() && !Field.HasError() ? FString(FUTF8ToTCHAR(Field.AsString())) : FString();
		}

		/**
		 * Split a buildgroup such as ++Project+Release-1.0-CL-12345 into its branch and CL. A suffix after the CL, e.g. -PF-1, is ignored.
		 * Fails unless the branch starts with ++ and holds no path separator.
		 */
		bool ParseBuildGroup(const FString& BuildGroup, FString& OutRawBranch, int32& OutChangelist)
		{
			const int32 Marker = BuildGroup.Find(TEXT("-CL-"), ESearchCase::CaseSensitive, ESearchDir::FromEnd);
			const FString RawBranch = Marker > 0 ? BuildGroup.Left(Marker) : FString();
			FString CLText = Marker > 0 ? BuildGroup.Mid(Marker + 4) : FString();
			int32 SuffixIndex = INDEX_NONE;
			if (CLText.FindChar(TEXT('-'), SuffixIndex))
			{
				CLText.LeftInline(SuffixIndex);
			}
			bool bValidCL = !CLText.IsEmpty();
			for (const TCHAR Character : CLText)
			{
				bValidCL &= Character >= TEXT('0') && Character <= TEXT('9');
			}
			if (!bValidCL || !RawBranch.StartsWith(TEXT("++")) || RawBranch.Contains(TEXT("/")) || RawBranch.Contains(TEXT("\\")))
			{
				return false;
			}
			OutRawBranch = RawBranch;
			OutChangelist = FCString::Atoi(*CLText);
			return true;
		}

		/**
		 * Read the branch from a record's buildgroup metadata, e.g. ++Project+Release-1.0 from ++Project+Release-1.0-CL-12345.
		 * Zen stream names lose this spelling, and SHK file names and the local cache use it. Parses metadata only; no file access.
		 * Fails unless the CL matches and the branch normalizes to ZenBranch.
		 */
		bool TryGetBuildGroupBranch(const UE::Zen::Build::FBuildServiceInstance::FBuildRecord& Record, int32 ExpectedChangelist, const FString& ZenBranch, FString& OutRawBranch)
		{
			FString RawBranch;
			int32 Changelist = 0;
			if (!ParseBuildGroup(GetBuildGroup(Record), RawBranch, Changelist) || Changelist != ExpectedChangelist
				|| NormalizeZenBranchName(RawBranch) != NormalizeZenBranchName(ZenBranch))
			{
				return false;
			}
			OutRawBranch = MoveTemp(RawBranch);
			return true;
		}

		/**
		 * Cook platform of a record whose buildgroup branch is BuildGroupBranch at Changelist, with a name safe for a cache folder.
		 * ZenBranch is the stream the record was listed from.
		 */
		bool TryGetArtifactTarget(const FString& Namespace, const UE::Zen::Build::FBuildServiceInstance::FBuildRecord& Record,
			int32 Changelist, const FString& ZenBranch, const FString& BuildGroupBranch, FString& OutTarget)
		{
			FString RawBranch;
			FString Target = Record.GetCookPlatform();
			if (!TryGetBuildGroupBranch(Record, Changelist, ZenBranch, RawBranch) || RawBranch != BuildGroupBranch
				|| Target.IsEmpty() || Target.Contains(TEXT("/")) || Target.Contains(TEXT("\\")) || Namespace.IsEmpty() || Record.BucketId.IsEmpty())
			{
				return false;
			}
			OutTarget = MoveTemp(Target);
			return true;
		}

		FCbObject MakeCommitQuery(int32 Changelist)
		{
			FCbWriter QueryWriter;
			QueryWriter.BeginObject();
			QueryWriter.BeginObject("commit");
			QueryWriter.AddInteger("$eq", Changelist);
			QueryWriter.EndObject();
			QueryWriter.EndObject();
			return QueryWriter.Save().AsObject();
		}

		/** Cook platform up to the first '_', as used by the local cache folders: Android_ASTCClient -> Android. */
		FString GetTargetType(const FString& Target)
		{
			int32 UnderscoreIndex = INDEX_NONE;
			return Target.FindChar(TEXT('_'), UnderscoreIndex) ? Target.Left(UnderscoreIndex) : Target;
		}

		/**
		 * Index every part of the build keyed by FNasBuildGroup::MakeFormatKey(TargetType, FormatName, false).
		 * Names follow the local cache scanner: ShaderStableInfo-<Library>-<Format>.shk and
		 * ShaderArchive-<Library>-<Format>-<ShaderFormat>.ushaderbytecode. Bytecode is kept only when an SHK of the same
		 * library and format exists. Returns false and empties OutFormats on cancellation.
		 */
		bool BuildZenManifestFormats(
			const UE::Zen::Build::FBuildServiceInstance::FListBuildContentsResult& Contents,
			const FString& Target,
			const std::atomic<bool>& CancelToken,
			TMap<FString, FZenManifestFormat>& OutFormats)
		{
			using FBuildFile = UE::Zen::Build::FBuildServiceInstance::FBuildFile;
			using FBuildPart = UE::Zen::Build::FBuildServiceInstance::FBuildPart;

			OutFormats.Reset();
			const FString TargetType = GetTargetType(Target);
			// Files are cached by clean name, so a file listed in two parts must be added once.
			TSet<FString> AddedNames;
			auto AddManifestFile = [&AddedNames](TArray<FBuildFile>& Files, const FBuildFile& Source)
			{
				bool bAlreadyAdded = false;
				AddedNames.Add(FPaths::GetCleanFilename(Source.Name), &bAlreadyAdded);
				if (bAlreadyAdded)
				{
					return;
				}
				FBuildFile& Added = Files.AddDefaulted_GetRef();
				Added.Name = Source.Name;
				Added.RawSize = Source.RawSize;
			};
			auto SplitLastHyphen = [](const FBuildFile& File, const TCHAR* Prefix, const TCHAR* Extension, FString& OutHead, FString& OutTail)
			{
				FString Stem = FPaths::GetCleanFilename(File.Name);
				int32 Split = INDEX_NONE;
				if (!Stem.RemoveFromStart(Prefix, ESearchCase::CaseSensitive) || !Stem.RemoveFromEnd(Extension, ESearchCase::CaseSensitive)
					|| !Stem.FindLastChar(TEXT('-'), Split) || Split == 0 || Split == Stem.Len() - 1
					|| !FShaderAuditZenTransfer::IsValidRelativeFilePath(File.Name))
				{
					return false;
				}
				OutHead = Stem.Left(Split);
				OutTail = Stem.Mid(Split + 1);
				return true;
			};
			// Some builds, e.g. Test-ASan, have no metadata part and stage these files in the default part.
			TMap<FString, FString> FormatKeyByLibrary;
			TMap<FString, const FBuildFile*> AssetInfoByPath;
			for (const TPair<FString, FBuildPart>& Part : Contents.BuildContents)
			{
				for (const FBuildFile& File : Part.Value.Files)
				{
					if (File.Name.EndsWith(TEXT(".assetinfo.json"), ESearchCase::CaseSensitive)
						&& FShaderAuditZenTransfer::IsValidRelativeFilePath(File.Name))
					{
						AssetInfoByPath.Add(File.Name, &File);
					}
					FString Library;
					FString Format;
					if (SplitLastHyphen(File, TEXT("ShaderStableInfo-"), TEXT(".shk"), Library, Format))
					{
						const FString FormatKey = FNasBuildGroup::MakeFormatKey(TargetType, Format, false);
						FormatKeyByLibrary.Add(Library + TEXT("-") + Format, FormatKey);
						AddManifestFile(OutFormats.FindOrAdd(FormatKey).SHKFiles, File);
					}
				}
			}
			for (const TPair<FString, FBuildPart>& Part : Contents.BuildContents)
			{
				for (const FBuildFile& File : Part.Value.Files)
				{
					if (CancelToken.load(std::memory_order_relaxed))
					{
						OutFormats.Reset();
						return false;
					}
					FString LibraryAndFormat;
					FString ShaderFormat;
					const FString* FormatKey = SplitLastHyphen(File, TEXT("ShaderArchive-"), TEXT(".ushaderbytecode"), LibraryAndFormat, ShaderFormat)
						? FormatKeyByLibrary.Find(LibraryAndFormat) : nullptr;
					if (FormatKey)
					{
						TArray<FBuildFile>& BytecodeFiles = OutFormats.FindChecked(*FormatKey).BytecodeFiles;
						AddManifestFile(BytecodeFiles, File);
						const FString AssetInfoPath = FPaths::Combine(FPaths::GetPath(File.Name),
							TEXT("ShaderAssetInfo-") + LibraryAndFormat + TEXT("-") + ShaderFormat + TEXT(".assetinfo.json"));
						if (const FBuildFile* const* AssetInfo = AssetInfoByPath.Find(AssetInfoPath))
						{
							AddManifestFile(BytecodeFiles, **AssetInfo);
						}
					}
				}
			}
			return true;
		}

		/** The one build list retriever for this process. Game thread only. */
		TSharedRef<UE::Zen::Build::FBuildListRetriever> GetZenBuildListRetriever()
		{
			check(IsInGameThread());
			// Intentionally leaked. FBuildListRetriever and its FBuildServiceInstance capture raw this in their async
			// callbacks, and the API cannot cancel them or report when they finish, so freeing the retriever while a
			// connect or query runs is a use-after-free. Remove the leak once the retriever keeps itself alive until
			// its callbacks complete.
			static TSharedRef<UE::Zen::Build::FBuildListRetriever>* const Retriever =
				new TSharedRef<UE::Zen::Build::FBuildListRetriever>(MakeShared<UE::Zen::Build::FBuildListRetriever>());
			return *Retriever;
		}

		struct FZenCatalogRequests
		{
			TArray<TUniqueFunction<void(bool)>> Waiters;
			FTSTicker::FDelegateHandle PollHandle;
			double LastSuccessSeconds = -1.0;
			/** A request not answered within TimeoutSeconds fails, so a stuck retriever can't block every later request. */
			static constexpr double TimeoutSeconds = 60.0;
			double StartSeconds = 0.0;
			bool bHandlerInstalled = false;
			/** Stays set until the waiters run, so a request in between joins them instead of refreshing the catalog they read. */
			bool bInFlight = false;
			/** The result is known and the waiters run on the next tick. */
			bool bFinishing = false;
			/** The retriever is connected but busy; refresh once it is ready. */
			bool bRefreshPending = false;
		};

		FZenCatalogRequests& GetZenCatalogRequests()
		{
			// Leaked together with the retriever, whose ready callback reads it.
			static FZenCatalogRequests* const Requests = new FZenCatalogRequests();
			return *Requests;
		}

		void FinishZenCatalogRequests(bool bConnected)
		{
			check(IsInGameThread());
			FZenCatalogRequests& Requests = GetZenCatalogRequests();
			if (Requests.bFinishing)
			{
				return;
			}
			Requests.bFinishing = true;
			Requests.bRefreshPending = false;
			// The retriever reports a failed namespace refresh as ready, so an empty catalog counts as a failure.
			const bool bSucceeded = bConnected && !GetZenBuildListRetriever()->GetServiceInstance()->GetNamespacesAndBuckets().IsEmpty();
			Requests.LastSuccessSeconds = bSucceeded ? FPlatformTime::Seconds() : -1.0;
			// Deferred so waiters never run inside their caller or start a query from inside a retriever callback.
			FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([bSucceeded](float /*DeltaTime*/)
			{
				FZenCatalogRequests& Requests = GetZenCatalogRequests();
				TArray<TUniqueFunction<void(bool)>> Waiters = MoveTemp(Requests.Waiters);
				Requests.bInFlight = false;
				Requests.bFinishing = false;
				for (TUniqueFunction<void(bool)>& Waiter : Waiters)
				{
					Waiter(bSucceeded);
				}
				return false;
			}));
		}

		bool PollZenCatalogRequests(float /*DeltaTime*/)
		{
			FZenCatalogRequests& Requests = GetZenCatalogRequests();
			if (!Requests.bInFlight || Requests.bFinishing)
			{
				Requests.PollHandle.Reset();
				return false;
			}
			const TSharedRef<UE::Zen::Build::FBuildListRetriever> Retriever = GetZenBuildListRetriever();
			if (Requests.bRefreshPending && Retriever->IsReadyForQuery())
			{
				Requests.bRefreshPending = false;
				Retriever->Refresh();
			}
			else if (FPlatformTime::Seconds() - Requests.StartSeconds > FZenCatalogRequests::TimeoutSeconds
				|| (!Retriever->IsConnected()
					&& Retriever->GetServiceInstance()->GetConnectionState() == UE::Zen::Build::FBuildServiceInstance::EConnectionState::ConnectionFailed))
			{
				Requests.PollHandle.Reset();
				FinishZenCatalogRequests(false);
				return false;
			}
			return true;
		}

		/**
		 * Refresh the Zen namespace and bucket catalog on the shared retriever, connecting first if needed, then call OnDone.
		 * Requests made while a refresh runs share its result. bConnected is false if the connection or refresh failed or could not start.
		 * If the last successful refresh is at most MaxAgeSeconds old and the retriever is idle, OnDone reuses it on the next tick.
		 * Game thread only; OnDone runs on the game thread.
		 */
		void RequestZenCatalog(TUniqueFunction<void(bool bConnected)>&& OnDone, double MaxAgeSeconds = 0.0)
		{
			check(IsInGameThread());
			FZenCatalogRequests& Requests = GetZenCatalogRequests();
			const TSharedRef<UE::Zen::Build::FBuildListRetriever> Retriever = GetZenBuildListRetriever();
			if (!Requests.bInFlight && MaxAgeSeconds > 0.0 && Requests.LastSuccessSeconds >= 0.0 && Retriever->IsReadyForQuery()
				&& FPlatformTime::Seconds() - Requests.LastSuccessSeconds <= MaxAgeSeconds)
			{
				// Deferred so OnDone never runs inside its caller.
				const TSharedRef<TUniqueFunction<void(bool)>> SharedOnDone = MakeShared<TUniqueFunction<void(bool)>>(MoveTemp(OnDone));
				FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([SharedOnDone](float /*DeltaTime*/)
				{
					(*SharedOnDone)(true);
					return false;
				}));
				return;
			}

			Requests.Waiters.Add(MoveTemp(OnDone));
			if (Requests.bInFlight)
			{
				return;
			}

			if (!Requests.bHandlerInstalled)
			{
				Requests.bHandlerInstalled = true;
				// Runs on the game thread, from the retriever's core-ticker callback, after every namespace refresh.
				Retriever->SetOnReadyForQuery([]()
				{
					if (GetZenCatalogRequests().bInFlight)
					{
						FinishZenCatalogRequests(true);
					}
				});
			}

			Requests.bInFlight = true;
			Requests.bRefreshPending = false;
			Requests.StartSeconds = FPlatformTime::Seconds();
			const UE::Zen::Build::FBuildServiceInstance::EConnectionState State = Retriever->GetServiceInstance()->GetConnectionState();
			if (Retriever->IsReadyForQuery())
			{
				Retriever->Refresh();
			}
			else if (Retriever->IsConnected())
			{
				Requests.bRefreshPending = true;
			}
			else if (State == UE::Zen::Build::FBuildServiceInstance::EConnectionState::NotStarted
				|| State == UE::Zen::Build::FBuildServiceInstance::EConnectionState::ConnectionFailed)
			{
				Retriever->ConnectToBuildService();
				if (Retriever->GetServiceInstance()->GetConnectionState() == UE::Zen::Build::FBuildServiceInstance::EConnectionState::NotStarted)
				{
					FinishZenCatalogRequests(false);
					return;
				}
			}

			if (Requests.bInFlight && !Requests.PollHandle.IsValid())
			{
				Requests.PollHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateStatic(&PollZenCatalogRequests), 0.25f);
			}
		}

		/** The build's createdAt metadata, parsed the same way as FBuildListRetriever does. */
		FDateTime GetCreatedAt(const UE::Zen::Build::FBuildServiceInstance::FBuildRecord& Record, const FDateTime& Fallback)
		{
			FDateTime CreatedAt;
			if (FCbFieldView Field = Record.Metadata.FindIgnoreCase("createdAt"); Field.HasValue() && !Field.HasError())
			{
				if (Field.IsString())
				{
					FDateTime::ParseIso8601(*FString(Field.AsString()), CreatedAt);
				}
				else if (Field.IsDateTime())
				{
					CreatedAt = Field.AsDateTime();
				}
			}
			return CreatedAt == FDateTime() ? Fallback : CreatedAt;
		}

		/** The Date column shows the newest file time, so Zen files carry their build's creation time. */
		void AddFileDate(FSessionFileInventory& Inventory, const FString& FileName, const FDateTime& CreatedAt, uint64 Size)
		{
			if (CreatedAt != FDateTime())
			{
				Inventory.FileStats.Add(FileName, FFileStatData(CreatedAt, CreatedAt, CreatedAt, static_cast<int64>(Size), false, true));
			}
		}

		bool IsBucketInStream(const FString& BucketId, const FString& Stream)
		{
			UE::Zen::Build::FBuildListRetriever::FBucketInfo BucketInfo;
			return UE::Zen::Build::FBuildListRetriever::GetBucketInfo(BucketId, BucketInfo)
				&& BucketInfo.Stream.Equals(Stream, ESearchCase::IgnoreCase);
		}

		FString GetCurrentProjectName()
		{
			return FPaths::IsProjectFilePathSet()
				? FPaths::GetBaseFilename(FPaths::GetProjectFilePath())
				: FString(FApp::GetProjectName());
		}

		FString GetStagingRoot()
		{
			return FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("ShaderAuditZenStaging"));
		}

		/**
		 * Canceled transfers keep their staging folders, because zen.exe may still write to them.
		 * Delete the folders old enough that no transfer, from this editor or another one, still uses them.
		 */
		void DeleteStaleStagingDirs()
		{
			const FDateTime Cutoff = FDateTime::UtcNow() - FTimespan::FromDays(1.0);
			TArray<FString> StaleDirs;
			IFileManager::Get().IterateDirectoryStat(*GetStagingRoot(), [&StaleDirs, &Cutoff](const TCHAR* Path, const FFileStatData& StatData)
			{
				if (StatData.bIsDirectory && StatData.ModificationTime < Cutoff)
				{
					StaleDirs.Add(Path);
				}
				return true;
			});
			for (const FString& Dir : StaleDirs)
			{
				IFileManager::Get().DeleteDirectory(*Dir, /*RequireExists=*/ false, /*Tree=*/ true);
			}
		}

		/**
		 * Move a finished transfer's file into the cache through a temporary file, so DestPath only ever holds a complete file.
		 * A cross-volume move copies the file. Any thread.
		 */
		bool PublishStagedFile(const FString& StagedPath, const FString& DestPath, uint64 RawSize)
		{
			IFileManager& FileManager = IFileManager::Get();
			const FString TempPath = DestPath + TEXT(".") + FGuid::NewGuid().ToString(EGuidFormats::Digits) + TEXT(".sav-download");
			bool bPublished = FileManager.MakeDirectory(*FPaths::GetPath(DestPath), true)
				&& FileManager.Move(*TempPath, *StagedPath, false, true, false, true);
			if (!bPublished)
			{
				bPublished = FileManager.Copy(*TempPath, *StagedPath, true, true) == COPY_OK;
			}
			bPublished = bPublished && FileManager.FileSize(*TempPath) == static_cast<int64>(RawSize)
				&& FileManager.Move(*DestPath, *TempPath, true, true, false, true);
			FileManager.Delete(*TempPath, false, true, true);
			return bPublished;
		}
	}

	FShaderAuditZenBackend::FShaderAuditZenBackend()
	{
		// Recursive deletes of large staging trees must not block the source switch.
		Async(EAsyncExecution::ThreadPool, []() { ZenBackendPrivate::DeleteStaleStagingDirs(); });
	}

	FShaderAuditZenBackend::~FShaderAuditZenBackend()
	{
		if (QueryRetryHandle.IsValid())
		{
			FTSTicker::GetCoreTicker().RemoveTicker(QueryRetryHandle);
		}
		if (PumpRetryHandle.IsValid())
		{
			FTSTicker::GetCoreTicker().RemoveTicker(PumpRetryHandle);
		}
		if (LoadPumpHandle.IsValid())
		{
			FTSTicker::GetCoreTicker().RemoveTicker(LoadPumpHandle);
		}
		if (LoadTickHandle.IsValid())
		{
			FTSTicker::GetCoreTicker().RemoveTicker(LoadTickHandle);
		}
		CancelDiscovery();
		ClearPendingLoads();
		CancelLoad();
		if (ActiveLoad.IsValid() && ActiveLoad->Publish.IsValid())
		{
			// A cross-volume publish copies the file, so don't wait for it here. Keep the load, including the staged
			// file the publish reads, until it ends, and block Clear Cache in the next backend meanwhile.
			++NumDetachedCacheWrites;
			FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Load = TSharedPtr<FLoadState>(ActiveLoad.Release())](float /*DeltaTime*/)
			{
				if (!Load->Publish.IsReady())
				{
					return true;
				}
				--NumDetachedCacheWrites;
				return false;
			}), 0.1f);
		}
	}

	FText FShaderAuditZenBackend::GetSourceDisplayName() const
	{
		return LOCTEXT("SourceZen", "Zen");
	}

	bool FShaderAuditZenBackend::GetProjectStreams(FString& OutZenProject, TArray<FString>& OutStreams)
	{
		OutZenProject.Reset();
		OutStreams.Reset();
		const FString Project = ZenBackendPrivate::GetCurrentProjectName();
		if (Project.IsEmpty())
		{
			return false;
		}
		const TSharedRef<UE::Zen::Build::FBuildListRetriever> Retriever = ZenBackendPrivate::GetZenBuildListRetriever();
		for (const TPair<FString, FString>& NamespaceAndBucket : Retriever->GetServiceInstance()->GetNamespacesAndBuckets())
		{
			UE::Zen::Build::FBuildListRetriever::FBucketInfo BucketInfo;
			if (UE::Zen::Build::FBuildListRetriever::GetBucketInfo(NamespaceAndBucket.Value, BucketInfo)
				&& BucketInfo.BuildType == TEXT("staged-build")
				&& BucketInfo.Project.Equals(Project, ESearchCase::IgnoreCase)
				&& !BucketInfo.Stream.IsEmpty())
			{
				OutZenProject = BucketInfo.Project;
				OutStreams.AddUnique(BucketInfo.Stream);
			}
		}
		OutStreams.Sort();
		return !OutStreams.IsEmpty();
	}

	void FShaderAuditZenBackend::QueryAvailability(TUniqueFunction<void(bool bAvailable)>&& OnDone)
	{
		ZenBackendPrivate::RequestZenCatalog([OnDone = MoveTemp(OnDone)](bool bConnected) mutable
		{
			FString ZenProject;
			TArray<FString> ProjectStreams;
			OnDone(bConnected && GetProjectStreams(ZenProject, ProjectStreams));
		});
	}

	// ------------------------------------------------------------------------
	// Catalog and build list
	// ------------------------------------------------------------------------

	void FShaderAuditZenBackend::ClearRows()
	{
		CancelDiscovery();
		if (!PendingLoads.IsEmpty())
		{
			// Queued requests belong to the old build list.
			SetLoadError(FString(), FString(), FString::Printf(TEXT("Zen: %d queued load(s) canceled because the build list changed."), PendingLoads.Num()));
		}
		ClearPendingLoads();
		for (auto GroupIt = GetGroups().CreateIterator(); GroupIt; ++GroupIt)
		{
			for (auto It = GroupIt.Value()->Formats.CreateIterator(); It; ++It)
			{
				if (!FNasBuildGroup::IsFormatCached(It.Key()))
				{
					It.RemoveCurrent();
				}
			}
			if (GroupIt.Value()->Formats.IsEmpty())
			{
				GetExpandedGroups().Remove(GroupIt.Key());
				GroupIt.RemoveCurrent();
			}
		}
		ArtifactsByGroup.Empty();
		BuildGroupBranchByGroup.Empty();
		DiscoveryComplete.Empty();
		ManifestFormats.Empty();
	}

	void FShaderAuditZenBackend::Reset()
	{
		++Generation;
		++LoadEpoch;
		LoadBatchEpoch = LoadEpoch;
		BatchTotalBytes = 0;
		BatchCompletedBytes = 0;
		BatchTotalFormats = 0;
		BatchCompletedFormats = 0;
		ClearPendingLoads();
		CancelLoad();
		LastLoadError.Empty();
		LastLoadErrorGroupKey.Empty();
		LastLoadErrorFormatKey.Empty();
		ResetLocalCache();
		GetGroups().Empty();
		GetExpandedGroups().Empty();
		ClearRows();
		bCatalogInFlight = false;
		BuildQueryState = EBuildQueryState::Idle;
		StatusMessage.Empty();
		BroadcastChanged();
	}

	void FShaderAuditZenBackend::RequestCatalog(double MaxAgeSeconds)
	{
		if (bCatalogInFlight)
		{
			return;
		}
		bCatalogInFlight = true;
		SetStatus(TEXT("Connecting to Zen and retrieving the build catalog..."));
		BroadcastChanged();

		const uint32 CatalogGeneration = Generation;
		const TWeakPtr<FShaderAuditZenBackend> WeakThis = AsZenShared();
		ZenBackendPrivate::RequestZenCatalog([WeakThis, CatalogGeneration](bool bConnected)
		{
			const TSharedPtr<FShaderAuditZenBackend> This = WeakThis.Pin();
			if (This.IsValid() && This->Generation == CatalogGeneration && This->bCatalogInFlight)
			{
				This->OnCatalogReady(bConnected);
			}
		}, MaxAgeSeconds);
	}

	void FShaderAuditZenBackend::OnCatalogReady(bool bConnected)
	{
		bCatalogInFlight = false;
		if (!bConnected || !GetProjectStreams(ZenProject, Streams))
		{
			ClearRows();
		}
		if (!bConnected)
		{
			// A stale stream would start a query that waits forever for the disconnected retriever.
			Streams.Reset();
			SetStatus(TEXT("Zen connection or catalog refresh failed."));
			BroadcastChanged();
			return;
		}
		if (Streams.IsEmpty())
		{
			SetStatus(FString::Printf(TEXT("Zen build catalog has no staged builds for %s."), *ZenBackendPrivate::GetCurrentProjectName()));
			BroadcastChanged();
			return;
		}
		if (!Streams.Contains(SelectedStream))
		{
			const FString CurrentBranch = ZenBackendPrivate::NormalizeZenBranchName(FApp::GetBranchName());
			const FString* Match = Streams.FindByPredicate([&CurrentBranch](const FString& Stream)
			{
				return ZenBackendPrivate::NormalizeZenBranchName(Stream) == CurrentBranch;
			});
			SelectedStream = Match ? *Match : Streams[0];
		}
		QueryBuilds();
	}

	bool FShaderAuditZenBackend::IsGroupInBranch(const FNasBuildGroup& Group, const FString& Branch) const
	{
		return ArtifactsByGroup.Contains(Group.GetGroupKey())
			|| ZenBackendPrivate::NormalizeZenBranchName(Group.Branch) == ZenBackendPrivate::NormalizeZenBranchName(Branch);
	}

	void FShaderAuditZenBackend::SelectBranch(const FString& Branch)
	{
		if (Branch == SelectedStream || !Streams.Contains(Branch))
		{
			return;
		}
		SelectedStream = Branch;
		// A new query would invalidate the pending catalog callback; OnCatalogReady queries SelectedStream instead.
		if (bCatalogInFlight)
		{
			return;
		}
		QueryBuilds();
	}

	void FShaderAuditZenBackend::QueryBuilds()
	{
		const uint32 QueryGeneration = ++Generation;
		ClearRows();
		QueriedStream = SelectedStream;
		BuildQueryState = EBuildQueryState::WaitingForRetriever;
		BuildQueryStartSeconds = FPlatformTime::Seconds();
		bQueryReissued = false;
		SetStatus(FString::Printf(TEXT("Querying Zen builds for %s / %s..."), *ZenProject, *QueriedStream));
		BroadcastChanged();
		TryStartBuildQuery(QueryGeneration);
	}

	void FShaderAuditZenBackend::TryStartBuildQuery(uint32 QueryGeneration)
	{
		if (QueryGeneration != Generation || BuildQueryState != EBuildQueryState::WaitingForRetriever)
		{
			return;
		}

		const TSharedRef<UE::Zen::Build::FBuildListRetriever> Retriever = ZenBackendPrivate::GetZenBuildListRetriever();
		const TWeakPtr<FShaderAuditZenBackend> WeakThis = AsZenShared();
		const FString Stream = QueriedStream;
		// The shared retriever runs one query at a time; an older query may still be running.
		const bool bIssued = Retriever->IsReadyForQuery() && Retriever->QueryBuildGroups(ZenProject, TEXT("staged-build"), Stream,
			[WeakThis, QueryGeneration, Stream](const TArrayView<TSharedRef<UE::Zen::Build::FBuildListRetriever::FBuildGroup>>& InBuildGroups)
			{
				TArray<TSharedRef<UE::Zen::Build::FBuildListRetriever::FBuildGroup>> BuildGroups(InBuildGroups.GetData(), InBuildGroups.Num());
				// The retriever clears its callback after this returns, so a new query must not start from inside it.
				Async(EAsyncExecution::TaskGraphMainThread, [WeakThis, QueryGeneration, Stream, BuildGroups = MoveTemp(BuildGroups)]()
				{
					const TSharedPtr<FShaderAuditZenBackend> This = WeakThis.Pin();
					if (!This.IsValid() || This->Generation != QueryGeneration || This->BuildQueryState != EBuildQueryState::Running)
					{
						return;
					}
					// A retriever handler bound twice by a connect retry can mark the retriever ready too early, and a later
					// query then takes over the callback of an earlier one. Drop results from another stream and ask again.
					const bool bOtherStream = BuildGroups.ContainsByPredicate([&Stream](const TSharedRef<UE::Zen::Build::FBuildListRetriever::FBuildGroup>& Group)
					{
						for (const TPair<FString, UE::Zen::Build::FBuildServiceInstance::FBuildRecord>& Artifact : Group->NamedArtifacts)
						{
							if (!ZenBackendPrivate::IsBucketInStream(Artifact.Value.BucketId, Stream))
							{
								return true;
							}
						}
						return false;
					});
					if (bOtherStream && !This->bQueryReissued)
					{
						This->bQueryReissued = true;
						This->BuildQueryState = EBuildQueryState::WaitingForRetriever;
						This->TryStartBuildQuery(QueryGeneration);
						return;
					}
					This->BuildQueryState = EBuildQueryState::Idle;
					This->MergeBuildGroups(BuildGroups, Stream);
					for (const FString& GroupKey : This->GetExpandedGroups())
					{
						if (This->ArtifactsByGroup.Contains(GroupKey) && !This->DiscoveryComplete.Contains(GroupKey)
							&& !This->DiscoveryAttempts.Contains(GroupKey) && !This->DiscoveryQueue.Contains(GroupKey))
						{
							This->EnqueueDiscovery(GroupKey);
						}
					}
					This->PumpDiscovery();
					This->SetStatus(FString::Printf(TEXT("Zen loaded %d build(s)."), This->GetGroups().Num()));
					This->BroadcastChanged();
				});
			});

		if (bIssued)
		{
			BuildQueryState = EBuildQueryState::Running;
		}
		if (QueryRetryHandle.IsValid())
		{
			return;
		}
		// Retries while the retriever is busy and times out a query whose retriever or callback never comes back.
		QueryRetryHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([WeakThis](float /*DeltaTime*/)
		{
			const TSharedPtr<FShaderAuditZenBackend> This = WeakThis.Pin();
			if (!This.IsValid())
			{
				return false;
			}
			if (This->BuildQueryState != EBuildQueryState::Idle
				&& FPlatformTime::Seconds() - This->BuildQueryStartSeconds > BuildQueryTimeoutSeconds)
			{
				This->BuildQueryState = EBuildQueryState::Idle;
				This->SetStatus(TEXT("Zen build query timed out. Click Refresh to try again."));
				This->BroadcastChanged();
			}
			if (This->BuildQueryState == EBuildQueryState::WaitingForRetriever)
			{
				This->TryStartBuildQuery(This->Generation);
			}
			if (This->BuildQueryState == EBuildQueryState::Idle)
			{
				This->QueryRetryHandle.Reset();
				return false;
			}
			return true;
		}), 0.25f);
	}

	void FShaderAuditZenBackend::MergeBuildGroups(const TArray<TSharedRef<UE::Zen::Build::FBuildListRetriever::FBuildGroup>>& BuildGroups, const FString& Stream)
	{
		for (const TSharedRef<UE::Zen::Build::FBuildListRetriever::FBuildGroup>& ZenBuildGroup : BuildGroups)
		{
			if (ZenBuildGroup->Changelist <= 0)
			{
				continue;
			}

			// Dedicated servers cook no shaders, so their builds carry no SHKs.
			TArray<FArtifact> Artifacts;
			for (const TPair<FString, UE::Zen::Build::FBuildServiceInstance::FBuildRecord>& ArtifactPair : ZenBuildGroup->NamedArtifacts)
			{
				const FString CookPlatform = ArtifactPair.Value.GetCookPlatform();
				const bool bIsServer = CookPlatform.IsEmpty()
					? ArtifactPair.Key.Contains(TEXT("Server"))
					: CookPlatform.EndsWith(TEXT("Server"));
				if (!bIsServer && ZenBackendPrivate::IsBucketInStream(ArtifactPair.Value.BucketId, Stream))
				{
					Artifacts.Add({ ZenBuildGroup->Namespace, ArtifactPair.Value, ZenBackendPrivate::GetCreatedAt(ArtifactPair.Value, ZenBuildGroup->CreatedAt) });
				}
			}
			if (Artifacts.IsEmpty())
			{
				continue;
			}

			// Key rows by the buildgroup branch so they merge with local cache entries, which use the same spelling.
			FString BuildGroupBranch;
			bool bConflict = false;
			for (const FArtifact& Artifact : Artifacts)
			{
				FString RawBranch;
				if (ZenBackendPrivate::TryGetBuildGroupBranch(Artifact.Record, ZenBuildGroup->Changelist, Stream, RawBranch))
				{
					bConflict |= !BuildGroupBranch.IsEmpty() && BuildGroupBranch != RawBranch;
					BuildGroupBranch = RawBranch;
				}
			}
			if (bConflict)
			{
				BuildGroupBranch.Reset();
			}

			const FString Branch = BuildGroupBranch.IsEmpty() ? Stream : BuildGroupBranch;
			const FString GroupKey = FNasBuildGroup::MakeGroupKey(Branch, ZenBuildGroup->Changelist);
			TSharedPtr<FNasBuildGroup>& GroupPtr = GetGroups().FindOrAdd(GroupKey);
			if (!GroupPtr.IsValid())
			{
				GroupPtr = MakeShared<FNasBuildGroup>();
				GroupPtr->Branch = Branch;
				GroupPtr->CL = ZenBuildGroup->Changelist;
			}
			if (!BuildGroupBranch.IsEmpty())
			{
				BuildGroupBranchByGroup.Add(GroupKey, BuildGroupBranch);
			}

			ArtifactsByGroup.FindOrAdd(GroupKey).Append(MoveTemp(Artifacts));
		}
	}

	// ------------------------------------------------------------------------
	// SHK discovery
	// ------------------------------------------------------------------------

	void FShaderAuditZenBackend::CancelDiscovery()
	{
		for (TPair<FString, FDiscoveryAttempt>& Pair : DiscoveryAttempts)
		{
			Pair.Value.CancelToken->store(true, std::memory_order_relaxed);
		}
		DiscoveryAttempts.Empty();
		DiscoveryQueue.Empty();
		DiscoveryPlatformsDone = 0;
		DiscoveryPlatformsTotal = 0;
	}

	bool FShaderAuditZenBackend::IsDiscoveryAttemptCurrent(const FDiscoveryState& State) const
	{
		const FDiscoveryAttempt* Attempt = DiscoveryAttempts.Find(State.GroupKey);
		return Generation == State.Generation && Attempt && Attempt->Id == State.AttemptId
			&& !Attempt->CancelToken->load(std::memory_order_relaxed)
			&& GetGroups().Contains(State.GroupKey);
	}

	void FShaderAuditZenBackend::OnGroupExpanded(const FString& GroupKey)
	{
		FShaderAuditBuildBackend::OnGroupExpanded(GroupKey);
		if (!ArtifactsByGroup.Contains(GroupKey) || DiscoveryComplete.Contains(GroupKey) || DiscoveryAttempts.Contains(GroupKey)
			|| DiscoveryQueue.Contains(GroupKey))
		{
			return;
		}

		EnqueueDiscovery(GroupKey);
		PumpDiscovery();
		BroadcastChanged();
	}

	void FShaderAuditZenBackend::EnqueueDiscovery(const FString& GroupKey)
	{
		check(IsInGameThread());
		if (GetNumDiscoveriesPending() == 0)
		{
			DiscoveryPlatformsDone = 0;
			DiscoveryPlatformsTotal = 0;
		}
		DiscoveryPlatformsTotal += CountCookPlatforms(GroupKey);
		DiscoveryQueue.Add(GroupKey);
	}

	int32 FShaderAuditZenBackend::CountCookPlatforms(const FString& GroupKey) const
	{
		TSet<FString> CookPlatforms;
		if (const TArray<FArtifact>* Artifacts = ArtifactsByGroup.Find(GroupKey))
		{
			for (const FArtifact& Artifact : *Artifacts)
			{
				CookPlatforms.Add(ZenBackendPrivate::GetTargetType(Artifact.Record.GetCookPlatform()));
			}
		}
		return CookPlatforms.Num();
	}

	void FShaderAuditZenBackend::MarkDiscoveryComplete(const FString& GroupKey)
	{
		check(IsInGameThread());
		DiscoveryComplete.Add(GroupKey);
	}

	void FShaderAuditZenBackend::PumpDiscovery()
	{
		while (!DiscoveryQueue.IsEmpty() && ZenBackendPrivate::GListRequestsInFlight < MaxListRequestsInFlight)
		{
			const FString GroupKey = DiscoveryQueue[0];
			if (ZenBackendPrivate::GListRequestsInFlight > 0 && ZenBackendPrivate::GListRequestsInFlight + CountCookPlatforms(GroupKey) > MaxListRequestsInFlight)
			{
				break;
			}
			DiscoveryQueue.RemoveAt(0);
			StartDiscovery(GroupKey);
		}
		if (DiscoveryQueue.IsEmpty() || PumpRetryHandle.IsValid())
		{
			return;
		}
		// The cap is shared with other backends, including destroyed ones whose requests still run, so poll for a free slot.
		PumpRetryHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([WeakThis = AsZenShared().ToWeakPtr()](float /*DeltaTime*/)
		{
			if (const TSharedPtr<FShaderAuditZenBackend> This = WeakThis.Pin())
			{
				This->PumpRetryHandle.Reset();
				const int32 NumQueued = This->DiscoveryQueue.Num();
				This->PumpDiscovery();
				// Rows read their labels once, so show the started discoveries.
				if (This->DiscoveryQueue.Num() != NumQueued)
				{
					This->BroadcastChanged();
				}
			}
			return false;
		}), 0.25f);
	}

	bool FShaderAuditZenBackend::TryMakeArtifactQuery(const FString& Namespace, const UE::Zen::Build::FBuildServiceInstance::FBuildRecord& Record,
		const FDateTime& FallbackCreatedAt, int32 Changelist, const FString& BuildGroupBranch, FArtifactQuery& OutQuery) const
	{
		FString Target;
		if (!ZenBackendPrivate::TryGetArtifactTarget(Namespace, Record, Changelist, QueriedStream, BuildGroupBranch, Target))
		{
			return false;
		}
		OutQuery.Namespace = Namespace;
		OutQuery.Bucket = Record.BucketId;
		OutQuery.BuildId = Record.BuildId;
		OutQuery.Target = Target;
		OutQuery.CreatedAt = ZenBackendPrivate::GetCreatedAt(Record, FallbackCreatedAt);
		return true;
	}

	void FShaderAuditZenBackend::StartDiscovery(const FString& GroupKey)
	{
		if (DiscoveryAttempts.Contains(GroupKey) || DiscoveryComplete.Contains(GroupKey))
		{
			return;
		}

		const int32 EstimatedPlatforms = CountCookPlatforms(GroupKey);
		auto Unavailable = [this, &GroupKey, EstimatedPlatforms](const TCHAR* Reason)
		{
			DiscoveryPlatformsDone += EstimatedPlatforms;
			MarkDiscoveryComplete(GroupKey);
			SetStatus(FString::Printf(TEXT("Zen SHK metadata unavailable: %s"), Reason));
			BroadcastChanged();
		};

		const TSharedPtr<FNasBuildGroup>* GroupPtr = GetGroups().Find(GroupKey);
		const TArray<FArtifact>* Artifacts = ArtifactsByGroup.Find(GroupKey);
		if (!GroupPtr || !GroupPtr->IsValid() || !Artifacts || Artifacts->IsEmpty())
		{
			Unavailable(TEXT("missing build artifacts."));
			return;
		}
		const FString* BuildGroupBranch = BuildGroupBranchByGroup.Find(GroupKey);
		if (!BuildGroupBranch)
		{
			Unavailable(TEXT("buildgroup branch is missing or ambiguous."));
			return;
		}

		const TSharedRef<FDiscoveryState> State = MakeShared<FDiscoveryState>();
		State->GroupKey = GroupKey;
		State->BuildGroupBranch = *BuildGroupBranch;
		State->Changelist = (*GroupPtr)->CL;
		// Format keys are TargetType|Format, so all artifacts of one target type map to the same rows. They are tried
		// one at a time because any of them may lack the SHKs.
		TMap<FString, int32> PlatformIndexByTarget;
		for (const FArtifact& Artifact : *Artifacts)
		{
			FArtifactQuery Query;
			if (!TryMakeArtifactQuery(Artifact.Namespace, Artifact.Record, Artifact.CreatedAt, State->Changelist, State->BuildGroupBranch, Query))
			{
				State->bMetadataUnavailable = true;
				continue;
			}
			const FString TargetType = ZenBackendPrivate::GetTargetType(Query.Target);
			const int32* PlatformIndex = PlatformIndexByTarget.Find(TargetType);
			const int32 Index = PlatformIndex ? *PlatformIndex : PlatformIndexByTarget.Add(TargetType, State->Platforms.AddDefaulted());
			State->Platforms[Index].Candidates.Add(MoveTemp(Query));
		}
		if (State->Platforms.IsEmpty())
		{
			Unavailable(TEXT("no artifact has a valid buildgroup and cook platform."));
			return;
		}

		FDiscoveryAttempt& Attempt = DiscoveryAttempts.FindOrAdd(GroupKey);
		Attempt.Id = ++NextAttemptId;
		Attempt.CancelToken = MakeShared<std::atomic<bool>, ESPMode::ThreadSafe>(false);
		State->AttemptId = Attempt.Id;
		State->CancelToken = Attempt.CancelToken;
		State->Generation = Generation;
		State->Remaining = State->Platforms.Num();
		Attempt.NumPlatforms = State->Platforms.Num();
		DiscoveryPlatformsTotal += State->Platforms.Num() - EstimatedPlatforms;
		SetStatus(FString::Printf(TEXT("Discovering SHKs for Zen build %s..."), *GroupKey));
		for (int32 Index = 0; Index < State->Platforms.Num(); ++Index)
		{
			FPlatformDiscovery& Platform = State->Platforms[Index];
			const FString TargetType = ZenBackendPrivate::GetTargetType(Platform.Candidates[0].Target);
			Platform.PlaceholderKey = FNasBuildGroup::MakeFormatKey(TargetType, TargetType + TEXT(": listing SHKs..."), /*bIsCached=*/ false);
			(*GroupPtr)->Formats.Add(Platform.PlaceholderKey);
			DiscoverPlatform(State, Index);
		}
	}

	void FShaderAuditZenBackend::DiscoverPlatform(const TSharedRef<FDiscoveryState>& State, int32 PlatformIndex)
	{
		using FBuildServiceInstance = UE::Zen::Build::FBuildServiceInstance;

		FPlatformDiscovery& Platform = State->Platforms[PlatformIndex];
		const TWeakPtr<FShaderAuditZenBackend> WeakThis = AsZenShared();
		const TSharedRef<FBuildServiceInstance> Service = ZenBackendPrivate::GetZenBuildListRetriever()->GetServiceInstance();
		UE::Zen::Build::FBuildListRetriever::FBucketInfo BucketInfo;
		if (Platform.NextCandidate < Platform.Candidates.Num())
		{
			const FArtifactQuery Query = Platform.Candidates[Platform.NextCandidate++];
			++ZenBackendPrivate::GListRequestsInFlight;
			Service->ListBuildContents(Query.Namespace, Query.Bucket, WriteToString<24>(Query.BuildId),
				[WeakThis, State, PlatformIndex, Query](TIoStatusOr<FBuildServiceInstance::FListBuildContentsResult>&& Contents)
				{
					TMap<FString, ZenBackendPrivate::FZenManifestFormat> ParsedFormats;
					const bool bSucceeded = Contents.IsOk() && ZenBackendPrivate::BuildZenManifestFormats(Contents.ValueOrDie(), Query.Target, *State->CancelToken, ParsedFormats);
					Async(EAsyncExecution::TaskGraphMainThread, [WeakThis, State, PlatformIndex, Query, bSucceeded, ParsedFormats = MoveTemp(ParsedFormats)]()
					{
						--ZenBackendPrivate::GListRequestsInFlight;
						const TSharedPtr<FShaderAuditZenBackend> This = WeakThis.Pin();
						if (!This.IsValid() || !This->IsDiscoveryAttemptCurrent(*State))
						{
							return;
						}
						State->bMetadataUnavailable |= !bSucceeded;
						if (ParsedFormats.IsEmpty())
						{
							This->DiscoverPlatform(State, PlatformIndex);
							return;
						}
						TSharedPtr<FNasBuildGroup>& Group = This->GetGroups().FindChecked(State->GroupKey);
						Group->Formats.Remove(State->Platforms[PlatformIndex].PlaceholderKey);
						TMap<FString, FZenFormat>& GroupFormats = This->ManifestFormats.FindOrAdd(State->GroupKey);
						for (const TPair<FString, ZenBackendPrivate::FZenManifestFormat>& Pair : ParsedFormats)
						{
							FZenFormat& Format = GroupFormats.FindOrAdd(Pair.Key);
							FSessionFileInventory& Inventory = Group->Formats.FindOrAdd(Pair.Key);
							Inventory.BytecodeTotalBytes = 0;
							auto AddFiles = [&Query, &Inventory](const TArray<FBuildServiceInstance::FBuildFile>& Files, TArray<FZenFile>& OutFiles, TArray<FString>& OutNames, auto& OutTotalBytes)
							{
								for (const FBuildServiceInstance::FBuildFile& File : Files)
								{
									OutFiles.Add({ Query.BuildId, Query.Namespace, Query.Bucket, File, Query.CreatedAt });
									OutNames.Add(File.Name);
									OutTotalBytes += File.RawSize;
									ZenBackendPrivate::AddFileDate(Inventory, File.Name, Query.CreatedAt, File.RawSize);
								}
							};
							AddFiles(Pair.Value.SHKFiles, Format.SHKFiles, Inventory.SHKFiles, Inventory.SHKTotalBytes);
							AddFiles(Pair.Value.BytecodeFiles, Format.BytecodeFiles, Inventory.BytecodeFiles, Inventory.BytecodeTotalBytes);
						}
						State->NumFormats += ParsedFormats.Num();
						This->FinishDiscovery(State);
					});
				});
		}
		else if (!Platform.bPackagedListed && !Platform.Candidates.IsEmpty()
			&& UE::Zen::Build::FBuildListRetriever::GetBucketInfo(Platform.Candidates[0].Bucket, BucketInfo))
		{
			Platform.bPackagedListed = true;
			const FString Namespace = Platform.Candidates[0].Namespace;
			const FString TargetType = ZenBackendPrivate::GetTargetType(Platform.Candidates[0].Target);
			const FString Bucket = FString::Printf(TEXT("%s.packaged-build.%s.%s"), *BucketInfo.Project, *BucketInfo.Stream, *BucketInfo.Platform);
			++ZenBackendPrivate::GListRequestsInFlight;
			Service->ListBuilds(Namespace, Bucket, ZenBackendPrivate::MakeCommitQuery(State->Changelist),
				[WeakThis, State, PlatformIndex, Namespace, TargetType](TIoStatusOr<FBuildServiceInstance::FListBuildsResult>&& Result)
				{
					TArray<FBuildServiceInstance::FBuildRecord> Records = Result.IsOk() ? Result.ConsumeValueOrDie().BuildRecords : TArray<FBuildServiceInstance::FBuildRecord>();
					Async(EAsyncExecution::TaskGraphMainThread, [WeakThis, State, PlatformIndex, Namespace, TargetType, Records = MoveTemp(Records)]()
					{
						--ZenBackendPrivate::GListRequestsInFlight;
						const TSharedPtr<FShaderAuditZenBackend> This = WeakThis.Pin();
						if (!This.IsValid() || !This->IsDiscoveryAttemptCurrent(*State))
						{
							return;
						}
						FPlatformDiscovery& Platform = State->Platforms[PlatformIndex];
						for (const FBuildServiceInstance::FBuildRecord& Record : Records)
						{
							FArtifactQuery Query;
							const bool bValid = This->TryMakeArtifactQuery(Namespace, Record, FDateTime(), State->Changelist, State->BuildGroupBranch, Query);
							if (bValid && ZenBackendPrivate::GetTargetType(Query.Target) == TargetType)
							{
								Platform.Candidates.Add(MoveTemp(Query));
							}
						}
						This->DiscoverPlatform(State, PlatformIndex);
					});
				});
		}
		else
		{
			TMap<FString, FSessionFileInventory>& Formats = GetGroups().FindChecked(State->GroupKey)->Formats;
			Formats.Remove(Platform.PlaceholderKey);
			const FString TargetType = ZenBackendPrivate::GetTargetType(Platform.Candidates[0].Target);
			Formats.Add(FNasBuildGroup::MakeFormatKey(TargetType, TargetType + TEXT(": no SHKs"), /*bIsCached=*/ false));
			FinishDiscovery(State);
		}
	}

	void FShaderAuditZenBackend::FinishDiscovery(const TSharedRef<FDiscoveryState>& State)
	{
		const FString& GroupKey = State->GroupKey;
		++DiscoveryPlatformsDone;
		++DiscoveryAttempts.FindChecked(GroupKey).PlatformsDone;
		if (--State->Remaining == 0)
		{
			DiscoveryAttempts.Remove(GroupKey);
			MarkDiscoveryComplete(GroupKey);
			SetStatus(State->NumFormats == 0
				? FString(TEXT("Zen: SHKs unavailable for this build."))
				: FString::Printf(TEXT("Zen listed %d format(s) for %s%s."), State->NumFormats, *GroupKey,
					State->bMetadataUnavailable ? TEXT(" (some metadata unavailable)") : TEXT("")));
		}
		BroadcastChanged();
	}

	bool FShaderAuditZenBackend::CanLoadFormat(const FString& GroupKey, const FString& FormatKey) const
	{
		if (IsLoadBlocked() || IsFormatLoading(GroupKey, FormatKey) || IsFormatQueued(GroupKey, FormatKey))
		{
			return false;
		}
		if (FNasBuildGroup::IsFormatCached(FormatKey))
		{
			return !IsBusy() && FShaderAuditBuildBackend::CanLoadFormat(GroupKey, FormatKey);
		}
		const TMap<FString, FZenFormat>* Formats = ManifestFormats.Find(GroupKey);
		const FZenFormat* Format = Formats ? Formats->Find(FormatKey) : nullptr;
		return Format && !Format->SHKFiles.IsEmpty();
	}

	bool FShaderAuditZenBackend::IsFormatLoading(const FString& GroupKey, const FString& FormatKey) const
	{
		return ActiveLoad.IsValid() && ActiveLoad->Status == ELoadStatus::Running && ActiveLoad->Epoch == LoadEpoch
			&& ActiveLoad->GroupKey == GroupKey
			&& FNasBuildGroup::GetBaseFormatKey(ActiveLoad->FormatKey) == FNasBuildGroup::GetBaseFormatKey(FormatKey);
	}

	bool FShaderAuditZenBackend::HasQueuedBaseFormat(const FString& GroupKey, const FString& BaseFormatKey) const
	{
		return PendingLoads.ContainsByPredicate([&GroupKey, &BaseFormatKey](const FLoadRequest& Request)
		{
			return Request.GroupKey == GroupKey && Request.BaseFormatKey == BaseFormatKey;
		});
	}

	bool FShaderAuditZenBackend::IsFormatQueued(const FString& GroupKey, const FString& FormatKey) const
	{
		return HasQueuedBaseFormat(GroupKey, FNasBuildGroup::GetBaseFormatKey(FormatKey));
	}

	bool FShaderAuditZenBackend::CanCancelFormat(const FString& GroupKey, const FString& FormatKey) const
	{
		if (IsFormatQueued(GroupKey, FormatKey))
		{
			return true;
		}
		return IsFormatLoading(GroupKey, FormatKey) && !ActiveLoad->bCancelRequested;
	}

	void FShaderAuditZenBackend::CancelFormat(const FString& GroupKey, const FString& FormatKey)
	{
		const FString BaseFormatKey = FNasBuildGroup::GetBaseFormatKey(FormatKey);
		const int32 QueuedIndex = PendingLoads.IndexOfByPredicate([&GroupKey, &BaseFormatKey](const FLoadRequest& Request)
		{
			return Request.GroupKey == GroupKey && Request.BaseFormatKey == BaseFormatKey;
		});
		if (QueuedIndex != INDEX_NONE)
		{
			RemoveLoadRequestAccounting(PendingLoads[QueuedIndex]);
			PendingLoads.RemoveAt(QueuedIndex);
			if (PendingLoads.IsEmpty() && LoadPumpHandle.IsValid())
			{
				FTSTicker::GetCoreTicker().RemoveTicker(LoadPumpHandle);
				LoadPumpHandle.Reset();
			}
			BroadcastChanged();
			return;
		}
		if (CanCancelFormat(GroupKey, FormatKey) && IsFormatLoading(GroupKey, FormatKey))
		{
			CancelLoad();
			BroadcastChanged();
		}
	}

	TOptional<float> FShaderAuditZenBackend::GetFormatProgress(const FString& GroupKey, const FString& FormatKey) const
	{
		return IsFormatLoading(GroupKey, FormatKey) ? GetActiveLoadProgress() : TOptional<float>();
	}

	bool FShaderAuditZenBackend::HasWorkInFlight() const
	{
		return FShaderAuditBuildBackend::HasWorkInFlight()
			|| bCatalogInFlight
			|| BuildQueryState != EBuildQueryState::Idle
			|| !DiscoveryAttempts.IsEmpty()
			|| !DiscoveryQueue.IsEmpty();
	}

	// ------------------------------------------------------------------------
	// Row labels
	// ------------------------------------------------------------------------

	FShaderAuditRowLabel FShaderAuditZenBackend::GetGroupBranchLabel(const FNasBuildGroup& Group) const
	{
		if (BuildGroupBranchByGroup.Contains(Group.GetGroupKey()))
		{
			return FShaderAuditBuildBackend::GetGroupBranchLabel(Group);
		}
		FShaderAuditRowLabel Label;
		Label.Text = FText::Format(LOCTEXT("ZenFallbackBranch", "{0} (Zen)"), FText::FromString(Group.Branch));
		Label.ToolTip = LOCTEXT("ZenFallbackBranchTip", "Zen stream name. The Zen build metadata does not confirm the original branch name.");
		Label.bSubdued = true;
		return Label;
	}

	FShaderAuditRowLabel FShaderAuditZenBackend::GetGroupFormatsLabel(const FNasBuildGroup& Group) const
	{
		const FString GroupKey = Group.GetGroupKey();
		if (!ArtifactsByGroup.Contains(GroupKey))
		{
			return FShaderAuditBuildBackend::GetGroupFormatsLabel(Group);
		}
		FShaderAuditRowLabel Label;
		Label.bSubdued = true;
		if (DiscoveryAttempts.Contains(GroupKey))
		{
			Label.Text = LOCTEXT("ZenFormatsScanning", "Scanning...");
		}
		else if (DiscoveryQueue.Contains(GroupKey))
		{
			Label.Text = LOCTEXT("ZenFormatsQueued", "Queued");
		}
		else if (!DiscoveryComplete.Contains(GroupKey))
		{
			Label.Text = LOCTEXT("ZenFormatsNotScanned", "Not scanned");
			Label.ToolTip = LOCTEXT("ZenFormatsNotScannedTip", "Expand this build to discover its shader formats.");
		}
		else
		{
			TSet<FString> AvailableFormats;
			for (const TPair<FString, FSessionFileInventory>& Pair : Group.Formats)
			{
				if (!Pair.Value.SHKFiles.IsEmpty())
				{
					AvailableFormats.Add(FNasBuildGroup::GetBaseFormatKey(Pair.Key));
				}
			}
			Label.Text = AvailableFormats.IsEmpty()
				? LOCTEXT("ZenFormatsEmpty", "No formats")
				: FText::Format(LOCTEXT("ZenFormatsCount", "{0} format(s)"), FText::AsNumber(AvailableFormats.Num()));
		}
		return Label;
	}

	FShaderAuditRowLabel FShaderAuditZenBackend::GetGroupStatusLabel(const FNasBuildGroup& Group) const
	{
		const FString GroupKey = Group.GetGroupKey();
		if (!ArtifactsByGroup.Contains(GroupKey))
		{
			return FShaderAuditBuildBackend::GetGroupStatusLabel(Group);
		}
		FShaderAuditRowLabel Label;
		Label.bSubdued = true;
		if (const FDiscoveryAttempt* Attempt = DiscoveryAttempts.Find(GroupKey))
		{
			Label.Text = FText::Format(LOCTEXT("ZenStatusScanning", "Zen: reading metadata... {0}/{1} platforms"),
				FText::AsNumber(Attempt->PlatformsDone), FText::AsNumber(Attempt->NumPlatforms));
		}
		else if (DiscoveryQueue.Contains(GroupKey))
		{
			Label.Text = LOCTEXT("ZenStatusQueued", "Zen: queued");
		}
		else if (Group.GetNumCachedFormats() > 0)
		{
			return FShaderAuditBuildBackend::GetGroupStatusLabel(Group);
		}
		else if (const TMap<FString, FZenFormat>* Formats = ManifestFormats.Find(GroupKey))
		{
			Label.Text = FText::Format(LOCTEXT("ZenStatusReady", "Zen: {0} formats ready"), FText::AsNumber(Formats->Num()));
		}
		else if (DiscoveryComplete.Contains(GroupKey))
		{
			Label.Text = LOCTEXT("ZenStatusUnavailable", "Zen: SHKs unavailable");
		}
		else
		{
			Label.Text = LOCTEXT("ZenStatusExpand", "Zen: expand to list SHKs");
		}
		return Label;
	}

	FShaderAuditRowLabel FShaderAuditZenBackend::GetFormatStatusLabel(const FNasBuildGroup& Group, const FString& FormatKey) const
	{
		if (LastLoadErrorGroupKey == Group.GetGroupKey()
			&& LastLoadErrorFormatKey == FNasBuildGroup::GetBaseFormatKey(FormatKey))
		{
			FShaderAuditRowLabel Label;
			Label.Text = FText::FromString(LastLoadError);
			Label.Color = FLinearColor(0.8f, 0.2f, 0.2f);
			return Label;
		}
		if (FNasBuildGroup::IsFormatCached(FormatKey))
		{
			return FShaderAuditBuildBackend::GetFormatStatusLabel(Group, FormatKey);
		}
		FShaderAuditRowLabel Label;
		Label.Text = GetSourceDisplayName();
		return Label;
	}

	FText FShaderAuditZenBackend::GetStatusText() const
	{
		FString CurrentStatus;
		if (ActiveLoad.IsValid())
		{
			CurrentStatus = GetLoadMessage();
		}
		else if (!PendingLoads.IsEmpty())
		{
			CurrentStatus = FString::Printf(TEXT("Zen: %d load(s) queued."), PendingLoads.Num());
		}
		else if (GetNumDiscoveriesPending() > 0)
		{
			CurrentStatus = FString::Printf(TEXT("Zen: reading build metadata... %d/%d platforms"), DiscoveryPlatformsDone, DiscoveryPlatformsTotal);
		}
		else
		{
			CurrentStatus = StatusMessage;
		}
		if (!LastLoadError.IsEmpty() && CurrentStatus != LastLoadError)
		{
			return FText::FromString(CurrentStatus.IsEmpty()
				? LastLoadError
				: FString::Printf(TEXT("%s %s"), *LastLoadError, *CurrentStatus));
		}
		return FText::FromString(CurrentStatus);
	}

	// ------------------------------------------------------------------------
	// Load
	// ------------------------------------------------------------------------

	void FShaderAuditZenBackend::Load(const FString& InGroupKey, const FString& InFormatKey)
	{
		check(IsInGameThread());
		const TSharedRef<FShaderAuditZenBackend> KeepAlive = AsZenShared();
		const FString GroupKey = InGroupKey;
		const FString FormatKey = InFormatKey;
		if (!CanLoadFormat(GroupKey, FormatKey))
		{
			return;
		}
		if (FNasBuildGroup::IsFormatCached(FormatKey))
		{
			FShaderAuditBuildBackend::Load(GroupKey, FormatKey);
			return;
		}

		FLoadRequest Request;
		Request.GroupKey = GroupKey;
		Request.FormatKey = FormatKey;
		Request.BaseFormatKey = FNasBuildGroup::GetBaseFormatKey(FormatKey);
		Request.Generation = Generation;
		Request.Epoch = LoadEpoch;
		const TMap<FString, FZenFormat>* Formats = ManifestFormats.Find(GroupKey);
		const FZenFormat* Format = Formats ? Formats->Find(FormatKey) : nullptr;
		const TSharedPtr<FNasBuildGroup>* GroupPtr = GetGroups().Find(GroupKey);
		const FString* BuildGroupBranch = BuildGroupBranchByGroup.Find(GroupKey);
		if (!Format || Format->SHKFiles.IsEmpty() || !GroupPtr || !GroupPtr->IsValid())
		{
			return;
		}

		TArray<FString> KeyParts;
		FormatKey.ParseIntoArray(KeyParts, TEXT("|"), false);
		if (!BuildGroupBranch || KeyParts.Num() != 3 || KeyParts[0].IsEmpty() || KeyParts[1].IsEmpty())
		{
			SetStatus(TEXT("Zen: cannot resolve the cache folder for this build."));
			BroadcastChanged();
			return;
		}
		Request.TargetType = KeyParts[0];
		Request.Changelist = (*GroupPtr)->CL;
		Request.CacheBranch = *BuildGroupBranch;
		Request.SHKFiles = Format->SHKFiles;
		Request.BytecodeFiles = Format->BytecodeFiles;

		const FString CacheSubDir = FPaths::Combine(FString::Printf(TEXT("%s-CL-%d"), *Request.CacheBranch, Request.Changelist), Request.TargetType, TEXT("Metadata"));
		if (CacheSubDir.IsEmpty() || !FPaths::IsRelative(CacheSubDir) || CacheSubDir.Contains(TEXT(".."))
			|| CacheSubDir.Contains(TEXT("\\")))
		{
			SetStatus(TEXT("Zen: cannot resolve the cache folder for this build."));
			BroadcastChanged();
			return;
		}
		Request.DestDir = FPaths::Combine(CacheDir, CacheSubDir);
		Request.Options.bIncludeSHK = true;
		Request.Options.bIncludeBytecode = bIncludeBytecode && !Request.BytecodeFiles.IsEmpty();
		IFileManager& FileManager = IFileManager::Get();
		auto AddEstimatedBytes = [&Request, &FileManager](const TArray<FZenFile>& Files, const TCHAR* SubDir)
		{
			for (const FZenFile& File : Files)
			{
				const FString RelativePath = FString(SubDir) + TEXT("/") + FPaths::GetCleanFilename(File.File.Name);
				const int64 ExistingSize = FileManager.FileSize(*FPaths::Combine(Request.DestDir, RelativePath));
				if (ExistingSize < 0 || static_cast<uint64>(ExistingSize) != File.File.RawSize)
				{
					Request.EstimatedBytes += File.File.RawSize;
				}
			}
		};
		AddEstimatedBytes(Request.SHKFiles, TEXT("PipelineCaches"));
		if (Request.Options.bIncludeBytecode)
		{
			AddEstimatedBytes(Request.BytecodeFiles, TEXT("ShaderLibrarySource"));
		}
		if (Request.DestDir.IsEmpty() || !IsLoadRequestCurrent(Request))
		{
			return;
		}
		if (IsFormatLoading(GroupKey, FormatKey) || HasQueuedBaseFormat(GroupKey, Request.BaseFormatKey))
		{
			return;
		}

		if (LoadBatchEpoch != LoadEpoch || (PendingLoads.IsEmpty() && !ActiveLoad.IsValid()))
		{
			LoadBatchEpoch = LoadEpoch;
			BatchTotalBytes = 0;
			BatchCompletedBytes = 0;
			BatchTotalFormats = 0;
			BatchCompletedFormats = 0;
		}
		BatchTotalBytes += Request.EstimatedBytes;
		++BatchTotalFormats;
		PendingLoads.Add(MoveTemp(Request));
		StatusMessage = FString::Printf(TEXT("Zen: queued %d load(s)."), PendingLoads.Num());
		ScheduleLoadPump();
		BroadcastChanged();
	}

	bool FShaderAuditZenBackend::IsLoadRequestCurrent(const FLoadRequest& Request) const
	{
		if (Request.Generation != Generation || Request.Epoch != LoadEpoch || Request.DestDir.IsEmpty())
		{
			return false;
		}
		const TSharedPtr<FNasBuildGroup>* GroupPtr = GetGroups().Find(Request.GroupKey);
		const TMap<FString, FZenFormat>* Formats = ManifestFormats.Find(Request.GroupKey);
		const FZenFormat* Format = Formats ? Formats->Find(Request.FormatKey) : nullptr;
		const FString* BuildGroupBranch = BuildGroupBranchByGroup.Find(Request.GroupKey);
		return GroupPtr && GroupPtr->IsValid() && (*GroupPtr)->CL == Request.Changelist
			&& Format && !Format->SHKFiles.IsEmpty() && BuildGroupBranch && *BuildGroupBranch == Request.CacheBranch;
	}

	void FShaderAuditZenBackend::ScheduleLoadPump()
	{
		if (PendingLoads.IsEmpty() || LoadPumpHandle.IsValid())
		{
			return;
		}
		const TWeakPtr<FShaderAuditZenBackend> WeakThis = AsZenShared();
		LoadPumpHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([WeakThis](float DeltaTime)
		{
			const TSharedPtr<FShaderAuditZenBackend> This = WeakThis.Pin();
			return This.IsValid() && This->TickLoadQueue(DeltaTime);
		}), 0.0f);
	}

	bool FShaderAuditZenBackend::IsLoadBlocked() const
	{
		return IsCacheOperationInProgress() || FScopedProgressTask::IsAnyActive();
	}

	bool FShaderAuditZenBackend::TickLoadQueue(float /*DeltaTime*/)
	{
		if (IsLoadBlocked())
		{
			return true;
		}
		LoadPumpHandle.Reset();
		if (IsLoadRunning() || PendingLoads.IsEmpty())
		{
			return false;
		}
		PumpLoadQueue();
		return false;
	}

	void FShaderAuditZenBackend::PumpLoadQueue()
	{
		if (IsCacheOperationInProgress() || IsLoadRunning() || PendingLoads.IsEmpty())
		{
			return;
		}
		FLoadRequest Request = MoveTemp(PendingLoads[0]);
		PendingLoads.RemoveAt(0);
		StartPreparedLoad(MoveTemp(Request));
	}

	void FShaderAuditZenBackend::StartPreparedLoad(FLoadRequest&& Request)
	{
		if (IsLoadBlocked())
		{
			PendingLoads.Insert(MoveTemp(Request), 0);
			ScheduleLoadPump();
			return;
		}
		if (!IsLoadRequestCurrent(Request))
		{
			RemoveLoadRequestAccounting(Request);
			if (Request.Epoch == LoadEpoch)
			{
				SetLoadError(Request.GroupKey, Request.FormatKey, TEXT("Zen: queued load is no longer valid."));
			}
			ScheduleLoadPump();
			BroadcastChanged();
			return;
		}
		TUniquePtr<FLoadState> NewLoad = MakeUnique<FLoadState>();
		NewLoad->Service = ZenBackendPrivate::GetZenBuildListRetriever()->GetServiceInstance();
		NewLoad->GroupKey = Request.GroupKey;
		NewLoad->FormatKey = Request.FormatKey;
		NewLoad->Epoch = Request.Epoch;
		NewLoad->StagingRoot = ZenBackendPrivate::GetStagingRoot();
		IFileManager& FileManager = IFileManager::Get();
		auto QueueFiles = [&NewLoad, &FileManager, &Request](const TArray<FZenFile>& Files, const TCHAR* SubDir)
		{
			for (const FZenFile& File : Files)
			{
				const FString RelativePath = FString(SubDir) + TEXT("/") + FPaths::GetCleanFilename(File.File.Name);
				const FString DestPath = FPaths::Combine(Request.DestDir, RelativePath);
				const int64 ExistingSize = FileManager.FileSize(*DestPath);
				const bool bExistingSizeMatches = ExistingSize >= 0 && static_cast<uint64>(ExistingSize) == File.File.RawSize;
				if (!bExistingSizeMatches)
				{
					NewLoad->Files.Add({ File, DestPath });
					NewLoad->TotalBytes += File.File.RawSize;
				}
			}
		};
		QueueFiles(Request.SHKFiles, TEXT("PipelineCaches"));
		if (Request.Options.bIncludeBytecode)
		{
			QueueFiles(Request.BytecodeFiles, TEXT("ShaderLibrarySource"));
		}
		if (Request.Epoch == LoadEpoch && LoadBatchEpoch == Request.Epoch)
		{
			BatchTotalBytes -= FMath::Min(BatchTotalBytes, Request.EstimatedBytes);
			BatchTotalBytes += NewLoad->TotalBytes;
		}
		Request.EstimatedBytes = NewLoad->TotalBytes;
		NewLoad->Files.Sort([](const FLoadFile& A, const FLoadFile& B)
		{
			if (A.DestPath != B.DestPath)
			{
				return A.DestPath < B.DestPath;
			}
			const FString ABuildId(WriteToString<24>(A.Source.BuildId).ToView());
			const FString BBuildId(WriteToString<24>(B.Source.BuildId).ToView());
			return ABuildId != BBuildId ? ABuildId < BBuildId : A.Source.File.Name < B.Source.File.Name;
		});
		ActiveLoad = MoveTemp(NewLoad);

		const TWeakPtr<FShaderAuditZenBackend> WeakThis = AsZenShared();
		LoadTickHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([WeakThis](float DeltaTime)
		{
			const TSharedPtr<FShaderAuditZenBackend> This = WeakThis.Pin();
			return This.IsValid() && This->TickLoad(DeltaTime);
		}), 0.1f);
		BroadcastChanged();
	}

	void FShaderAuditZenBackend::ClearPendingLoads()
	{
		for (const FLoadRequest& Request : PendingLoads)
		{
			RemoveLoadRequestAccounting(Request);
		}
		PendingLoads.Empty();
		if (LoadPumpHandle.IsValid())
		{
			FTSTicker::GetCoreTicker().RemoveTicker(LoadPumpHandle);
			LoadPumpHandle.Reset();
		}
	}

	void FShaderAuditZenBackend::RemoveLoadRequestAccounting(const FLoadRequest& Request)
	{
		if (Request.Epoch != LoadEpoch || LoadBatchEpoch != Request.Epoch)
		{
			return;
		}
		BatchTotalBytes -= FMath::Min(BatchTotalBytes, Request.EstimatedBytes);
		if (BatchTotalFormats > 0)
		{
			--BatchTotalFormats;
		}
	}

	void FShaderAuditZenBackend::SetLoadError(const FString& GroupKey, const FString& FormatKey, FString&& Error)
	{
		LastLoadError = MoveTemp(Error);
		LastLoadErrorGroupKey = GroupKey;
		LastLoadErrorFormatKey = FNasBuildGroup::GetBaseFormatKey(FormatKey);
		StatusMessage = LastLoadError;
	}

	bool FShaderAuditZenBackend::TickLoad(float /*DeltaTime*/)
	{
		if (!ActiveLoad.IsValid())
		{
			LoadTickHandle.Reset();
			return false;
		}
		if (AdvanceLoad() == ELoadStatus::Running)
		{
			return true;
		}

		LoadTickHandle.Reset();
		FString LoadMessage = GetLoadMessage();
		const ELoadStatus LoadStatus = ActiveLoad->Status;
		const bool bSucceeded = LoadStatus == ELoadStatus::Succeeded;
		const FString LoadGroupKey = ActiveLoad->GroupKey;
		const FString LoadFormatKey = ActiveLoad->FormatKey;
		const uint32 LoadGeneration = ActiveLoad->Epoch;
		if (ActiveLoad->Epoch == LoadEpoch && LoadBatchEpoch == ActiveLoad->Epoch)
		{
			BatchCompletedBytes += ActiveLoad->CompletedBytes;
			const uint64 RemainingBytes = ActiveLoad->TotalBytes - ActiveLoad->CompletedBytes;
			BatchTotalBytes -= FMath::Min(BatchTotalBytes, RemainingBytes);
			if (bSucceeded)
			{
				++BatchCompletedFormats;
			}
			else if (BatchTotalFormats > 0)
			{
				--BatchTotalFormats;
			}
		}
		const FString LoadError = MoveTemp(ActiveLoad->Error);
		ActiveLoad.Reset();
		// A load from before Reset must not touch the new listing.
		if (LoadGeneration == LoadEpoch)
		{
			StatusMessage = MoveTemp(LoadMessage);
			if (LoadStatus == ELoadStatus::Failed)
			{
				SetLoadError(LoadGroupKey, LoadFormatKey, FString::Printf(TEXT("Zen: download failed: %s"), *LoadError));
			}
			// An error without a row, e.g. canceled queued loads, clears on the next success.
			else if (bSucceeded && (LastLoadErrorGroupKey.IsEmpty() || (LastLoadErrorGroupKey == LoadGroupKey
				&& LastLoadErrorFormatKey == FNasBuildGroup::GetBaseFormatKey(LoadFormatKey))))
			{
				LastLoadError.Empty();
				LastLoadErrorGroupKey.Empty();
				LastLoadErrorFormatKey.Empty();
			}
			RefreshLocalCache(LoadGroupKey);
		}
		ScheduleLoadPump();
		BroadcastChanged();
		return false;
	}

	FShaderAuditZenBackend::ELoadStatus FShaderAuditZenBackend::AdvanceLoad()
	{
		check(IsInGameThread());
		if (ActiveLoad->Status != ELoadStatus::Running)
		{
			return ActiveLoad->Status;
		}
		if (IsLoadBlocked())
		{
			return ELoadStatus::Running;
		}

		// Poll before acting on a cancel: a transfer that finished before the cancel still publishes its file.
		if (ActiveLoad->Transfer.IsValid() && !ActiveLoad->Publish.IsValid())
		{
			const EShaderAuditZenTransferStatus TransferStatus = ActiveLoad->Transfer->UpdateStatus();
			if (TransferStatus == EShaderAuditZenTransferStatus::Queued || TransferStatus == EShaderAuditZenTransferStatus::Active)
			{
				return ELoadStatus::Running;
			}
			if (TransferStatus == EShaderAuditZenTransferStatus::Canceled)
			{
				FinishLoad(ActiveLoad->bCancelRequested ? ELoadStatus::Canceled : ELoadStatus::Failed,
					ActiveLoad->bCancelRequested ? FString() : FString(TEXT("The Zen transfer was canceled.")));
				return ActiveLoad->Status;
			}
			if (TransferStatus == EShaderAuditZenTransferStatus::Failed)
			{
				FinishLoad(ActiveLoad->bCancelRequested ? ELoadStatus::Canceled : ELoadStatus::Failed, FString(ActiveLoad->Transfer->GetError()));
				return ActiveLoad->Status;
			}

			const FLoadFile& File = ActiveLoad->Files[ActiveLoad->NextFileIndex];
			ActiveLoad->Publish = Async(EAsyncExecution::ThreadPool,
				[StagedPath = FString(ActiveLoad->Transfer->GetStagedFilePath()), DestPath = File.DestPath, RawSize = File.Source.File.RawSize]()
				{
					return ZenBackendPrivate::PublishStagedFile(StagedPath, DestPath, RawSize);
				});
			return ELoadStatus::Running;
		}

		if (ActiveLoad->Publish.IsValid())
		{
			if (!ActiveLoad->Publish.IsReady())
			{
				return ELoadStatus::Running;
			}
			const bool bPublished = ActiveLoad->Publish.Get();
			ActiveLoad->Publish.Reset();
			const FLoadFile& File = ActiveLoad->Files[ActiveLoad->NextFileIndex];
			if (!bPublished)
			{
				FinishLoad(ActiveLoad->bCancelRequested ? ELoadStatus::Canceled : ELoadStatus::Failed,
					FString::Printf(TEXT("Failed to publish cached file '%s'."), *File.DestPath));
				return ActiveLoad->Status;
			}

			ActiveLoad->CompletedBytes += File.Source.File.RawSize;
			++ActiveLoad->NextFileIndex;
			ActiveLoad->Transfer.Reset();
		}

		if (ActiveLoad->NextFileIndex >= ActiveLoad->Files.Num())
		{
			FinishLoad(ELoadStatus::Succeeded, FString());
			return ActiveLoad->Status;
		}
		if (ActiveLoad->bCancelRequested)
		{
			FinishLoad(ELoadStatus::Canceled, FString());
			return ActiveLoad->Status;
		}

		const FLoadFile& NextFile = ActiveLoad->Files[ActiveLoad->NextFileIndex];
		FShaderAuditZenTransferRequest TransferRequest;

		TransferRequest.BuildId = NextFile.Source.BuildId;
		TransferRequest.Namespace = NextFile.Source.Namespace;
		TransferRequest.Bucket = NextFile.Source.Bucket;
		TransferRequest.RelativeFilePath = NextFile.Source.File.Name;
		TransferRequest.ExpectedRawSize = NextFile.Source.File.RawSize;
		TransferRequest.StagingRoot = ActiveLoad->StagingRoot;

		FString StartError;
		ActiveLoad->Transfer = FShaderAuditZenTransfer::Start(*ActiveLoad->Service, TransferRequest, StartError);
		if (!ActiveLoad->Transfer.IsValid())
		{
			FinishLoad(ELoadStatus::Failed, MoveTemp(StartError));
		}
		return ActiveLoad->Status;
	}

	void FShaderAuditZenBackend::Cancel()
	{
		check(IsInGameThread());
		const bool bHadPendingLoads = !PendingLoads.IsEmpty();
		const bool bHadActiveLoad = IsLoadRunning() && !ActiveLoad->bCancelRequested;
		ClearPendingLoads();
		CancelLoad();
		if (bHadPendingLoads || bHadActiveLoad)
		{
			BroadcastChanged();
		}
	}

	void FShaderAuditZenBackend::CancelLoad()
	{
		check(IsInGameThread());
		if (!IsLoadRunning())
		{
			return;
		}
		// Staged files are never deleted, because the Zen process may still write to them after a cancel.
		ActiveLoad->bCancelRequested = true;
		if (ActiveLoad->Transfer.IsValid())
		{
			ActiveLoad->Transfer->Cancel();
		}
	}

	void FShaderAuditZenBackend::FinishLoad(ELoadStatus Status, FString&& Error)
	{
		ActiveLoad->Status = Status;
		ActiveLoad->Error = MoveTemp(Error);
	}

	double FShaderAuditZenBackend::GetActiveLoadedBytes() const
	{
		double CurrentBytes = static_cast<double>(ActiveLoad->CompletedBytes);
		if (ActiveLoad->Transfer.IsValid())
		{
			FString Label;
			FString Detail;
			float Percent = 0.f;
			if (ActiveLoad->Transfer->GetOverallProgress(Label, Detail, Percent))
			{
				const uint64 FileBytes = ActiveLoad->Files[ActiveLoad->NextFileIndex].Source.File.RawSize;
				CurrentBytes += static_cast<double>(FileBytes) * FMath::Clamp(Percent, 0.f, 100.f) / 100.0;
			}
		}
		return CurrentBytes;
	}

	TOptional<float> FShaderAuditZenBackend::GetActiveLoadProgress() const
	{
		if (!IsLoadRunning() || ActiveLoad->Epoch != LoadEpoch || ActiveLoad->TotalBytes == 0)
		{
			return TOptional<float>();
		}
		return static_cast<float>(GetActiveLoadedBytes() / static_cast<double>(ActiveLoad->TotalBytes));
	}

	TOptional<float> FShaderAuditZenBackend::GetProgress() const
	{
		if (!IsLoadRunning() && PendingLoads.IsEmpty())
		{
			if (GetNumDiscoveriesPending() > 0 && DiscoveryPlatformsTotal > 0)
			{
				return static_cast<float>(DiscoveryPlatformsDone) / static_cast<float>(DiscoveryPlatformsTotal);
			}
			return TOptional<float>();
		}
		if (BatchTotalBytes == 0 || LoadBatchEpoch != LoadEpoch)
		{
			return TOptional<float>();
		}

		double CurrentBytes = static_cast<double>(BatchCompletedBytes);
		if (IsLoadRunning() && ActiveLoad->Epoch == LoadEpoch && LoadBatchEpoch == ActiveLoad->Epoch)
		{
			CurrentBytes += GetActiveLoadedBytes();
		}
		return FMath::Clamp(static_cast<float>(CurrentBytes / static_cast<double>(BatchTotalBytes)), 0.f, 1.f);
	}

	FString FShaderAuditZenBackend::GetLoadMessage() const
	{
		if (!ActiveLoad.IsValid())
		{
			return FString();
		}

		switch (ActiveLoad->Status)
		{
		case ELoadStatus::Running:
			if (ActiveLoad->bCancelRequested)
			{
				return TEXT("Zen: canceling download...");
			}
			if (ActiveLoad->Files.IsValidIndex(ActiveLoad->NextFileIndex))
			{
				return FString::Printf(TEXT("Zen: downloading %s (%d/%d files, format %d/%d, %d queued)"),
					*FPaths::GetCleanFilename(ActiveLoad->Files[ActiveLoad->NextFileIndex].Source.File.Name),
					ActiveLoad->NextFileIndex + 1, ActiveLoad->Files.Num(),
					FMath::Min(BatchCompletedFormats + 1, BatchTotalFormats), BatchTotalFormats, PendingLoads.Num());
			}
			return FString::Printf(TEXT("Zen: downloading (format %d/%d, %d queued)"),
				FMath::Min(BatchCompletedFormats + 1, BatchTotalFormats), BatchTotalFormats, PendingLoads.Num());
		case ELoadStatus::Succeeded:
			return TEXT("Zen: download complete.");
		case ELoadStatus::Canceled:
			return TEXT("Zen: download canceled.");
		case ELoadStatus::Failed:
			return FString::Printf(TEXT("Zen: download failed: %s"), *ActiveLoad->Error);
		default:
			return FString();
		}
	}

	// ------------------------------------------------------------------------
	// Headless download
	// ------------------------------------------------------------------------

	namespace ZenBackendPrivate
	{
		struct FZenDownloadBuild
		{
			FString Namespace;
			FString Bucket;
			FCbObjectId BuildId;
			FString Target;
		};

		struct FZenDownloadFile
		{
			UE::Zen::Build::FBuildServiceInstance::FBuildFile File;
			FString DestPath;
		};

		/** One DownloadZenBuild run. Game thread only, except bCanceled, which the worker parsing a manifest reads. */
		struct FZenDownloadState
		{
			TUniqueFunction<void(bool bSucceeded, TArray<TArray<FString>>&& SHKPathsPerFormat, FString&& Error)> OnDone;
			TSharedPtr<UE::Zen::Build::FBuildServiceInstance> Service;
			FString BuildGroup;
			FString RawBranch;
			FString TargetType;
			FString DestDir;
			int32 Changelist = 0;
			/** Only manifest files ending with one of these are downloaded. */
			TArray<FString> Extensions;
			/** Namespace and bucket of the build lists to query: the staged builds, then the packaged builds if no staged build matches or lists SHKs. */
			TArray<TPair<FString, FString>> Buckets;
			int32 NextBucket = 0;
			bool bPackagedListed = false;
			/** Builds of TargetType, tried in order until one lists SHKs. */
			TArray<FZenDownloadBuild> Candidates;
			int32 NextCandidate = 0;
			/** Every cook platform listed for BuildGroup, reported when none matches TargetType. */
			TSet<FString> CookPlatforms;
			FZenDownloadBuild Build;
			/** SHKs first, then bytecode and asset info, of the listed extensions only. Files already cached are left out. */
			TArray<FZenDownloadFile> Files;
			int32 NextFile = 0;
			TUniquePtr<FShaderAuditZenTransfer> Transfer;
			TArray<TArray<FString>> SHKPathsPerFormat;
			FString Error;
			/** A list request not answered by then fails the run; 0 while none runs. */
			double StepDeadlineSeconds = 0.0;
			std::atomic<bool> bCanceled{ false };
			bool bDownloading = false;
			/** Set once the result is known. Later callbacks are dropped, and the ticker reports the result. */
			bool bFinished = false;
			bool bSucceeded = false;
		};

		constexpr double ZenDownloadStepTimeoutSeconds = 60.0;

		void FailZenDownload(FZenDownloadState& State, FString&& Error)
		{
			if (State.bFinished)
			{
				return;
			}
			State.bFinished = true;
			State.Error = MoveTemp(Error);
			State.SHKPathsPerFormat.Reset();
			State.bCanceled.store(true, std::memory_order_relaxed);
			if (State.Transfer.IsValid())
			{
				// A canceled transfer keeps its staging folder, because zen.exe may still write to it. Releasing the transfer here
				// keeps its destructor off the worker thread that may drop the last reference to the state.
				State.Transfer->Cancel();
				State.Transfer.Reset();
			}
		}

		void StartZenDownloads(FZenDownloadState& State, const FZenDownloadBuild& Build, TMap<FString, FZenManifestFormat>&& Formats)
		{
			using FBuildFile = UE::Zen::Build::FBuildServiceInstance::FBuildFile;

			State.Build = Build;
			Formats.KeySort(TLess<FString>());
			IFileManager& FileManager = IFileManager::Get();
			int32 NumCached = 0;
			auto GetDestPath = [&State](const FBuildFile& File, const TCHAR* SubDir)
			{
				return FPaths::Combine(State.DestDir, SubDir, FPaths::GetCleanFilename(File.Name));
			};
			auto QueueFiles = [&State, &FileManager, &NumCached, &GetDestPath](const TArray<FBuildFile>& Files, const TCHAR* SubDir)
			{
				for (const FBuildFile& File : Files)
				{
					if (!State.Extensions.ContainsByPredicate([&File](const FString& Extension) { return File.Name.EndsWith(Extension, ESearchCase::CaseSensitive); }))
					{
						continue;
					}
					FString DestPath = GetDestPath(File, SubDir);
					const int64 ExistingSize = FileManager.FileSize(*DestPath);
					if (ExistingSize >= 0 && static_cast<uint64>(ExistingSize) == File.RawSize)
					{
						++NumCached;
					}
					else
					{
						State.Files.Add({ File, MoveTemp(DestPath) });
					}
				}
			};
			for (const TPair<FString, FZenManifestFormat>& Pair : Formats)
			{
				TArray<FString>& SHKPaths = State.SHKPathsPerFormat.AddDefaulted_GetRef();
				for (const FBuildFile& File : Pair.Value.SHKFiles)
				{
					SHKPaths.Add(GetDestPath(File, TEXT("PipelineCaches")));
				}
				QueueFiles(Pair.Value.SHKFiles, TEXT("PipelineCaches"));
			}
			for (const TPair<FString, FZenManifestFormat>& Pair : Formats)
			{
				QueueFiles(Pair.Value.BytecodeFiles, TEXT("ShaderLibrarySource"));
			}
			UE_LOGF(LogShaderAudit, Display, "Zen: build %ls in %ls lists %d format(s) of %ls: %d file(s) to download, %d already cached.",
				*WriteToString<24>(Build.BuildId), *Build.Bucket, Formats.Num(), *Build.Target, State.Files.Num(), NumCached);
			State.bDownloading = true;
		}

		/** Polls the active transfer and publishes its file, or starts the next transfer. */
		void AdvanceZenDownload(FZenDownloadState& State)
		{
			if (State.Transfer.IsValid())
			{
				const EShaderAuditZenTransferStatus Status = State.Transfer->UpdateStatus();
				if (Status == EShaderAuditZenTransferStatus::Queued || Status == EShaderAuditZenTransferStatus::Active)
				{
					return;
				}
				const FZenDownloadFile& File = State.Files[State.NextFile];
				if (Status != EShaderAuditZenTransferStatus::Succeeded)
				{
					const FString& TransferError = State.Transfer->GetError();
					FailZenDownload(State, FString::Printf(TEXT("Zen: downloading %s failed: %s"), *File.File.Name,
						TransferError.IsEmpty() ? TEXT("the transfer was canceled.") : *TransferError));
					return;
				}
				if (!PublishStagedFile(State.Transfer->GetStagedFilePath(), File.DestPath, File.File.RawSize))
				{
					FailZenDownload(State, FString::Printf(TEXT("Zen: failed to publish cached file '%s'."), *File.DestPath));
					return;
				}
				State.Transfer.Reset();
				++State.NextFile;
			}
			if (State.NextFile >= State.Files.Num())
			{
				State.bFinished = true;
				State.bSucceeded = true;
				return;
			}

			const FZenDownloadFile& File = State.Files[State.NextFile];
			UE_LOGF(LogShaderAudit, Display, "Zen: downloading %ls (%llu bytes, file %d/%d)",
				*FPaths::GetCleanFilename(File.File.Name), File.File.RawSize, State.NextFile + 1, State.Files.Num());
			FShaderAuditZenTransferRequest Request;
			Request.BuildId = State.Build.BuildId;
			Request.Namespace = State.Build.Namespace;
			Request.Bucket = State.Build.Bucket;
			Request.RelativeFilePath = File.File.Name;
			Request.ExpectedRawSize = File.File.RawSize;
			Request.StagingRoot = GetStagingRoot();
			FString StartError;
			State.Transfer = FShaderAuditZenTransfer::Start(*State.Service, Request, StartError);
			if (!State.Transfer.IsValid())
			{
				FailZenDownload(State, FString::Printf(TEXT("Zen: cannot download %s: %s"), *File.File.Name, *StartError));
			}
		}

		void ListNextZenBuilds(const TSharedRef<FZenDownloadState>& State);

		/** Replaces the staged buckets with the packaged-build buckets of the same project, stream and platform, and lists those. */
		void ListPackagedZenBuilds(const TSharedRef<FZenDownloadState>& State)
		{
			State->bPackagedListed = true;
			const TArray<TPair<FString, FString>> StagedBuckets = MoveTemp(State->Buckets);
			State->Buckets.Reset();
			State->NextBucket = 0;
			for (const TPair<FString, FString>& Bucket : StagedBuckets)
			{
				UE::Zen::Build::FBuildListRetriever::FBucketInfo BucketInfo;
				if (UE::Zen::Build::FBuildListRetriever::GetBucketInfo(Bucket.Value, BucketInfo))
				{
					State->Buckets.AddUnique(TPair<FString, FString>(Bucket.Key,
						FString::Printf(TEXT("%s.packaged-build.%s.%s"), *BucketInfo.Project, *BucketInfo.Stream, *BucketInfo.Platform)));
				}
			}
			ListNextZenBuilds(State);
		}

		/** Lists the manifest of the next candidate, lists the packaged builds once the staged ones are exhausted, or fails. */
		void ListNextZenBuildContents(const TSharedRef<FZenDownloadState>& State)
		{
			using FBuildServiceInstance = UE::Zen::Build::FBuildServiceInstance;

			if (State->NextCandidate < State->Candidates.Num())
			{
				const FZenDownloadBuild Candidate = State->Candidates[State->NextCandidate++];
				State->StepDeadlineSeconds = FPlatformTime::Seconds() + ZenDownloadStepTimeoutSeconds;
				State->Service->ListBuildContents(Candidate.Namespace, Candidate.Bucket, WriteToString<24>(Candidate.BuildId),
					[State, Candidate](TIoStatusOr<FBuildServiceInstance::FListBuildContentsResult>&& Contents)
					{
						TMap<FString, FZenManifestFormat> Formats;
						if (Contents.IsOk())
						{
							BuildZenManifestFormats(Contents.ValueOrDie(), Candidate.Target, State->bCanceled, Formats);
						}
						Async(EAsyncExecution::TaskGraphMainThread, [State, Candidate, Formats = MoveTemp(Formats)]() mutable
						{
							if (State->bFinished)
							{
								return;
							}
							State->StepDeadlineSeconds = 0.0;
							if (Formats.IsEmpty())
							{
								ListNextZenBuildContents(State);
								return;
							}
							StartZenDownloads(*State, Candidate, MoveTemp(Formats));
						});
					});
				return;
			}
			if (!State->bPackagedListed)
			{
				ListPackagedZenBuilds(State);
				return;
			}
			FailZenDownload(*State, FString::Printf(TEXT("Zen: no %s build of %s lists SHKs."), *State->TargetType, *State->BuildGroup));
		}

		/** Lists the builds of the CL in the next bucket, then the manifests of the builds that match. */
		void ListNextZenBuilds(const TSharedRef<FZenDownloadState>& State)
		{
			using FBuildServiceInstance = UE::Zen::Build::FBuildServiceInstance;

			if (State->NextBucket >= State->Buckets.Num())
			{
				if (State->Candidates.IsEmpty() && !State->bPackagedListed)
				{
					ListPackagedZenBuilds(State);
					return;
				}
				if (State->Candidates.IsEmpty())
				{
					TArray<FString> CookPlatforms = State->CookPlatforms.Array();
					CookPlatforms.Sort();
					FailZenDownload(*State, FString::Printf(TEXT("Zen: no %s build of %s. Cook platforms of that build group: %s. Other build groups of CL %d, e.g. preflights, are not searched."),
						*State->TargetType, *State->BuildGroup, CookPlatforms.IsEmpty() ? TEXT("none") : *FString::Join(CookPlatforms, TEXT(", ")), State->Changelist));
					return;
				}
				ListNextZenBuildContents(State);
				return;
			}
			const TPair<FString, FString> Bucket = State->Buckets[State->NextBucket++];
			State->StepDeadlineSeconds = FPlatformTime::Seconds() + ZenDownloadStepTimeoutSeconds;
			State->Service->ListBuilds(Bucket.Key, Bucket.Value, MakeCommitQuery(State->Changelist),
				[State, Bucket](TIoStatusOr<FBuildServiceInstance::FListBuildsResult>&& Result)
				{
					const FString ListError = Result.IsOk() ? FString() : Result.Status().ToString();
					TArray<FBuildServiceInstance::FBuildRecord> Records = Result.IsOk() ? Result.ConsumeValueOrDie().BuildRecords : TArray<FBuildServiceInstance::FBuildRecord>();
					Async(EAsyncExecution::TaskGraphMainThread, [State, Bucket, ListError, Records = MoveTemp(Records)]()
					{
						if (State->bFinished)
						{
							return;
						}
						State->StepDeadlineSeconds = 0.0;
						UE_CLOGF(!ListError.IsEmpty(), LogShaderAudit, Warning, "Zen: listing the builds in %ls failed: %ls", *Bucket.Value, *ListError);
						for (const FBuildServiceInstance::FBuildRecord& Record : Records)
						{
							// Exact match, so preflight builds of the same CL, e.g. ++Project+Branch-CL-12345-PF-1, are left out.
							if (!GetBuildGroup(Record).Equals(State->BuildGroup, ESearchCase::CaseSensitive))
							{
								continue;
							}
							const FString CookPlatform = Record.GetCookPlatform();
							if (!CookPlatform.IsEmpty())
							{
								State->CookPlatforms.Add(CookPlatform);
							}
							FString Target;
							if (TryGetArtifactTarget(Bucket.Key, Record, State->Changelist, State->RawBranch, State->RawBranch, Target)
								&& GetTargetType(Target).Equals(State->TargetType, ESearchCase::IgnoreCase))
							{
								State->Candidates.Add({ Bucket.Key, Record.BucketId, Record.BuildId, MoveTemp(Target) });
							}
						}
						ListNextZenBuilds(State);
					});
				});
		}

		void OnZenDownloadCatalogReady(const TSharedRef<FZenDownloadState>& State, bool bConnected)
		{
			if (State->bFinished)
			{
				return;
			}
			if (!bConnected)
			{
				FailZenDownload(*State, TEXT("Zen: connection or catalog refresh failed."));
				return;
			}
			const FString Project = GetCurrentProjectName();
			const FString Branch = NormalizeZenBranchName(State->RawBranch);
			for (const TPair<FString, FString>& NamespaceAndBucket : State->Service->GetNamespacesAndBuckets())
			{
				UE::Zen::Build::FBuildListRetriever::FBucketInfo BucketInfo;
				if (UE::Zen::Build::FBuildListRetriever::GetBucketInfo(NamespaceAndBucket.Value, BucketInfo)
					&& BucketInfo.BuildType == TEXT("staged-build")
					&& BucketInfo.Project.Equals(Project, ESearchCase::IgnoreCase)
					&& NormalizeZenBranchName(BucketInfo.Stream) == Branch)
				{
					State->Buckets.Add(NamespaceAndBucket);
				}
			}
			if (State->Buckets.IsEmpty())
			{
				FailZenDownload(*State, FString::Printf(TEXT("Zen: the catalog has no staged builds of %s in %s."), *Project, *State->RawBranch));
				return;
			}
			ListNextZenBuilds(State);
		}

		bool TickZenDownload(const TSharedRef<FZenDownloadState>& State)
		{
			if (!State->bFinished && State->StepDeadlineSeconds > 0.0 && FPlatformTime::Seconds() > State->StepDeadlineSeconds)
			{
				FailZenDownload(*State, TEXT("Zen: a build list request timed out."));
			}
			if (!State->bFinished && State->bDownloading)
			{
				AdvanceZenDownload(*State);
			}
			if (!State->bFinished)
			{
				return true;
			}
			TUniqueFunction<void(bool, TArray<TArray<FString>>&&, FString&&)> OnDone = MoveTemp(State->OnDone);
			OnDone(State->bSucceeded, MoveTemp(State->SHKPathsPerFormat), MoveTemp(State->Error));
			return false;
		}
	}

	void DownloadZenBuild(
		const FString& BuildGroup,
		const FString& TargetType,
		TConstArrayView<FStringView> Extensions,
		TUniqueFunction<void(bool bSucceeded, TArray<TArray<FString>>&& SHKPathsPerFormat, FString&& Error)>&& OnDone)
	{
		check(IsInGameThread());
		const TSharedRef<ZenBackendPrivate::FZenDownloadState> State = MakeShared<ZenBackendPrivate::FZenDownloadState>();
		State->OnDone = MoveTemp(OnDone);
		State->Service = ZenBackendPrivate::GetZenBuildListRetriever()->GetServiceInstance();
		State->BuildGroup = BuildGroup;
		State->TargetType = TargetType;
		State->Extensions = TArray<FString>(Extensions);
		const bool bValidBuildGroup = ZenBackendPrivate::ParseBuildGroup(BuildGroup, State->RawBranch, State->Changelist)
			&& BuildGroup.Equals(FString::Printf(TEXT("%s-CL-%d"), *State->RawBranch, State->Changelist), ESearchCase::CaseSensitive);
		const FString CacheSubDir = FPaths::Combine(FString::Printf(TEXT("%s-CL-%d"), *State->RawBranch, State->Changelist), TargetType, TEXT("Metadata"));
		if (!bValidBuildGroup)
		{
			ZenBackendPrivate::FailZenDownload(*State, FString::Printf(TEXT("Zen: '%s' is not a build group such as ++Project+Branch-CL-12345."), *BuildGroup));
		}
		else if (TargetType.IsEmpty() || CacheSubDir.IsEmpty() || !FPaths::IsRelative(CacheSubDir) || CacheSubDir.Contains(TEXT(".."))
			|| CacheSubDir.Contains(TEXT("\\")))
		{
			ZenBackendPrivate::FailZenDownload(*State, TEXT("Zen: cannot resolve the cache folder for this build."));
		}
		else
		{
			State->DestDir = FPaths::Combine(FNasSHKScanner::GetDefaultCacheDir(), CacheSubDir);
			UE_LOGF(LogShaderAudit, Display, "Zen: caching %ls %ls in %ls", *BuildGroup, *TargetType, *FPaths::ConvertRelativePathToFull(State->DestDir));
			ZenBackendPrivate::RequestZenCatalog([State](bool bConnected)
			{
				ZenBackendPrivate::OnZenDownloadCatalogReady(State, bConnected);
			}, 0.0);
		}
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([State](float /*DeltaTime*/)
		{
			return ZenBackendPrivate::TickZenDownload(State);
		}), 0.1f);
	}
}

#undef LOCTEXT_NAMESPACE
