// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Lore/SubmitToolLore.h"

#include "LoreCoreAPI.h"
#include "CommandLine/CmdLineParameters.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Logging/SubmitToolLog.h"
#include "Lore/LoreChangelistService.h"
#include "Lore/LoreOfficialBranch.h"
#include "Lore/LoreRuntime.h"
#include "Lore/LoreUserDirectory.h"
#include "Lore/LoreWebApi.h"
#include "Lore/LoreWorkspace.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Misc/ScopeLock.h"

FSubmitToolLore::FSubmitToolLore(const FString& InRootDir)
	: FSubmitToolLore(InRootDir, FLoreWorkspace::ReadStartupParameters([]
	{
		FString IniFile;
		FCmdLineParameters::Get().GetValue(FSubmitToolCmdLine::IniFile, IniFile);
		return IniFile;
	}()))
{
}

FSubmitToolLore::FSubmitToolLore(const FString& InRootDir, const FLoreParameters& InStartupParameters)
	: RootDir(InRootDir)
	, StartupParameters(InStartupParameters)
{
	UE_LOGF(LogSubmitToolDebug, Log, "Source control provider: %ls (workspace %ls)", *ProviderName, *RootDir);
}

FLoreGlobalArgs FSubmitToolLore::MakeGlobalArgs(const FString& InRootDir)
{
	FLoreGlobalArgs Globals;
	// Relative paths (StatusPaths) resolve against the workspace, not the process's working directory.
	Globals.SetRepositoryPath(InRootDir).SetWorkingDirectory(InRootDir);
	return Globals;
}

namespace SubmitToolLorePrivate
{
	FCriticalSection BranchMutex;
	// Keyed by the normalized workspace root: the changelist service publishes, the source control
	// service of the same root reads.
	TMap<FString, FSubmitToolLore::FPendingBase> PendingBaseByRoot;
	TMap<FString, TWeakPtr<FLoreUserDirectory>> UserDirectoryByRoot;

	// The revision a p4 workspace has synced, the one revision specifier DownloadFiles reads.
	constexpr const TCHAR* HaveSpecifier = TEXT("#have");

	FString MakeRootKey(const FString& InRootDir)
	{
		FString Key = FPaths::ConvertRelativePathToFull(InRootDir);
		FPaths::NormalizeDirectoryName(Key);
		return Key;
	}
}

void FSubmitToolLore::InitializeParameters(const FSubmitToolParameters& InParameters)
{
	// No LoreCore call here: this runs in the model's constructor, and a status there blocks startup for
	// as long as the remote takes to answer. The branch comes from the changelist service's first status.
	const FLoreParameters& Lore = InParameters.LoreParameters;
	UserDirectory = MakeShared<FLoreUserDirectory>(Lore, MakeShared<FLoreWebApiHttpTransport>(), FLoreWebApiAccessQuery::MakeResolver(RootDir, Lore.RequestTimeoutSeconds), FLoreUserDirectory::GetDefaultCacheFile(Lore.RepositoryId));

	using namespace SubmitToolLorePrivate;
	FScopeLock Lock(&BranchMutex);
	UserDirectoryByRoot.Add(MakeRootKey(RootDir), UserDirectory);
}

TSharedPtr<FLoreUserDirectory> FSubmitToolLore::FindUserDirectory(const FString& InRootDir)
{
	using namespace SubmitToolLorePrivate;
	FScopeLock Lock(&BranchMutex);
	const TWeakPtr<FLoreUserDirectory>* Found = UserDirectoryByRoot.Find(MakeRootKey(InRootDir));
	return Found != nullptr ? Found->Pin() : nullptr;
}

void FSubmitToolLore::PublishPendingBase(const FString& InRootDir, const FPendingBase& InBase)
{
	using namespace SubmitToolLorePrivate;
	FScopeLock Lock(&BranchMutex);
	FPendingBase& Base = PendingBaseByRoot.FindOrAdd(MakeRootKey(InRootDir));
	if (Base.Branch != InBase.Branch)
	{
		UE_LOGF(LogSubmitToolDebug, Log, "Lore: workspace %ls is on branch '%ls'", *InRootDir, *InBase.Branch);
	}
	Base = InBase;
}

UE::Tasks::TTask<FString> FSubmitToolLore::GetStartupStreamKey()
{
	return UE::Tasks::Launch(UE_SOURCE_LOCATION, [RootDir = RootDir, Parameters = StartupParameters]
	{
		// Startup may stop waiting, so shutdown must not pull the SDK from under this.
		if (!FLoreRuntime::TryBeginOperation())
		{
			return FString();
		}
		ON_SCOPE_EXIT { FLoreRuntime::EndOperation(); };
		const FLoreOfficialBranch Official = FLoreOfficialBranchResolver::Query(RootDir, Parameters, nullptr);
		return (Official.Error.IsEmpty() && Official.Source != ELoreOfficialBranchSource::None) ? Official.Stream : FString();
	});
}

const FString FSubmitToolLore::GetCurrentStreamName()
{
	using namespace SubmitToolLorePrivate;
	FScopeLock Lock(&BranchMutex);
	const FPendingBase* Base = PendingBaseByRoot.Find(MakeRootKey(RootDir));
	return Base != nullptr ? Base->Branch : FString();
}

void FSubmitToolLore::GetUsers(const FOnUsersGet::FDelegate& Callback)
{
	if (!UserDirectory.IsValid())
	{
		Callback.ExecuteIfBound(NoUsers);
		return;
	}
	UserDirectory->GetUsers([Callback](const TArray<TSharedPtr<FUserData>>& InUsers)
	{
		TArray<TSharedPtr<FUserData>> Users = InUsers;
		Callback.ExecuteIfBound(Users);
	});
}

void FSubmitToolLore::GetGroups(const FOnGroupsGet::FDelegate& Callback)
{
	Callback.ExecuteIfBound(Groups);
}

void FSubmitToolLore::GetUsersAndGroups(const FOnUsersAndGroupsGet::FDelegate& Callback)
{
	// Answered at once with the users known so far, without reading the roster: the Tag validator waits on
	// this, and the Lore layers check user tag values by RegexValidation.
	TArray<TSharedPtr<FUserData>> Users = UserDirectory.IsValid() ? UserDirectory->GetKnownUsers() : NoUsers;
	Callback.ExecuteIfBound(Users, Groups);
}

const TArray<TSharedPtr<FUserData>>& FSubmitToolLore::GetRecentUsers() const
{
	return UserDirectory.IsValid() ? UserDirectory->GetRecentUsers() : NoUsers;
}

void FSubmitToolLore::AddRecentUser(TSharedPtr<FUserData>& User)
{
	if (UserDirectory.IsValid())
	{
		UserDirectory->AddRecentUser(User);
	}
}

TSharedPtr<FUserData> FSubmitToolLore::GetUserDataFromCache(const FString& Username) const
{
	return UserDirectory.IsValid() ? UserDirectory->FindKnownUser(Username) : nullptr;
}

void FSubmitToolLore::FindUserByLogin(const FString& InLogin, TFunction<void(TSharedPtr<FUserData>)> InOnComplete)
{
	if (!UserDirectory.IsValid())
	{
		InOnComplete(nullptr);
		return;
	}
	UserDirectory->FindUserByLogin(InLogin, MoveTemp(InOnComplete));
}

bool FSubmitToolLore::ResolveDownload(const FString& InPath, const FLoreParameters& InParameters, FDownload& OutDownload, FString& OutReason)
{
	if (InPath.Contains(TEXT("#")) || InPath.Contains(TEXT("@")))
	{
		OutReason = TEXT("revision specifiers are not supported; only the latest revision of a branch is read");
		return false;
	}
	if (InPath.Contains(TEXT("...")) || InPath.Contains(TEXT("*")))
	{
		OutReason = TEXT("not a single file");
		return false;
	}

	if (!InPath.StartsWith(TEXT("//")))
	{
		OutReason = TEXT("not the depot path of a single file");
		return false;
	}
	FString Branch;
	FString RepositoryPath;
	if (!FLoreOfficialBranchResolver::MapDepotPathToBranch(InPath, InParameters.OfficialBranchDepotRoots, Branch, RepositoryPath))
	{
		OutReason = TEXT("no [SubmitTool.Lore] OfficialBranchDepotRoots entry maps it to a branch");
		return false;
	}
	OutDownload.DepotPath = InPath;
	OutDownload.Branch = InParameters.StartupConfigBranchOverride.IsEmpty() ? MoveTemp(Branch) : InParameters.StartupConfigBranchOverride;
	OutDownload.RepositoryPath = MoveTemp(RepositoryPath);
	return true;
}

bool FSubmitToolLore::ResolveLocalDownload(const FString& InPath, const FString& InRootDir, const FPendingBase& InBase, FDownload& OutDownload, FString& OutReason)
{
	if (!FPaths::IsUnderDirectory(InPath, InRootDir))
	{
		OutReason = TEXT("not under the workspace");
		return false;
	}
	if (InBase.Revision.IsEmpty())
	{
		OutReason = TEXT("the revision the pending changes sit on is not known");
		return false;
	}
	if (InPath.Contains(TEXT("*")) || InPath.Contains(TEXT("...")))
	{
		OutReason = TEXT("wildcards are not read");
		return false;
	}

	using namespace SubmitToolLorePrivate;
	FString RepositoryPath = FPaths::ConvertRelativePathToFull(InPath);
	RepositoryPath.RightChopInline(MakeRootKey(InRootDir).Len() + 1);
	OutDownload.DepotPath = FLoreChangelistService::MakeDepotPath(InBase.DepotPathPrefix, RepositoryPath, InPath);
	OutDownload.Branch = InBase.Branch;
	OutDownload.RepositoryPath = MoveTemp(RepositoryPath);
	OutDownload.Revision = InBase.Revision;
	return true;
}

bool FSubmitToolLore::ResolveHaveDownload(const FString& InPath, const FString& InRootDir, const FPendingBase& InBase, FDownload& OutDownload, FString& OutReason)
{
	using namespace SubmitToolLorePrivate;
	const FString Path = InPath.LeftChop(FCString::Strlen(HaveSpecifier));
	if (!Path.StartsWith(TEXT("//")))
	{
		if (FPaths::IsRelative(Path))
		{
			OutReason = TEXT("not the depot path or local path of a file");
			return false;
		}
		return ResolveLocalDownload(Path, InRootDir, InBase, OutDownload, OutReason);
	}

	// The files of the change carry depot paths built from this prefix (MakeDepotPath of an empty path is the prefix
	// with one trailing slash); any other depot path is not in the workspace.
	const FString DepotRoot = FLoreChangelistService::MakeDepotPath(InBase.DepotPathPrefix, FString(), FString());
	if (DepotRoot.IsEmpty() || !Path.StartsWith(DepotRoot))
	{
		OutReason = TEXT("not the depot path of a file in this workspace");
		return false;
	}
	return ResolveLocalDownload(FPaths::Combine(InRootDir, Path.RightChop(DepotRoot.Len())), InRootDir, InBase, OutDownload, OutReason);
}

UE::Tasks::TTask<bool> FSubmitToolLore::DownloadFiles(TArray<FString>&& FilePaths, TSharedPtr<TMap<FString, FSharedBuffer>> OutFileBuffers, bool bSilentErrors)
{
	// bSilentErrors is not used: there is no p4 error output to silence, and a warning is the only trace
	// of a file that was not read.
	TArray<FDownload> Downloads;
	FPendingBase PendingBase;
	{
		using namespace SubmitToolLorePrivate;
		FScopeLock Lock(&BranchMutex);
		if (const FPendingBase* Found = PendingBaseByRoot.Find(MakeRootKey(RootDir)))
		{
			PendingBase = *Found;
		}
	}
	for (const FString& DepotPath : FilePaths)
	{
		FDownload Download;
		FString Reason;
		bool bResolved = false;
		if (DepotPath.EndsWith(SubmitToolLorePrivate::HaveSpecifier))
		{
			// The version the workspace has, which in Lore is the pending base too.
			bResolved = ResolveHaveDownload(DepotPath, RootDir, PendingBase, Download, Reason);
		}
		else if (!DepotPath.StartsWith(TEXT("//")) && !FPaths::IsRelative(DepotPath))
		{
			// The local path of an edited file, as p4 print takes it; the result is looked up by depot path.
			bResolved = ResolveLocalDownload(DepotPath, RootDir, PendingBase, Download, Reason);
		}
		else
		{
			bResolved = ResolveDownload(DepotPath, StartupParameters, Download, Reason);
		}
		if (bResolved)
		{
			Downloads.Add(MoveTemp(Download));
		}
		else
		{
			UE_LOGF(LogSubmitToolDebug, Warning, "Lore: not downloading %ls: %ls.", *DepotPath, *Reason);
		}
	}
	if (Downloads.IsEmpty())
	{
		return UE::Tasks::MakeCompletedTask<bool>(false);
	}

	const bool bAllResolved = Downloads.Num() == FilePaths.Num();
	return UE::Tasks::Launch(UE_SOURCE_LOCATION, [RootDir = RootDir, Downloads = MoveTemp(Downloads), OutFileBuffers, bAllResolved]
	{
		TMap<FString, FSharedBuffer> Buffers;
		const bool bAllRead = FetchFiles(RootDir, Downloads, Buffers);
		// Published only here, so a caller that stopped waiting never sees a partial map.
		if (OutFileBuffers != nullptr)
		{
			*OutFileBuffers = MoveTemp(Buffers);
		}
		return bAllResolved && bAllRead;
	});
}

bool FSubmitToolLore::FetchFiles(const FString& InRootDir, const TArray<FDownload>& InDownloads, TMap<FString, FSharedBuffer>& OutFileBuffers)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FSubmitToolLore::FetchFiles);
	// A caller may stop waiting, so shutdown must not pull the SDK from under this.
	if (!FLoreRuntime::TryBeginOperation())
	{
		for (const FDownload& Download : InDownloads)
		{
			UE_LOGF(LogSubmitToolDebug, Warning, "Lore: could not download %ls: the Lore SDK is not initialised.", *Download.DepotPath);
		}
		return false;
	}
	ON_SCOPE_EXIT { FLoreRuntime::EndOperation(); };

	const double StartSeconds = FPlatformTime::Seconds();
	const FLoreGlobalArgs Globals = MakeGlobalArgs(InRootDir);
	TMap<FString, FString> RevisionByBranch;
	TMap<FString, FString> ErrorByBranch;
	for (const FDownload& Download : InDownloads)
	{
		// A download with its own revision needs no lookup of the branch's latest.
		const bool bReadsLatest = Download.Revision.IsEmpty();
		if (bReadsLatest && !RevisionByBranch.Contains(Download.Branch) && !ErrorByBranch.Contains(Download.Branch))
		{
			FString Revision;
			FString Error;
			if (ReadRemoteLatest(Globals, Download.Branch, Revision, Error))
			{
				RevisionByBranch.Add(Download.Branch, MoveTemp(Revision));
			}
			else
			{
				ErrorByBranch.Add(Download.Branch, MoveTemp(Error));
			}
		}
		if (const FString* BranchError = bReadsLatest ? ErrorByBranch.Find(Download.Branch) : nullptr)
		{
			UE_LOGF(LogSubmitToolDebug, Warning, "Lore: could not download %ls from branch '%ls': %ls.", *Download.DepotPath, *Download.Branch, **BranchError);
			continue;
		}

		const FString Revision = bReadsLatest ? RevisionByBranch.FindChecked(Download.Branch) : Download.Revision;
		FSharedBuffer Buffer;
		FString Error;
		if (!ReadFileAtRevision(Globals, Download.RepositoryPath, Revision, Buffer, Error))
		{
			// Usually the file is not on that branch, which callers treat as absent, like p4 print.
			UE_LOGF(LogSubmitToolDebug, Log, "Lore: could not download %ls (%ls on branch '%ls' at revision %ls): %ls.", *Download.DepotPath, *Download.RepositoryPath, *Download.Branch, *Revision, *Error);
			continue;
		}
		UE_LOGF(LogSubmitToolDebug, Log, "Lore: downloaded %ls (%ls on branch '%ls' at revision %ls, %llu bytes).", *Download.DepotPath, *Download.RepositoryPath, *Download.Branch, *Revision, Buffer.GetSize());
		OutFileBuffers.Add(Download.DepotPath, MoveTemp(Buffer));
	}
	UE_LOGF(LogSubmitToolDebug, Log, "Lore: downloaded %d of %d file(s) in %.0f ms.", OutFileBuffers.Num(), InDownloads.Num(), (FPlatformTime::Seconds() - StartSeconds) * 1000.0);
	// The buffers are keyed by depot path, so a path asked for twice counts once.
	TSet<FString> RequestedPaths;
	for (const FDownload& Download : InDownloads)
	{
		RequestedPaths.Add(Download.DepotPath);
	}
	return OutFileBuffers.Num() == RequestedPaths.Num();
}

bool FSubmitToolLore::ReadRemoteLatest(const FLoreGlobalArgs& InGlobals, const FString& InBranch, FString& OutRevision, FString& OutError)
{
	FLoreHash Latest;
	bool bFound = false;
	const auto Handler = [&Latest, &bFound](FLoreEventView Event, uint64)
	{
		if (FLoreBranchInfoEventDataView Info = Event.AsBranchInfo())
		{
			Latest = Info.GetLatestRemote();
			bFound = true;
		}
	};
	FLoreBranchInfoArgs Args;
	Args.SetBranch(InBranch);
	FLoreEventCallbackConfig Callback(Handler, 0, ELoreFoldChannels::Errors | ELoreFoldChannels::Warnings);
	const FLoreResult Result = LoreCore::LoreBranchInfo(InGlobals, Args, Callback);
	if (!Result.IsSuccess() || !bFound)
	{
		OutError = Result.Errors.IsEmpty() ? FString::Printf(TEXT("lore branch info ended with status %d"), Result.StatusCode) : FString::Join(Result.Errors, TEXT(" | "));
		return false;
	}
	if (Latest.IsZero())
	{
		OutError = TEXT("the branch has no revision on the remote");
		return false;
	}
	OutRevision = Latest.ToString();
	return true;
}

bool FSubmitToolLore::ReadFileAtRevision(const FLoreGlobalArgs& InGlobals, const FString& InRepositoryPath, const FString& InRevision, FSharedBuffer& OutBuffer, FString& OutError)
{
	// File write reads the revision's tree from the remote when the local store lacks it, and leaves the
	// workspace as it is.
	const FString TempFile = FPaths::CreateTempFilename(FPlatformProcess::UserTempDir(), TEXT("SubmitToolLore"), TEXT(".tmp"));
	ON_SCOPE_EXIT { IFileManager::Get().Delete(*TempFile, false, true, true); };
	FLoreFileWriteArgs Args;
	Args.SetPath(InRepositoryPath).SetRevision(InRevision).SetOutput(TempFile);
	FLoreEventCallbackConfig Callback([](FLoreEventView, uint64) {}, 0, ELoreFoldChannels::Errors | ELoreFoldChannels::Warnings);
	const FLoreResult Result = LoreCore::LoreFileWrite(InGlobals, Args, Callback);
	if (!Result.IsSuccess())
	{
		OutError = Result.Errors.IsEmpty() ? FString::Printf(TEXT("lore file write ended with status %d"), Result.StatusCode) : FString::Join(Result.Errors, TEXT(" | "));
		return false;
	}
	TArray64<uint8> Bytes;
	if (!FFileHelper::LoadFileToArray(Bytes, *TempFile))
	{
		OutError = FString::Printf(TEXT("could not read %s back"), *TempFile);
		return false;
	}
	OutBuffer = MakeSharedBufferFromArray(MoveTemp(Bytes));
	return true;
}

bool FSubmitToolLore::RunCommandInternal(FSCCommand& InCommand)
{
	// Reaching here means a Perforce-only feature is still enabled in a Lore workspace; the log names it.
	UE_LOGF(LogSubmitToolP4, Warning, "Lore: refused p4 '%ls'; Perforce commands are not run in a Lore workspace.", *InCommand.Command);
	InCommand.Results.ErrorMessages.Add(FText::FromString(FString::Printf(TEXT("p4 %s is not available in a Lore workspace"), *InCommand.Command)));
	return false;
}
