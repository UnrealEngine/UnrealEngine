// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Parameters/SubmitToolParameters.h"
#include "Logic/ProcessWrapper.h"
#include "Tasks/Task.h"
#include "Services/Interfaces/ISubmitToolService.h"
#include "Memory/SharedBuffer.h"
#include "Hash/Fnv.h"

DECLARE_DELEGATE_OneParam(FOnConfigFileRetrieved, bool /*bValid*/)

class FSubmitToolServiceProvider;

struct FPathLockdownResult
{
	TSet<FString> GroupNames;
	TSet<FString> Messages;
	bool bIsLocked;
	bool bAllowlisted;
};

class FP4LockdownService : public ISubmitToolService
{	
public:

	FP4LockdownService() = delete;
	FP4LockdownService(const FP4LockdownParameters& InParameters, TWeakPtr<FSubmitToolServiceProvider> InServiceProvider);
	FPathLockdownResult ArePathsInLockdown(const TArray<FSCFileRef>& InPaths);
	bool IsBlockingOperationRunning() const
	{
		return DownloadTask.IsValid() && !DownloadTask.IsCompleted();
	}

private:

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

	enum EAllowListState
	{
		Missing,
		Cached,
		Downloaded
	};

	struct FAllowListData
	{
		FString GroupName;
		FString Message;
		TSet<FString, FCaseInsensitiveStringKeyFuncs> AllowListers;
		TArray<TPair<bool, FString>> Views;
	};

	struct FOverrideData : public FAllowListData
	{
		TSet<FString> Sections;
	};


	FPathLockdownResult IsPathInLockdown(const FString& InPath) const;
	void DownloadAllowListData();
	bool WaitForAllowListData();
	void ParseAllowListData();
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
