// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Parameters/SubmitToolParameters.h"
#include "Logic/ProcessWrapper.h"
#include "Tasks/Task.h"
#include "Services/Interfaces/ISubmitToolService.h"
#include "Memory/SharedBuffer.h"
#include "Hash/Fnv.h"
#include "P4LockdownService.generated.h"


DECLARE_DELEGATE_OneParam(FOnConfigFileRetrieved, bool /*bValid*/)

class FSubmitToolServiceProvider;

UENUM()
enum class ELockdownType : int32
{
	None = 0,	
	Controlled,
	Hardcore
};

struct FCaseInsensitiveStringKeyFuncs : DefaultKeyFuncs<FString, false>
{
	static FORCEINLINE bool Matches(const FString& A, const FString& B)
	{
		return A.Equals(B, ESearchCase::IgnoreCase);
	}
	static FORCEINLINE uint32 GetKeyHash(const FString& Key)
	{
		const FString Lower = Key.ToLower();
		return UE::HashStringFNV1a32(MakeStringView(*Lower));
	}
};


struct FSubmitToolLockdownData
{
	TSet<FString, FCaseInsensitiveStringKeyFuncs> GroupNames;
	TSet<FString, FCaseInsensitiveStringKeyFuncs> GroupMessages;
	ELockdownType LockdownType = ELockdownType::None;
	TMap<FString, TSet<FString, FCaseInsensitiveStringKeyFuncs>> RequiredTags;
	bool bIsAllowlisted = true;


	void Append(FSubmitToolLockdownData&& OtherLockdown)
	{
		if (OtherLockdown.LockdownType == ELockdownType::None)
		{
			return;
		}

		GroupNames.Append(MoveTemp(OtherLockdown.GroupNames));
		GroupMessages.Append(MoveTemp(OtherLockdown.GroupMessages));
		for (auto It = OtherLockdown.RequiredTags.CreateIterator(); It; ++It)
		{
			if (RequiredTags.Contains(It->Key))
			{
				RequiredTags[It->Key].Append(MoveTemp(It->Value));
				It.RemoveCurrent();
			}
		}
		RequiredTags.Append(MoveTemp(OtherLockdown.RequiredTags));
		bIsAllowlisted &= OtherLockdown.bIsAllowlisted;
		if (LockdownType < OtherLockdown.LockdownType)
		{
			LockdownType = OtherLockdown.LockdownType;
		}
	}
};

class FP4LockdownService : public ISubmitToolService
{	
public:

	FP4LockdownService() = delete;
	FP4LockdownService(const FP4LockdownParameters& InParameters, TWeakPtr<FSubmitToolServiceProvider> InServiceProvider);
	FSubmitToolLockdownData ArePathsInLockdown(const TArray<FSCFileRef>& InPaths, const TSet<FString>& InDynamicFiles = TSet<FString>());
	bool IsBlockingOperationRunning() const
	{
		return DownloadTask.IsValid() && !DownloadTask.IsCompleted();
	}

private:

	enum EAllowListState
	{
		Missing,
		Cached,
		Downloaded
	};

	struct FAllowListData
	{
		bool bIsEnabled = true;
		FString FileId;
		FString GroupName;
		FString Message;
		ELockdownType LockdownType = ELockdownType::None;
		FString ValidTag;
		TSet<FString, FCaseInsensitiveStringKeyFuncs> AllowListers;
		TSet<FString, FCaseInsensitiveStringKeyFuncs> Members;
		TArray<TPair<bool, FString>> Views;
	};


	struct FOverrideData : public FAllowListData
	{
		TSet<FString> Sections;
	};
	FSubmitToolLockdownData IsPathInLockdown(const FSCFileRef& InPath, const TSet<FString>& InDynamicFiles) const;
	void DownloadAllowListData();
	bool WaitForAllowListData();
	void ParseAllowListData();
	void ParseAllowListFiles(const TMap<FString, FString>& InFiles, bool bEnabled = true);

	void GetAdditionalHardlockedPaths();
	FString GetFilePath(const FString& InConfigId);

	TMap<FString, FSharedBuffer> DownloadedFiles;
	UE::Tasks::TTask<bool> DownloadTask;
	TWeakPtr<FSubmitToolServiceProvider> ServiceProvider;
	const FP4LockdownParameters& Parameters;
	TArray<FAllowListData> AllowListData;
	TArray<FOverrideData> OverrideData;
	TArray<FString> AdditionalHardlocks;
	EAllowListState AllowListState = EAllowListState::Missing;
	FCriticalSection Mutex;
};

Expose_TNameOf(FP4LockdownService);
