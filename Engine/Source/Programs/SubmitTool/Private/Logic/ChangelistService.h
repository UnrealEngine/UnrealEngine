// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Logic/Services/Interfaces/ISTSourceControlService.h"
#include "Containers/Ticker.h"
#include "Parameters/SubmitToolParameters.h"
#include "Services/Interfaces/ISubmitToolService.h"
#include "Tasks/Task.h"

class FSubmitToolServiceProvider;
using FSourceControlOperationRef = TSharedRef<class ISourceControlOperation, ESPMode::ThreadSafe>;


DECLARE_DELEGATE(FOnP4OperationCompleteDelegate)
DECLARE_DELEGATE_OneParam(FOnChangeListReadyDelegate, bool /*bValidState*/)
DECLARE_DELEGATE_OneParam(FOnChangelistRefreshDelegate, ETaskArea /*ChangedValue*/)
DECLARE_MULTICAST_DELEGATE(FOnCLDescriptionUpdated)

struct FChangelistData
{
	FString Description;
	TArray<FSCFileRef> Files;				// <Filename, DepotPath, State>
	TArray<FSCFileRef> ShelvedFiles;		// <{}, DepotPath, State>
	TMap<FString, FString> AllOpenFiles;	// <DepotPath, Change>
	bool bIsValid = false;					// Changelist data could be fetched and parsed correctly
	bool bIsShelfComplete = false;			// OpenFilesSet == ShelvedFilesSet, content may differ

	static FChangelistData Parse(
		const FString& CLID,
		const FSCCommand& DescribeCmd,
		const FSCCommand& OpenedCmd,
		const TMap<FString, FString>& DepotFileToLocalFile);
};

class FChangelistService final : public ISubmitToolService
{
public:

	FChangelistService(const FGeneralParameters& InParameters, const TSharedPtr<FSubmitToolServiceProvider> InServiceProvider, const FOnChangeListReadyDelegate& InCLReadyCallback, const FOnChangelistRefreshDelegate& InCLRefreshCallback);
	~FChangelistService();

	const FString GetCLID() const
	{
		check(IsInGameThread());
		if(!CLID.IsEmpty())
		{
			return CLID;
		}

		return TEXT("Invalid");
	}

	const FString& GetCLDescription()
	{
		check(IsInGameThread());
		return CLDescription;
	}

	bool SetCLDescription(const FString& newDescription, bool bNotifyEvent = false)
	{
		check(IsInGameThread());
		FString lineEndReplaced = newDescription.Replace(TEXT("\r\n"), TEXT("\n"));

		if(CLDescription.Equals(lineEndReplaced, ESearchCase::IgnoreCase))
		{
			return false;
		}

		CLDescription = lineEndReplaced;

		if(bNotifyEvent)
		{
			OnCLDescriptionUpdated.Broadcast();
		}

		return true;
	}

	const TArray<FSCFileRef>& GetFilesInCL() const
	{
		check(IsInGameThread());
		return Changelist.Files;
	}

	const TArray<FSCFileRef>& GetShelvedFilesInCL() const
	{
		check(IsInGameThread());
		return Changelist.ShelvedFiles;
	}

	bool HasShelvedFiles() const
	{
		check(IsInGameThread());
		return Changelist.ShelvedFiles.Num() > 0;
	}

	bool IsShelfComplete() const
	{
		check(IsInGameThread());
		return Changelist.bIsShelfComplete;
	}

	const TMap<FString, FString>& GetOpenFilesInChangelists() const
	{
		check(IsInGameThread());
		return Changelist.AllOpenFiles;
	}

	bool HasP4OperationsRunning() const
	{
		check(IsInGameThread());
		return !UpdateChangelistTask.IsCompleted() || SourceControlService->IsBusy();
	}

	bool IsShelfReady() const
	{
		return bIsShelfReady;
	}

	void Init();
	void Submit(const FString& InDescriptionAddendum = TEXT(""), TFunction<void(const FSCCommand&)> OnComplete = nullptr);

	//void Submit(const FString& InDescriptionAddendum = TEXT(""), const FSourceControlOperationComplete& OnSubmitComplete = FSourceControlOperationComplete());
	void CreateCLFromDefaultCL();
	void FetchChangelistDataAsync();
	void RevertUnchangedFiles(TFunction<void(const FSCCommand&)> OnComplete = nullptr);
	
	void UpdateP4CLDescription();
	void UpdateP4CLDescriptionSynchronously();
	void DeleteShelvedFiles(TFunction<void(const FSCCommand&)> OnComplete = nullptr);
	void ReplaceShelvedFiles(TFunction<void(const FSCCommand&)> OnComplete = nullptr);
	void CreateShelvedFiles(TFunction<void(const FSCCommand&)> OnComplete = nullptr);
	void UpdateShelvedFiles(TArray<FString> InFiles, TFunction<void(const FSCCommand&)> OnComplete = nullptr);
	void CheckShelfIsUpToDate(TFunction<void(bool, TArray<FString>)> OnComplete);
	void EnsureShelfIsCurrent();
	bool P4Tick(float DeltaTime);

	void CancelP4Operations();

	FOnCLDescriptionUpdated OnCLDescriptionUpdated;

private:
	mutable FCriticalSection Mutex;

	FString CLID;
	FString CurrentStream;
	const FGeneralParameters& Parameters;
	const FOnChangeListReadyDelegate& CLReadyCallback;
	const FOnChangelistRefreshDelegate& CLRefreshCallback;

	const FTSTicker::FDelegateHandle TickHandle;
	const TSharedPtr<FSubmitToolServiceProvider> ServiceProvider;
	const TSharedPtr<ISTSourceControlService> SourceControlService;

	FChangelistData Changelist;
	FString CLDescription;
	bool bIsShelfReady = false;
	bool bDiffTaskRunning = false;
	TOptional<bool> BroadcastReadyIsValid;
	TOptional<ETaskArea> BroadcastRefreshChangeType;

	UE::Tasks::TTask<TSharedRef<FSCCommand>> OpenedTask;
	UE::Tasks::TTask<TSharedRef<FSCCommand>> DescribeTask;
	UE::Tasks::TTask<FChangelistData> ParseChangelistTask;
	UE::Tasks::FTask UpdateChangelistTask;

	void WaitForChangelistData();
	FString ParseP4ChangesOutput(const FSCCRecord& InP4ChangeOutputRecords, const FString& InReplaceDescription);
	void CacheChangelistData();
	void UpdateCachedChangelistData();
	void PrintFilesAndShelvedFiles() const;
	TArray<FSCFileRef> ParseShelvedFilesFromP4(const FSCCommand& InCmd);
	TMap<FString, FString> RunWhereCommandSync(TArray<FString>&& InDepotPaths);
};

Expose_TNameOf(FChangelistService);
