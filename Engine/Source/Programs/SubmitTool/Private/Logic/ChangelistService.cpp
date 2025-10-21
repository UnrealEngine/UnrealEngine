// Copyright Epic Games, Inc. All Rights Reserved.

#include "ChangelistService.h"

#include "Algo/Find.h"
#include "Configuration/Configuration.h"
#include "Logging/SubmitToolLog.h"
#include "Logic/Services/Interfaces/ICacheDataService.h"
#include "Logic/Services/Interfaces/ISTSourceControlService.h"
#include "Models/ModelInterface.h"
#include "Models/SubmitToolUserPrefs.h"
#include "HAL/FileManagerGeneric.h"
#include "CommandLine/CmdLineParameters.h"
#include "SubmitToolUtils.h"

#include "ISourceControlProvider.h"
#include "ISourceControlOperation.h"
#include "SourceControlOperations.h"
#include "SourceControlResultInfo.h"

namespace ChangelistServiceConstants {
	constexpr float TickDelay = 5.f;
}

FChangelistService::FChangelistService(
	const FGeneralParameters& InParameters,
	const TSharedPtr<FSubmitToolServiceProvider> InServiceProvider,
	const FOnChangeListReadyDelegate& InCLReadyCallback,
	const FOnChangelistRefreshDelegate& InCLRefreshCallback) :
	Parameters(InParameters),
	CLReadyCallback(InCLReadyCallback),
	CLRefreshCallback(InCLRefreshCallback),
	TickHandle(FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateRaw(this, &FChangelistService::P4Tick), ChangelistServiceConstants::TickDelay)),
	ServiceProvider(InServiceProvider),
	SourceControlService(InServiceProvider->GetService<ISTSourceControlService>())
{
	FCmdLineParameters::Get().GetValue(FSubmitToolCmdLine::P4ChangeList, CLID);
	Init();
}

FChangelistService::~FChangelistService()
{
	OnCLDescriptionUpdated.Clear();
}

void FChangelistService::Init()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FChangelistService::Init);
	if(SourceControlService->GetProvider().IsValid())
	{
		InitialP4RunTasks.Add(LaunchGetFilesDepotPaths());
		InitialP4RunTasks.Add(LaunchGetShelvedFilesDepotPaths());
		InitialP4RunTasks.Add(LaunchGetOpenFilesInChangelists());

		CachedSCCProvider = SourceControlService->GetProvider().Get();

		if(!CLID.IsNumeric() && CLID.Equals(TEXT("default"), ESearchCase::IgnoreCase))
		{
			CreateCLFromDefaultCL();
		}
		else
		{
			FindInitialChangelistsAsync();
		}
		
	}
	else
	{
		UE_LOG(LogSubmitToolP4, Error, TEXT("Perforce Connection was invalid"));
	}
}

void FChangelistService::FindInitialChangelistsAsync()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FChangelistService::FindInitialChangelistsAsync);

	TSharedRef<FUpdatePendingChangelistsStatus> UpdatePendingChangelistsOperation = ISourceControlOperation::Create<FUpdatePendingChangelistsStatus>();
	UpdatePendingChangelistsOperation->SetUpdateAllChangelists(true);

	UE_LOG(LogSubmitToolP4Debug, Log, TEXT("Finding available changelists"));

	ActiveP4Operations.Add(UpdatePendingChangelistsOperation);

	CachedSCCProvider->Execute(UpdatePendingChangelistsOperation, EConcurrency::Asynchronous, FSourceControlOperationComplete::CreateLambda([this](const FSourceControlOperationRef& UpdateOperation, ECommandResult::Type Result)
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(FChangelistService::FindInitialChangelistsAsync_Result);
			if(Result == ECommandResult::Succeeded)
			{
				TArray<FSourceControlChangelistRef> Changelists = CachedSCCProvider->GetChangelists(EStateCacheUsage::Use);
				if (FSourceControlChangelistRef* Changelist = Algo::FindByPredicate(Changelists, [this](const FSourceControlChangelistRef& CL){ return CL->GetIdentifier() == CLID; }))
				{
					ChangelistPtr = *Changelist;
				}
			}
			else if(Result == ECommandResult::Cancelled)
			{
				UE_LOG(LogSubmitToolP4, Warning, TEXT("Cancelled finding available changelists"));
			}
			else if(Result == ECommandResult::Failed)
			{
				UE_LOG(LogSubmitToolP4, Error, TEXT("Failed to find available changelists."));
				PrintErrorMessages(UpdateOperation->GetResultInfo());
			}

			ActiveP4Operations.Remove(UpdateOperation);

			if(ChangelistPtr)
			{
				FetchChangelistDataAsync();
			}
			else
			{
				UE_LOG(LogSubmitToolP4, Error, TEXT("Couldn't retrieve information for CL %s"), *CLID);
				FModelInterface::SetErrorState();
			}
		}));
}

void FChangelistService::FetchChangelistDataAsync()
{
	check(ChangelistPtr.IsValid());

	TRACE_CPUPROFILER_EVENT_SCOPE(FChangelistService::FetchChangelistDataAsync);

	UE_LOG(LogSubmitToolP4Debug, Log, TEXT("Updating CL %s changes from P4"), *GetCLID());
	TSharedRef<FUpdatePendingChangelistsStatus> UpdatePendingChangelistsOperation = ISourceControlOperation::Create<FUpdatePendingChangelistsStatus>();
	UpdatePendingChangelistsOperation->SetUpdateFilesStates(true);
	UpdatePendingChangelistsOperation->SetUpdateShelvedFilesStates(true);
	FSourceControlChangelistRef Changelist = ChangelistPtr.ToSharedRef();
	UpdatePendingChangelistsOperation.Get().SetChangelistsToUpdate(MakeArrayView(&Changelist, 1));

	ActiveP4Operations.Add(UpdatePendingChangelistsOperation);
	CachedSCCProvider->Execute(UpdatePendingChangelistsOperation, EConcurrency::Asynchronous, FSourceControlOperationComplete::CreateRaw(this, &FChangelistService::FetchChangelistCallback));
}


void FChangelistService::FetchChangelistCallback(const FSourceControlOperationRef& UpdateOperation, ECommandResult::Type Result)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FChangelistService::FetchChangelistCallback);

	if(Result == ECommandResult::Succeeded)
	{
		UE_LOG(LogSubmitToolP4Debug, Log, TEXT("Fetch changelist operation succeeded."));
		PrintMessages(UpdateOperation->GetResultInfo());

		TArray<FSourceControlChangelistRef> Changelists = CachedSCCProvider->GetChangelists(EStateCacheUsage::Use);
		if (Algo::FindByPredicate(Changelists, [this](const FSourceControlChangelistRef& CL){ return CL->GetIdentifier() == CLID; }))
		{
			// If this is the first time we fetch results from perforce, we cache our CL State object and let the app know 
			if (!ChangelistState.IsValid())
			{
				ChangelistState = CachedSCCProvider->GetState(ChangelistPtr.ToSharedRef(), EStateCacheUsage::Use);
				CacheChangelistState();
				PrintFilesAndShelvedFiles();
				CLReadyCallback.ExecuteIfBound(ChangelistState.IsValid());
			}
			// else we simply update our cached stae
			else
			{
				ChangelistState = CachedSCCProvider->GetState(ChangelistPtr.ToSharedRef(), EStateCacheUsage::Use);
				UpdateCachedChangelistState();
			}
		}
		else
		{
			UE_LOG(LogSubmitToolP4, Error, TEXT("Failed to fetch and update CL %s from P4"), *CLID);
		}
	}
	else if(Result == ECommandResult::Cancelled)
	{
		UE_LOG(LogSubmitToolP4, Warning, TEXT("Update operation cancelled."));
	}
	else if(Result == ECommandResult::Failed)
	{
		UE_LOG(LogSubmitToolP4, Warning, TEXT("Update operation failed."));
		PrintErrorMessages(UpdateOperation->GetResultInfo());
	}

	ActiveP4Operations.Remove(UpdateOperation);
}

void FChangelistService::RevertUnchangedFilesAsync(const FSourceControlOperationComplete& OnRevertComplete)
{
	UE_LOG(LogSubmitToolP4, Log, TEXT("Reverting unchanged files from CL %s..."), *GetCLID());

	TSharedRef<FRevertUnchanged> RevertUnchangedOperation = ISourceControlOperation::Create<FRevertUnchanged>();

	ActiveP4Operations.Add(RevertUnchangedOperation);

	CachedSCCProvider->Execute(RevertUnchangedOperation, ChangelistPtr, EConcurrency::Asynchronous, FSourceControlOperationComplete::CreateLambda(
		[this, OnRevertComplete](const FSourceControlOperationRef& Operation, ECommandResult::Type Result) {

			// Revert Unchanged returns as failed if there were no files to revert, check ErrorMessages to see actual failures
			if(Result == ECommandResult::Cancelled)
			{
				UE_LOG(LogSubmitToolP4, Warning, TEXT("Revert unchanged operation cancelled."));
			}
			else if(Result == ECommandResult::Succeeded)
			{
				UE_LOG(LogSubmitToolP4, Log, TEXT("Revert unchanged operation succeeded."));
				FilesInCL = ChangelistState->GetFilesStates();
				FilesDepotPaths.Reset(FilesInCL.Num());
				PrintFilesAndShelvedFiles();
			}
			else if(Operation->GetResultInfo().ErrorMessages.Num() == 0)
			{
				UE_LOG(LogSubmitToolP4, Log, TEXT("There were no unchanged files to revert."));
			}
			else if(Result == ECommandResult::Failed)
			{
				UE_LOG(LogSubmitToolP4, Error, TEXT("CL %s revert unchanged operation failed:"), *GetCLID());
				PrintErrorMessages(Operation->GetResultInfo());
			}

			ActiveP4Operations.Remove(Operation);
			OnRevertComplete.ExecuteIfBound(Operation, Result);
		}
	));
}

void FChangelistService::CacheChangelistState()
{
	check(ChangelistState);

	OriginalDescription = ChangelistState->GetDescriptionText();
	CLDescription = ChangelistState->GetDescriptionText().ToString();
	FilesInCL = ChangelistState->GetFilesStates();
	ShelvedFilesInCL = ChangelistState->GetShelvedFilesStates();
}

void FChangelistService::UpdateCachedChangelistState()
{
	check(ChangelistState);

	ETaskArea ChangeType = ETaskArea::None;

	if(!AreCLDescriptionsIdentical())
	{
		ChangeType |= ETaskArea::Changelist;

		UE_LOG(LogSubmitToolP4, Log, TEXT("CL %s Description was updated outside of Submit Tool while it was still open, Description has been updated to match P4V."), *GetCLID());
		UE_LOG(LogSubmitToolP4Debug, Log, TEXT("\n - Original Description '%s'\n - Submit Tool Description '%s'\n - New Description '%s'"), *OriginalDescription.ToString(), *CLDescription, *ChangelistState->GetDescriptionText().ToString());

		OriginalDescription = ChangelistState->GetDescriptionText();
		CLDescription = ChangelistState->GetDescriptionText().ToString();
	}


	bool bNewLocalFiles = false;
	if (ChangelistState->GetFilesStatesNum() == FilesInCL.Num())
	{
		const TArray<FSourceControlStateRef>& PendingFileStates = ChangelistState->GetFilesStates();
		Algo::StableSortBy(PendingFileStates, [](const FSourceControlStateRef& FileState) { return FileState->GetFilename(); });
		Algo::StableSortBy(FilesInCL, [](const FSourceControlStateRef& FileState) { return FileState->GetFilename(); });

		for (size_t i = 0; i < PendingFileStates.Num(); ++i)
		{
			if (!PendingFileStates[i]->GetFilename().Equals(FilesInCL[i]->GetFilename(), ESearchCase::IgnoreCase))
			{
				bNewLocalFiles = true;
				break;
			}
		}
	}
	else
	{
		bNewLocalFiles = true;
	}

	if(bNewLocalFiles)
	{
		UE_LOG(LogSubmitToolP4, Log, TEXT("CL %s files were updated outside of Submit Tool while it was open, Validation state has been reset"), *GetCLID());
		UE_LOG(LogSubmitToolP4Debug, Log, TEXT("Current ST File info:"));
		PrintFilesAndShelvedFiles();
		ChangeType |= ETaskArea::LocalFiles;
		FilesInCL = ChangelistState->GetFilesStates();
		FilesDepotPaths.Reset(FilesInCL.Num());
		UE_LOG(LogSubmitToolP4Debug, Log, TEXT("New P4 File info:"));
		PrintFilesAndShelvedFiles();
	}

	bool bNewShelf = false;
	if (ChangelistState->GetShelvedFilesStatesNum() == ShelvedFilesInCL.Num())
	{
		const TArray<FSourceControlStateRef>& P4Shelf = ChangelistState->GetShelvedFilesStates();
		Algo::StableSortBy(P4Shelf, [](const FSourceControlStateRef& FileState) { return FileState->GetFilename(); });
		Algo::StableSortBy(ShelvedFilesInCL, [](const FSourceControlStateRef& FileState) { return FileState->GetFilename(); });

		for (size_t i = 0; i < P4Shelf.Num(); ++i)
		{
			if (!P4Shelf[i]->GetFilename().Equals(ShelvedFilesInCL[i]->GetFilename(), ESearchCase::IgnoreCase))
			{
				bNewShelf = true;
				break;
			}
		}
	}
	else
	{
		bNewShelf = true;
	}

	if(bNewShelf)
	{
		UE_LOG(LogSubmitToolP4, Log, TEXT("CL %s shelved files were updated outside of Submit Tool while it was open, Validation state has been reset"), *GetCLID());
		UE_LOG(LogSubmitToolP4Debug, Log, TEXT("Current ST File info:"));
		PrintFilesAndShelvedFiles();
		ChangeType |= ETaskArea::ShelvedFiles;
		ShelvedFilesInCL = ChangelistState->GetShelvedFilesStates();
		ShelvedFilesDepotPaths.Reset(ShelvedFilesInCL.Num());
		UE_LOG(LogSubmitToolP4Debug, Log, TEXT("New P4 File info:"));
		PrintFilesAndShelvedFiles();
	}

	if(ChangeType != ETaskArea::None)
	{
		CLRefreshCallback.ExecuteIfBound(ChangeType);
	}
}

bool FChangelistService::AreCLDescriptionsIdentical() const
{
	const FString NewDescription = ChangelistState->GetDescriptionText()
		.ToString()
		.TrimStartAndEnd()
		.TrimChar('\n');

	const FString CurrentDescription = OriginalDescription
		.ToString()
		.TrimStartAndEnd()
		.TrimChar('\n');

	return NewDescription.Equals(CurrentDescription, ESearchCase::IgnoreCase);
}

void FChangelistService::PrintMessages(const FSourceControlResultInfo& ResultInfo) const
{
	for(const FText& Msg : ResultInfo.InfoMessages)
	{
		UE_LOG(LogSubmitToolP4Debug, Log, TEXT("%s"), *Msg.ToString());
	}
}

void FChangelistService::PrintErrorMessages(const FSourceControlResultInfo& ResultInfo) const
{
	for(const FText& errorMsg : ResultInfo.ErrorMessages)
	{
		UE_LOG(LogSubmitToolP4, Error, TEXT("%s"), *errorMsg.ToString());
	}
}

void FChangelistService::Submit(const FString& InDescriptionAddendum, const FSourceControlOperationComplete& OnSubmitComplete)
{
	UE_LOG(LogSubmitToolP4, Warning, TEXT("Submit in progress for CL: %s. Please wait..."), *GetCLID());

	TSharedRef<FCheckIn, ESPMode::ThreadSafe> CheckinOp = ISourceControlOperation::Create<FCheckIn>();

	FString FinalDescription = FString::Format(TEXT("{0}{1}"), { CLDescription, InDescriptionAddendum });

	CheckinOp->SetDescription(FText::FromString(FinalDescription));

	ActiveP4Operations.Add(CheckinOp);

	CachedSCCProvider->Execute(CheckinOp, ChangelistPtr, EConcurrency::Asynchronous, FSourceControlOperationComplete::CreateLambda(
		[this, OnSubmitComplete](const FSourceControlOperationRef& Operation, ECommandResult::Type Result) {
			if(Result == ECommandResult::Failed)
			{
				UE_LOG(LogSubmitToolP4, Error, TEXT("CL %s submit operation failed:"), *GetCLID());
				PrintErrorMessages(Operation->GetResultInfo());
			}
			else if(Result == ECommandResult::Succeeded)
			{
				TSharedRef<FCheckIn> CheckIn = StaticCastSharedRef<FCheckIn>(Operation);
				UE_LOG(LogSubmitToolP4, Log, TEXT("Submit operation succeeded: %s"), *CheckIn->GetSuccessMessage().ToString());
			}
			else if(Result == ECommandResult::Cancelled)
			{
				UE_LOG(LogSubmitToolP4, Warning, TEXT("Submit operation cancelled."));
			}

			ActiveP4Operations.Remove(Operation);
			OnSubmitComplete.ExecuteIfBound(Operation, Result);
		}
	));
}

void FChangelistService::SendCLDescriptionToP4(EConcurrency::Type Concurrency, FOnP4OperationCompleteDelegate InCallback)
{
	if(!CLDescription.Equals(OriginalDescription.ToString()))
	{
		UE_LOG(LogSubmitToolP4Debug, Log, TEXT("Saving CL %s"), *GetCLID());
		TSharedRef<FEditChangelist, ESPMode::ThreadSafe> EditCLOp = ISourceControlOperation::Create<FEditChangelist>();
		EditCLOp->SetDescription(FText::FromString(CLDescription));

		ActiveP4Operations.Add(EditCLOp);

		CachedSCCProvider->Execute(EditCLOp, ChangelistPtr, Concurrency, FSourceControlOperationComplete::CreateLambda(
			[this, InCallback](const FSourceControlOperationRef& UpdateOperation, ECommandResult::Type Result) {
				if(Result == ECommandResult::Failed)
				{
					UE_LOG(LogSubmitToolP4, Error, TEXT("CL %s edit changelist operation %s failed:"), *GetCLID(), *UpdateOperation->GetName().ToString());
					PrintErrorMessages(UpdateOperation->GetResultInfo());
				}
				else if(Result == ECommandResult::Succeeded)
				{
					UE_LOG(LogSubmitToolP4, Log, TEXT("CL %s edit changelist operation succeeded."), *GetCLID());
					OriginalDescription = FText::FromString(CLDescription);
				}
				else if(Result == ECommandResult::Cancelled)
				{
					UE_LOG(LogSubmitToolP4, Warning, TEXT("CL %s edit changelist operation cancelled."), *GetCLID());
				}

				ActiveP4Operations.Remove(UpdateOperation);

				InCallback.ExecuteIfBound();
			}
		));
	}
	else
	{
		InCallback.ExecuteIfBound();
	}
}

void FChangelistService::DeleteShelvedFiles(const FSourceControlOperationComplete& OnDeleteComplete)
{
	UE_LOG(LogSubmitToolP4, Log, TEXT("Removing shelved files in CL %s..."), *GetCLID());
	const TSharedRef<FDeleteShelved, ESPMode::ThreadSafe> DeleteShelvedOp = ISourceControlOperation::Create<FDeleteShelved>();

	ActiveP4Operations.Add(DeleteShelvedOp);

	CachedSCCProvider->Execute(DeleteShelvedOp, ChangelistPtr, EConcurrency::Asynchronous, FSourceControlOperationComplete::CreateLambda(
		[this, OnDeleteComplete](const FSourceControlOperationRef& DeleteShelvedOp, ECommandResult::Type Result) {
			if(Result == ECommandResult::Failed)
			{
				UE_LOG(LogSubmitToolP4, Error, TEXT("CL %s delete shelved operation failed:"), *GetCLID());

				PrintErrorMessages(DeleteShelvedOp->GetResultInfo());
			}
			else if(Result == ECommandResult::Succeeded)
			{
				ShelvedFilesInCL.Reset();
				ShelvedFilesDepotPaths.Reset();
				UE_LOG(LogSubmitToolP4, Log, TEXT("CL %s delete shelved operation succeeded"), *GetCLID());
			}
			else if(Result == ECommandResult::Cancelled)
			{
				UE_LOG(LogSubmitToolP4, Warning, TEXT("CL %s delete shelved operation cancelled."), *GetCLID());
			}

			ActiveP4Operations.Remove(DeleteShelvedOp);
			OnDeleteComplete.ExecuteIfBound(DeleteShelvedOp, Result);
		}
	));
}

void FChangelistService::CreateShelvedFiles(const FSourceControlOperationComplete& OnCreateComplete)
{
	UE_LOG(LogSubmitToolP4, Log, TEXT("Creating shelved files for CL %s..."), *GetCLID());
	const TSharedRef<FShelve, ESPMode::ThreadSafe> CreateShelvedOp = ISourceControlOperation::Create<FShelve>();

	ActiveP4Operations.Add(CreateShelvedOp);

	CachedSCCProvider->Execute(CreateShelvedOp, ChangelistPtr, EConcurrency::Asynchronous, FSourceControlOperationComplete::CreateLambda(
		[this, OnCreateComplete](const FSourceControlOperationRef& CreateShelvedOp, ECommandResult::Type Result) {
			if(Result == ECommandResult::Failed)
			{
				UE_LOG(LogSubmitToolP4, Error, TEXT("CL %s create shelved operation failed:"), *GetCLID());

				PrintErrorMessages(CreateShelvedOp->GetResultInfo());
			}
			else if(Result == ECommandResult::Succeeded)
			{
				ShelvedFilesInCL = ChangelistState->GetShelvedFilesStates();
				ShelvedFilesDepotPaths.Reset(ShelvedFilesInCL.Num());

				TSharedPtr<ICacheDataService> CacheService = ServiceProvider->GetService<ICacheDataService>();

				if (CacheService.IsValid())
				{
					CacheService->SetLastShelfKnownUpToDate(GetCLID(), FDateTime::UtcNow());
				}
				bIsShelfReady = true;
				UE_LOG(LogSubmitToolP4, Log, TEXT("CL %s create shelved operation succeeded"), *GetCLID());
			}
			else if(Result == ECommandResult::Cancelled)
			{
				UE_LOG(LogSubmitToolP4, Warning, TEXT("CL %s create shelved operation cancelled."), *GetCLID());
			}

			ActiveP4Operations.Remove(CreateShelvedOp);
			OnCreateComplete.ExecuteIfBound(CreateShelvedOp, Result);
		}
	));
}

void FChangelistService::UpdateShelvedFiles(TArray<FString> InFiles, TFunction<void(bool)> OnComplete)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FChangelistService::UpdateShelvedFiles);
	InFiles.Insert(TEXT("-f"), 0);
	InFiles.Insert(TEXT("-c"), 0);
	InFiles.Insert(CLID, 1);

	SourceControlService->RunCommand(TEXT("shelve"), InFiles, FOnSCCCommandCompleteNoRet::CreateLambda(
		[OnComplete, this](bool bSuccess, const FSCCRecordSet& InResultValues, const FSourceControlResultInfo& InResultsInfo)
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(FChangelistService::UpdateShelvedFiles_Result);
			UE::Tasks::Launch(UE_SOURCE_LOCATION, [OnComplete, bSuccess, this]() {
				TRACE_CPUPROFILER_EVENT_SCOPE(FChangelistService::UpdateShelvedFiles_ResultInnerTask);
				if (bSuccess)
				{
					TSharedPtr<ICacheDataService> CacheService = ServiceProvider->GetService<ICacheDataService>();

					if (CacheService.IsValid())
					{
						CacheService->SetLastShelfKnownUpToDate(GetCLID(), FDateTime::UtcNow());
					}
					UE_LOG(LogSubmitToolP4, Log, TEXT("CL %s shelved files have been updated"), *GetCLID());
					bIsShelfReady = true;
				}

				if(OnComplete != nullptr)
				{
					OnComplete(bSuccess);
				}
			}, LowLevelTasks::ETaskPriority::Normal, UE::Tasks::EExtendedTaskPriority::GameThreadNormalPri);			
		}));
}

bool FChangelistService::P4Tick(float DeltaTime)
{
	for(const TSharedRef<ISourceControlOperation>& operation : ActiveP4Operations)
	{
		UE_LOG(LogSubmitToolP4, Log, TEXT("%s operation still in progress: %s"), *operation->GetName().ToString(), *operation->GetInProgressString().ToString());
	}

	return true;
}


bool FChangelistService::IsP4OperationRunning(FName OperationName)
{
	if(OperationName == FName())
	{
		return ActiveP4Operations.Num() > 0 || SourceControlService->IsBusy();
	}

	for(const TSharedRef<ISourceControlOperation>& Operation : ActiveP4Operations)
	{
		if(Operation->GetName().IsEqual(OperationName, ENameCase::IgnoreCase))
		{
			return true;
		}
	}

	return false;
}

void FChangelistService::CancelP4Operations(FName OperationName)
{
	for(const TSharedRef<ISourceControlOperation>& Operation : ActiveP4Operations)
	{
		if(OperationName.IsNone() || Operation->GetName().IsEqual(OperationName, ENameCase::IgnoreCase))
		{
			if(CachedSCCProvider->CanCancelOperation(Operation))
			{
				CachedSCCProvider->CancelOperation(Operation);
				UE_LOG(LogSubmitToolP4, Warning, TEXT("P4 Operation %s cancelling requested"), *Operation->GetName().ToString())
			}
		}
	}
}

void FChangelistService::CreateCLFromDefaultCL()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FChangelistService::CreateCLFromDefaultCL);

	// If we try to open submit tool with the default cl: Update all CL Status -> create a new CL -> move files from default to the new CL -> regular flow
	UE_LOG(LogSubmitToolP4, Log, TEXT("Default changelist is not supported by Submit Tool, creating a new CL and moving files..."));

	TSharedRef<FUpdatePendingChangelistsStatus> UpdatePendingChangelistsOperation = ISourceControlOperation::Create<FUpdatePendingChangelistsStatus>();
	UpdatePendingChangelistsOperation->SetUpdateFilesStates(true);
	UpdatePendingChangelistsOperation->SetUpdateAllChangelists(true);

	ActiveP4Operations.Add(UpdatePendingChangelistsOperation);

	CachedSCCProvider->Execute(UpdatePendingChangelistsOperation, EConcurrency::Asynchronous, FSourceControlOperationComplete::CreateLambda(
		[this](const FSourceControlOperationRef& Operation, ECommandResult::Type Result) {
			TRACE_CPUPROFILER_EVENT_SCOPE(FChangelistService::CreateCLFromDefaultCL_Result);

			ActiveP4Operations.Remove(Operation);

			if(Result == ECommandResult::Failed)
			{
				UE_LOG(LogSubmitToolP4, Error, TEXT("Failed to fetch changelists from p4."));
				PrintErrorMessages(Operation->GetResultInfo());
			}
			else if(Result == ECommandResult::Succeeded)
			{

				TArray<FString> FilesInDefault;
				for(const FSourceControlChangelistPtr cl : CachedSCCProvider->GetChangelists(EStateCacheUsage::Use))
				{
					if(cl->IsDefault())
					{
						for(FSourceControlStateRef file : CachedSCCProvider->GetState(cl.ToSharedRef(), EStateCacheUsage::Use)->GetFilesStates())
						{
							FilesInDefault.Emplace(file->GetFilename());
						}
					}
				}

				TSharedRef<FNewChangelist, ESPMode::ThreadSafe> NewCLOp = ISourceControlOperation::Create<FNewChangelist>();

				FStringFormatNamedArguments FormatArgs = { 
					{ TEXT("FileCount") ,FilesInDefault.Num() }
				};

				NewCLOp->SetDescription(FText::FromString(FString::Format(*Parameters.NewChangelistMessage, FormatArgs)));

				ActiveP4Operations.Add(NewCLOp);

				CachedSCCProvider->Execute(NewCLOp, EConcurrency::Asynchronous, FSourceControlOperationComplete::CreateLambda(
					[this, FilesInDefault](const FSourceControlOperationRef& Operation, ECommandResult::Type Result) {
						ActiveP4Operations.Remove(Operation);

						if(Result == ECommandResult::Failed)
						{
							UE_LOG(LogSubmitToolP4, Error, TEXT("Failed to create new changelist from default"));
							PrintErrorMessages(Operation->GetResultInfo());
						}
						else if(Result == ECommandResult::Succeeded)
						{
							TSharedRef<FNewChangelist> NewCLOp = StaticCastSharedRef<FNewChangelist>(Operation);
							ChangelistPtr = NewCLOp->GetNewChangelist();
							ChangelistState = CachedSCCProvider->GetState(ChangelistPtr.ToSharedRef(), EStateCacheUsage::Use);

							OriginalDescription = ChangelistState->GetDescriptionText();
							CLDescription = ChangelistState->GetDescriptionText().ToString();


							TSharedRef<FMoveToChangelist> MoveOp = ISourceControlOperation::Create<FMoveToChangelist>();

							ActiveP4Operations.Add(MoveOp);
							CachedSCCProvider->Execute(MoveOp, ChangelistPtr, FilesInDefault, EConcurrency::Asynchronous, FSourceControlOperationComplete::CreateLambda(
								[this, FileCount = FilesInDefault.Num()](const FSourceControlOperationRef& Operation, ECommandResult::Type Result) {
									ActiveP4Operations.Remove(Operation);
									if(Result == ECommandResult::Failed)
									{
										UE_LOG(LogSubmitToolP4, Error, TEXT("Move files to CL failed"));
										PrintErrorMessages(Operation->GetResultInfo());
									}
									else if(Result == ECommandResult::Succeeded)
									{
										FilesInCL = ChangelistState->GetFilesStates();
										FilesDepotPaths.Reset(FilesInCL.Num());
										ShelvedFilesInCL = ChangelistState->GetShelvedFilesStates();
										ShelvedFilesDepotPaths.Reset(ShelvedFilesInCL.Num());
										CLID = ChangelistPtr->GetIdentifier();
										FConfiguration::AddOrUpdateEntry(TEXT("$(CL)"), GetCLID());

										UE_LOG(LogSubmitToolP4, Log, TEXT("Created CL %s and moved with %d files from the default CL."), *ChangelistPtr->GetIdentifier(), FileCount);
										UE_LOG(LogSubmitToolDebug, Log, TEXT("ChangeListService CLID Updated to %s"), *GetCLID());
										UE_LOG(LogSubmitToolDebug, Log, TEXT("Configuration updated value $(CL) to %s"), *GetCLID());

										CLReadyCallback.ExecuteIfBound(ChangelistState.IsValid());
									}
									else if(Result == ECommandResult::Cancelled)
									{
										UE_LOG(LogSubmitToolP4, Warning, TEXT("Move files to CL cancelled."), *GetCLID());
									}
								}));
						}
						else if(Result == ECommandResult::Cancelled)
						{
							UE_LOG(LogSubmitToolP4, Warning, TEXT("Create new CL was cancelled."), *GetCLID());
						}
					}
				));
			}
			else if(Result == ECommandResult::Cancelled)
			{
				UE_LOG(LogSubmitToolP4, Warning, TEXT("CL %s edit changelist operation cancelled."), *GetCLID());
			}
		}));
}

void FChangelistService::PrintFilesAndShelvedFiles() const
{
	if(FilesInCL.Num() > 0)
	{
		UE_LOG(LogSubmitToolP4Debug, Log, TEXT("Files in CL:"));
		for(const FSourceControlStateRef& File : FilesInCL)
		{
			UE_LOG(LogSubmitToolP4Debug, Log, TEXT("\t%s"), *File->GetFilename());
		}
	}

	if(ShelvedFilesInCL.Num() > 0)
	{
		UE_LOG(LogSubmitToolP4Debug, Log, TEXT("Shelved Files in CL:"));
		for(const FSourceControlStateRef& File : ShelvedFilesInCL)
		{
			UE_LOG(LogSubmitToolP4Debug, Log, TEXT("\t%s"), *File->GetFilename());
		}
	}
}

UE::Tasks::FTask FChangelistService::LaunchGetFilesDepotPaths()
{
	return SourceControlService->RunCommand(TEXT("opened"), { "-c", CLID }, FOnSCCCommandCompleteNoRet::CreateLambda(
		[this](bool bSuccess, const FSCCRecordSet& InResultValues, const FSourceControlResultInfo& InResultsInfo)
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(FChangelistService::LaunchGetFilesDepotPaths_Result);
			if(bSuccess)
			{
				for(const TMap<FString, FString>& Record : InResultValues)
				{
					if(Record.Contains(TEXT("depotFile")))
					{
						FilesDepotPaths.Add(Record[TEXT("depotFile")]);
					}
				}
			}
		}));
}

UE::Tasks::FTask FChangelistService::LaunchGetShelvedFilesDepotPaths()
{
	return SourceControlService->RunCommand(TEXT("describe"), { "-S", CLID }, FOnSCCCommandCompleteNoRet::CreateLambda(
	[this](bool bSuccess, const FSCCRecordSet& InResultValues, const FSourceControlResultInfo& InResultsInfo)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FChangelistService::LaunchGetShelvedFilesDepotPaths_Result);
		if(bSuccess)
		{
			for(const TMap<FString, FString>& Record : InResultValues)
			{
				int32 I = 0;
				FString PathsKey = FString::Printf(TEXT("depotFile%d"), I);
				while(Record.Contains(PathsKey))
				{
					ShelvedFilesDepotPaths.Add(Record[PathsKey]);
					++I;
					PathsKey = FString::Printf(TEXT("depotFile%d"), I);
				}
			}
		}
	}));
}

UE::Tasks::FTask FChangelistService::LaunchGetOpenFilesInChangelists()
{
	return SourceControlService->RunCommand(TEXT("opened"), {}, FOnSCCCommandCompleteNoRet::CreateLambda(
	[this](bool bSuccess, const FSCCRecordSet& InResultValues, const FSourceControlResultInfo& InResultsInfo)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FChangelistService::LaunchGetOpenFilesInChangelists_Result);
		if(bSuccess)
		{
			OpenFilesInChangelists.Reserve(InResultValues.Num());
			for(const TMap<FString, FString>& Record : InResultValues)
			{
				if (Record.Contains(TEXT("depotFile")) && Record.Contains(TEXT("change")))
				{
					OpenFilesInChangelists.Add(Record[TEXT("depotFile")], Record[TEXT("change")]);
				}
			}
		}
	}));
}

void FChangelistService::WaitForInitialP4RunTasks()
{
	if (InitialP4RunTasks.Num())
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FChangelistService::WaitForInitialP4RunTasks);
		UE::Tasks::Wait(InitialP4RunTasks);
		InitialP4RunTasks.Empty();
	}
}

const TArray<FString>& FChangelistService::GetFilesDepotPaths(bool bForce)
{
	check(IsInGameThread());
	WaitForInitialP4RunTasks();

	if (bForce || (FilesDepotPaths.IsEmpty() && !FilesInCL.IsEmpty()))
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FChangelistService::GetFilesDepotPaths);
		FilesDepotPaths.Reset();
		LaunchGetFilesDepotPaths().Wait();
	}

	return FilesDepotPaths;
}

const TArray<FString>& FChangelistService::GetShelvedFilesDepotPaths(bool bForce)
{
	check(IsInGameThread());
	WaitForInitialP4RunTasks();

	// Don't bother with the default CL
	if (CLID.Equals("default", ESearchCase::IgnoreCase))
	{
		return ShelvedFilesDepotPaths;
	}

	if (bForce || (ShelvedFilesDepotPaths.IsEmpty() && !ShelvedFilesInCL.IsEmpty()))
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FChangelistService::GetShelvedFilesDepotPaths);
		ShelvedFilesDepotPaths.Reset();
		LaunchGetShelvedFilesDepotPaths().Wait();
	}

	return ShelvedFilesDepotPaths;
}

const TMap<FString, FString>& FChangelistService::GetOpenFilesInChangelists(bool bForce)
{
	check(IsInGameThread());
	WaitForInitialP4RunTasks();

	if (bForce || OpenFilesInChangelists.IsEmpty())
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FChangelistService::GetOpenFilesInChangelists);
		OpenFilesInChangelists.Reset();
		LaunchGetOpenFilesInChangelists().Wait();
	}

	return OpenFilesInChangelists;
}

void FChangelistService::CheckShelfIsUpToDate(TFunction<void(bool, TArray<FString>)> OnComplete)
{
	check(OnComplete);
	TRACE_CPUPROFILER_EVENT_SCOPE(FChangelistService::CheckShelfIsUpToDate);

	TArray<FString> FilePathsOutOfDate;

	if (GetFilesDepotPaths() != GetShelvedFilesDepotPaths())
	{
		OnComplete(false, MoveTemp(FilePathsOutOfDate));
		return;
	}
	
	// If submit tool has ever known the shelf state for this CL, use that instead of running a full diff which might take too long.
	// This unfortunately will be incorrect in the cases that files were manually shelved in p4v and will do an unnecessary re-shelve but 
	// still better than paying for a diff every time just to avoid this edge case
	TSharedPtr<ICacheDataService> CacheService = ServiceProvider->GetService<ICacheDataService>();
	if (CacheService)
	{
		FDateTime LastShelf = CacheService->GetLastKnownShelfUpToDate(GetCLID());
		if (LastShelf != FDateTime::MinValue())
		{
			FFileManagerGeneric FileManager;
			for (const FSourceControlStateRef& File : FilesInCL)
			{
				FString Filename = File->GetFilename();
				FFileStatData FileModifiedDate = FileManager.GetStatData(*Filename);
				if (FileModifiedDate.bIsValid && FileModifiedDate.ModificationTime > LastShelf)
				{
					UE_LOG(LogSubmitToolDebug, Log, TEXT("Modified file: %s at %s, Last Shelve operation: %s"), *Filename, *FileModifiedDate.ModificationTime.ToString(), *LastShelf.ToString());
					FilePathsOutOfDate.Add(Filename);
				}
			}
			
			bIsShelfReady = FilePathsOutOfDate.Num() == 0;
			OnComplete(bIsShelfReady, MoveTemp(FilePathsOutOfDate));
			return;
		}
	}

	// Only do a real p4 diff if shelf state is unknown to submit tool 
	UE_LOG(LogSubmitToolP4, Log, TEXT("Checking Shelf diff with local files..."));
	TArray<FString> DiffArgs = GetFilesDepotPaths();
	for (FString& FilePath : DiffArgs)
	{
		FilePath.Appendf(TEXT("@=%s"), *CLID);
	}
	DiffArgs.Insert(TEXT("-ds"), 0);
	DiffArgs.Insert(TEXT("-Od"), 0);
	if (!DiffTask.IsValid() || DiffTask.IsCompleted())
	{
		DiffTask = SourceControlService->RunCommand(TEXT("diff"), DiffArgs, FOnSCCCommandCompleteNoRet::CreateLambda(
			[OnComplete, this](bool bSuccess, const FSCCRecordSet& InResultValues, const FSourceControlResultInfo& InResultsInfo)
			{
				TRACE_CPUPROFILER_EVENT_SCOPE(FChangelistService::CheckShelfIsUpToDate_DiffResult);

				TArray<FString> FilesWithChanges;
				if (bSuccess)
				{
					for (const TMap<FString, FString>& Record : InResultValues)
					{
						if (Record.Contains(TEXT("clientFile")))
						{
							FilesWithChanges.Add(Record[TEXT("clientFile")]);
						}
						else
						{
							const FString Base = TEXT("clientFile");
							size_t i = 0;
							FString PathsKey = FString::Printf(TEXT("%s%d"), *Base, i);
							while (Record.Contains(PathsKey))
							{
								FilesWithChanges.Add(Record[PathsKey]);
								++i;
								PathsKey = FString::Printf(TEXT("%s%d"), *Base, i);
							}
						}
					}
				}

				UE::Tasks::Launch(UE_SOURCE_LOCATION, [OnComplete, FilesWithChanges = MoveTemp(FilesWithChanges), this]() {
					bIsShelfReady = FilesWithChanges.Num() == 0;
					// If we've checked that there are no diffs, register it to avoid future diffs
					if (bIsShelfReady)
					{
						ServiceProvider->GetService<ICacheDataService>()->SetLastShelfKnownUpToDate(CLID, FDateTime::UtcNow());
					}

					OnComplete(bIsShelfReady, FilesWithChanges);
				}, LowLevelTasks::ETaskPriority::Normal, UE::Tasks::EExtendedTaskPriority::GameThreadNormalPri);
			}));
	}
}

void FChangelistService::EnsureShelfIsCurrent()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FChangelistService::EnsureShelfIsCurrent);

	bIsShelfReady = false;
	if (GetShelvedFilesDepotPaths().Num() != 0)
	{
		CheckShelfIsUpToDate([this](bool bIsUpToDate, TArray<FString> InFilesOutOfDate) {
			// if shelf is not up to date, we need to refresh it
			if (!bIsUpToDate)
			{

				EDialogFactoryResult DialogResult = EDialogFactoryResult::Confirm;
				if (!FSubmitToolUserPrefs::Get()->bAutoStompShelf)
				{
					const FText TextTitle = FText::FromString(TEXT("Shelf Refresh"));
					FText TextDescription;
					if (InFilesOutOfDate.IsEmpty())
					{
						TextDescription = FText::FromString(TEXT("Your shelf does not match your local files. Do you want to recreate your shelf with the local files in the CL?"));
					}
					else
					{
						TextDescription = FText::FromString(FString::Printf(TEXT("The following files are not up to date in the shelf. They need to be re-shelved:\n\n%s"), *FString::Join(InFilesOutOfDate, TEXT("\n"))));
					}

					DialogResult = FDialogFactory::ShowDialog(
						TextTitle, 
						TextDescription,
						TArray<FString>{ TEXT("Re-shelve files"), TEXT("Cancel")},
						FSubmitToolUtils::BuildUserPrefCheckboxUI(FSubmitToolUserPrefs::Get()->bAutoStompShelf, FText::FromString(TEXT("Always stomp a shelf when it doesn't match local state, don't ask again"))));
				}

				if (DialogResult == EDialogFactoryResult::Confirm)
				{
					// if we get an empty list, it means the whole shelf needs to be refreshed (it has different files)
					if (InFilesOutOfDate.IsEmpty())
					{
						UE_LOG(LogSubmitToolP4, Log, TEXT("Recreating shelf"));
						DeleteShelvedFiles(FSourceControlOperationComplete::CreateLambda([this](const FSourceControlOperationRef& Operation, ECommandResult::Type Result) {
							CreateShelvedFiles(FSourceControlOperationComplete());
							}));
					}
					else
					{
						// If we get a list of files out of date, we can just reshelve those instead
						UE_LOG(LogSubmitToolP4, Log, TEXT("Refreshing shelved files that are out of date:\n%s"), *FString::Join(InFilesOutOfDate, TEXT("\n")));
						UpdateShelvedFiles(InFilesOutOfDate);
					}
				}
			}});
			return;
	}
	else
	{
		EDialogFactoryResult DialogResult = EDialogFactoryResult::Confirm;
		if (!FSubmitToolUserPrefs::Get()->bAutoCreateShelf)
		{
			const FText TextTitle = FText::FromString(TEXT("Create Shelf"));
			const FText TextDescription = FText::FromString(TEXT("Submit tool needs a shelf. Do you want to create your shelf?"));
		
			DialogResult = FDialogFactory::ShowDialog(
				TextTitle, 
				TextDescription, 
				TArray<FString>{ TEXT("Create shelf"), TEXT("Cancel")}, 
				FSubmitToolUtils::BuildUserPrefCheckboxUI(FSubmitToolUserPrefs::Get()->bAutoCreateShelf, FText::FromString(TEXT("Always create a shelf when it's empty, don't ask again"))));
		}

		if (DialogResult == EDialogFactoryResult::Confirm)
		{
			UE_LOG(LogSubmitToolP4, Log, TEXT("Creating shelf"));
			CreateShelvedFiles(FSourceControlOperationComplete());
		}
	}
}
