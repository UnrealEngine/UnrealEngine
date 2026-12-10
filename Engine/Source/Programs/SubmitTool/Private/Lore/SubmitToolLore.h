// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Logic/Services/Interfaces/ISTSourceControlService.h"

class FLoreGlobalArgs;
class FLoreUserDirectory;

// Source control service for a Lore workspace. ISTSourceControlService is a Perforce command bus;
// this implementation does not emulate p4 verbs. Every p4 command is refused, and the Perforce-only
// queries (streams, depth, auth ticket, groups) answer empty, so the validators that need them are
// disabled by the Lore config layer. Users come from FLoreUserDirectory. The Lore work itself lives in
// FLoreChangelistService.
class FSubmitToolLore final : public ISTSourceControlService
{
public:
	inline static const FString ProviderName = TEXT("Lore");

	// Reads the [SubmitTool.Lore] keys DownloadFiles needs from the Lore layers and -ini-file
	// (FLoreWorkspace::ReadStartupParameters), so DownloadFiles works before InitializeParameters.
	explicit FSubmitToolLore(const FString& InRootDir);
	FSubmitToolLore(const FString& InRootDir, const FLoreParameters& InStartupParameters);

	virtual void InitializeParameters(const FSubmitToolParameters& InParameters) override;
	virtual FString GetProviderName() const override { return ProviderName; }

	virtual void GetUsers(const FOnUsersGet::FDelegate& Callback) override;
	virtual void GetGroups(const FOnGroupsGet::FDelegate& Callback) override;
	virtual void GetUsersAndGroups(const FOnUsersAndGroupsGet::FDelegate& Callback) override;

	// Reads each depot path from the latest remote revision of the branch OfficialBranchDepotRoots maps it to
	// (StartupConfigBranchOverride replaces it), without touching the workspace. A local path under the
	// workspace, or a path of the change with #have, is read at the revision the pending changes sit on (the
	// parent under -revision), the version a change edits, and keyed by the file's depot path as p4 print keys
	// it, or by its local path when no depot root is known. Other revision specifiers, unmapped depot paths and
	// other local paths are refused with a warning. True when every path was read; OutFileBuffers holds the
	// files read once the task completes.
	virtual UE::Tasks::TTask<bool> DownloadFiles(TArray<FString>&& FilePaths, TSharedPtr<TMap<FString, FSharedBuffer>> OutFileBuffers, bool bSilentErrors = false) override;

	// One path DownloadFiles reads: from Branch, at RepositoryPath; at Revision when it is set, else at the
	// branch's latest remote revision.
	struct FDownload
	{
		FString DepotPath;
		FString Branch;
		FString RepositoryPath;
		FString Revision;
	};

	// What the last status of a root read: its branch, the revision its pending changes sit on (the parent
	// of a revision validated with -revision) and the prefix its files' depot paths are built with.
	struct FPendingBase
	{
		FString Branch;
		FString Revision;
		FString DepotPathPrefix;
	};

	// Maps InPath for DownloadFiles; false with OutReason when it is refused.
	static bool ResolveDownload(const FString& InPath, const FLoreParameters& InParameters, FDownload& OutDownload, FString& OutReason);
	// Maps a local path under InRootDir for DownloadFiles, at InBase; false with OutReason when it is refused.
	static bool ResolveLocalDownload(const FString& InPath, const FString& InRootDir, const FPendingBase& InBase, FDownload& OutDownload, FString& OutReason);
	// Maps <path>#have for DownloadFiles, at InBase, keyed by the path without the specifier. The path is a depot
	// path built with InBase's prefix, or a local path under InRootDir when there is no prefix; false with
	// OutReason when it is refused.
	static bool ResolveHaveDownload(const FString& InPath, const FString& InRootDir, const FPendingBase& InBase, FDownload& OutDownload, FString& OutReason);
	virtual const TArray<TSharedPtr<FUserData>>& GetRecentUsers() const override;
	virtual void AddRecentUser(TSharedPtr<FUserData>& User) override;
	virtual const TArray<TSharedPtr<FString>>& GetRecentGroups() const override { return RecentGroups; }
	virtual void AddRecentGroup(TSharedPtr<FString>& Group) override {}

	virtual TSharedPtr<FUserData> GetUserDataFromCache(const FString& Username) const override;
	virtual void FindUserByLogin(const FString& InLogin, TFunction<void(TSharedPtr<FUserData>)> InOnComplete) override;

	// The user directory of InRootDir's service once its parameters are initialized, else null. Keyed by root
	// like the branch, so other services reach it without knowing the concrete service type.
	static TSharedPtr<FLoreUserDirectory> FindUserDirectory(const FString& InRootDir);

	virtual const TArray<FSCCStream*>& GetClientStreams() const override { return ClientStreams; }
	virtual const FSCCStream* GetSCCStream(const FString& InStreamName) override { return nullptr; }
	virtual const FString GetRootStreamName() override { return FString(); }
	// The current Lore branch, as the last status of this root's changelist service read it; empty until
	// the first one completes. Callers use it as the display name of where the change is going.
	virtual const FString GetCurrentStreamName() override;
	virtual const FString GetP4StreamName() override { return FString(); }
	// The p4-stream of the official branch the current branch descends from; empty when none resolves.
	virtual UE::Tasks::TTask<FString> GetStartupStreamKey() override;
	virtual int32 GetDepotStreamDepth(const FString& InDepotName) override { return 0; }
	virtual FAuthTicket GetAuthTicket() override { return FAuthTicket(); }
	virtual void RequestCancel() override {}
	virtual bool CanCancel() const override { return false; }
	virtual bool IsBusy() const override { return false; }

	const FString& GetRootDir() const { return RootDir; }

	// Arguments every LoreCore call from SubmitTool starts from.
	static FLoreGlobalArgs MakeGlobalArgs(const FString& InRootDir);

	// Records what a status of InRootDir read; GetCurrentStreamName of that root returns its branch, and
	// DownloadFiles reads that root's local paths at its revision.
	static void PublishPendingBase(const FString& InRootDir, const FPendingBase& InBase);

protected:
	virtual bool RunCommandInternal(FSCCommand& InCommand) override;

private:
	// Runs on a task; owns copies of everything it reads, so the service may go away while it runs.
	static bool FetchFiles(const FString& InRootDir, const TArray<FDownload>& InDownloads, TMap<FString, FSharedBuffer>& OutFileBuffers);
	static bool ReadRemoteLatest(const FLoreGlobalArgs& InGlobals, const FString& InBranch, FString& OutRevision, FString& OutError);
	static bool ReadFileAtRevision(const FLoreGlobalArgs& InGlobals, const FString& InRepositoryPath, const FString& InRevision, FSharedBuffer& OutBuffer, FString& OutError);

	const FString RootDir;
	const FLoreParameters StartupParameters;

	TSharedPtr<FLoreUserDirectory> UserDirectory;
	TArray<TSharedPtr<FUserData>> NoUsers;
	TArray<TSharedPtr<FString>> Groups;
	TArray<TSharedPtr<FString>> RecentGroups;
	TArray<FSCCStream*> ClientStreams;
};
