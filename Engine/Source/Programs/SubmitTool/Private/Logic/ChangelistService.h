// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "ISourceControlProvider.h"
#include "ISourceControlChangelist.h"
#include "ISourceControlChangelistState.h"
#include "Models/SCFile.h"
#include "Containers/Ticker.h"
#include "Parameters/SubmitToolParameters.h"
#include "Services/Interfaces/ISubmitToolService.h"
#include "Tasks/Task.h"

struct FSourceControlResultInfo;
struct FSCCommand;
class FSubmitToolServiceProvider;
class ISTSourceControlService;
using FSourceControlOperationRef = TSharedRef<class ISourceControlOperation, ESPMode::ThreadSafe>;


DECLARE_DELEGATE(FOnP4OperationCompleteDelegate)
DECLARE_DELEGATE_OneParam(FOnChangeListReadyDelegate, bool /*bValidState*/)
DECLARE_DELEGATE_OneParam(FOnChangelistRefreshDelegate, ETaskArea /*ChangedValue*/)
DECLARE_MULTICAST_DELEGATE(FOnCLDescriptionUpdated)


class FChangelistService final : public ISubmitToolService
{
public:

	FChangelistService(const FGeneralParameters& InParameters, const TSharedPtr<FSubmitToolServiceProvider> InServiceProvider, const FOnChangeListReadyDelegate& InCLReadyCallback, const FOnChangelistRefreshDelegate& InCLRefreshCallback);
	~FChangelistService();

	const FString GetCLID() const
	{
		check(IsInGameThread());
		if(ChangelistPtr.IsValid())
		{
			return ChangelistPtr->GetIdentifier();
		} 
		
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
		return FilesInCL;
	}

	const TArray<FSCFileRef>& GetShelvedFilesInCL() const
	{
		check(IsInGameThread());
		return ShelvedFilesInCL;
	}

	bool HasShelvedFiles() const
	{
		check(IsInGameThread());
		return ShelvedFilesInCL.Num() != 0;
	}

	bool HasP4OperationsRunning() const
	{
		check(IsInGameThread());
		return ActiveP4Operations.Num() > 0;
	}

	bool IsShelfReady() const
	{
		return bIsShelfReady;
	}

	void Init();
	void Submit(const FString& InDescriptionAddendum = TEXT(""), const FSourceControlOperationComplete& OnSubmitComplete = FSourceControlOperationComplete());
	void CreateCLFromDefaultCL();
	void FetchChangelistDataAsync();
	void RevertUnchangedFilesAsync(const FSourceControlOperationComplete& OnRevertComplete = FSourceControlOperationComplete());
	void SendCLDescriptionToP4(EConcurrency::Type Concurrency = EConcurrency::Asynchronous, FOnP4OperationCompleteDelegate InCallback = nullptr);
	void DeleteShelvedFiles(const FSourceControlOperationComplete& OnDeleteComplete);
	void CreateShelvedFiles(const FSourceControlOperationComplete& OnCreateComplete);
	void UpdateShelvedFiles(TArray<FString> InFiles, TFunction<void(bool)> OnComplete = nullptr);
	void CheckShelfIsUpToDate(TFunction<void(bool, TArray<FString>)> OnComplete);
	void EnsureShelfIsCurrent();
	bool P4Tick(float DeltaTime);

	bool IsP4OperationRunning(FName OperationName = FName());
	void CancelP4Operations(FName OperationName = FName());

	FOnCLDescriptionUpdated OnCLDescriptionUpdated;

	const TArray<FString>& GetOpenedFilesDepotPaths();
	const TArray<FString>& GetShelvedFilesDepotPaths();
	const TMap<FString, FString>& GetOpenFilesInChangelists();

private:
	mutable FCriticalSection Mutex;

	FString CLID;
	FString CurrentStream;
	const FGeneralParameters& Parameters;
	const FOnChangeListReadyDelegate& CLReadyCallback;
	const FOnChangelistRefreshDelegate& CLRefreshCallback;

	const FTSTicker::FDelegateHandle TickHandle;
	ISourceControlProvider* CachedSCCProvider;
	const TSharedPtr<FSubmitToolServiceProvider> ServiceProvider;
	const TSharedPtr<ISTSourceControlService> SourceControlService;

	TArray<TSharedRef<ISourceControlOperation>> ActiveP4Operations;
	UE::Tasks::TTask<TSharedRef<FSCCommand>> InitialP4OpenedFilesTask;
	UE::Tasks::TTask<TSharedRef<FSCCommand>> InitialP4ShelvedFilesTask;

	FSourceControlChangelistPtr ChangelistPtr = nullptr;
	FSourceControlChangelistStatePtr ChangelistState = nullptr;
	// Extracted data cached from ChangelistState by CacheChangelistState/UpdateCachedChangelistState
	FText OriginalDescription;
	FString CLDescription;
	TArray<FSCFileRef> FilesInCL;
	TArray<FSCFileRef> ShelvedFilesInCL;
	// Data filled by duplicated queries in GetOpenedFilesDepotPaths/GetShelvedFilesDepotPaths since the SourceControl API hides this data
	TArray<FString> FilesDepotPaths;
	TArray<FString> ShelvedFilesDepotPaths;
	// Map filled once by GetOpenedFilesDepotPaths which is more efficient than a FUpdatePendingChangelistsStatus operation for all states for all pending changelists.
	TMap<FString, FString> OpenFilesInChangelists;
	bool bIsShelfReady = false;
	bool bDiffTaskRunning = false;
	void FindInitialChangelistsAsync();

	void WaitForInitialP4RunTasks();
	UE::Tasks::TTask<TSharedRef<FSCCommand>> LaunchGetOpenedFilesDepotPaths() const;
	UE::Tasks::TTask<TSharedRef<FSCCommand>> LaunchGetShelvedFilesDepotPaths() const;

	void ParseOpenedFilesDepotPaths(TSharedRef<FSCCommand> InCompletedSCCommand);
	void ParseShelvedFilesDepotPaths(TSharedRef<FSCCommand> InCompletedSCCommand);

	void FetchChangelistCallback(const FSourceControlOperationRef& UpdateOperation, ECommandResult::Type Result);
	void CacheChangelistState();
	void UpdateCachedChangelistState();
	bool AreCLDescriptionsIdentical() const;
	void PrintFilesAndShelvedFiles() const;

	void PrintMessages(const FSourceControlResultInfo& ResultInfo) const;
	void PrintErrorMessages(const FSourceControlResultInfo& ResultInfo) const;


};

Expose_TNameOf(FChangelistService);
