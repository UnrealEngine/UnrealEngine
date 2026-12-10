// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ChangelistService.h"

#include "Logic/Services/Interfaces/IDialogService.h"
#include "Algo/Compare.h"
#include "Framework/Application/SlateApplication.h"
#include "Algo/Find.h"
#include "Configuration/Configuration.h"
#include "Logging/SubmitToolLog.h"
#include "Logic/Services/Interfaces/ICacheDataService.h"
#include "Logic/Services/Interfaces/ISTSourceControlService.h"
#include "Models/ModelInterface.h"
#include "Models/SubmitToolUserPrefs.h"
#include "HAL/FileManagerGeneric.h"
#include "Misc/Paths.h"
#include "Misc/SecureHash.h"
#include "CommandLine/CmdLineParameters.h"
#include "Utils/SubmitToolUtils.h"
#include "SubmitToolCoreUtils.h"

FChangelistService::FChangelistService(
	const FGeneralParameters& InParameters,
	const TSharedPtr<FSubmitToolServiceProvider> InServiceProvider,
	const FOnChangeListReadyDelegate& InCLReadyCallback,
	const FOnChangelistRefreshDelegate& InCLRefreshCallback) :
	Parameters(InParameters),
	CLReadyCallback(InCLReadyCallback),
	CLRefreshCallback(InCLRefreshCallback),
	TickHandle(FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateRaw(this, &FChangelistService::P4Tick))),
	ServiceProvider(InServiceProvider),
	SourceControlService(InServiceProvider->GetService<ISTSourceControlService>())
{
	FCmdLineParameters::Get().GetValue(FSubmitToolCmdLine::P4ChangeList, CLID);
	Init();
}

FChangelistService::~FChangelistService()
{
	FTSTicker::GetCoreTicker().RemoveTicker(TickHandle);
	OnCLDescriptionUpdated.Clear();
}

void FChangelistService::Init()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FChangelistService::Init);
	if (SourceControlService.IsValid())
	{
		if (!CLID.IsNumeric() && CLID.Equals(TEXT("default"), ESearchCase::IgnoreCase))
		{
			CreateCLFromDefaultCL();
		}
		else
		{
			FetchChangelistDataAsync();
		}
	}
	else
	{
		UE_LOGF(LogSubmitToolP4, Error, "Perforce Connection was invalid");
	}
}

void FChangelistService::FetchChangelistDataAsync()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FChangelistService::FetchChangelistDataAsync);
	UE_LOGF(LogSubmitToolP4Debug, Log, "Fetching changelist");

	// Wait for any already running tasks
	WaitForChangelistData();

	FSCCommandConfig AdditionalConfig;
	AdditionalConfig.bCanCancel = false;
	// First, launch two "opened" and "describe" commands in parallel
	OpenedTask = SourceControlService->RunCommand(TEXT("opened"), { }, AdditionalConfig);
	DescribeTask = SourceControlService->RunCommand(TEXT("describe"), { "-S", CLID }, AdditionalConfig);

	// Then, wait for both before running an additional "where" command which
	// is required to build a complete representation of the changelist state.
	ParseChangelistTask = UE::Tasks::Launch(UE_SOURCE_LOCATION, [this]
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FChangelistService::ParseChangelistTask);

		check(OpenedTask.IsCompleted());
		check(DescribeTask.IsCompleted());

		TSharedRef<FSCCommand> OpenedCmd = OpenedTask.GetResult();
		TSharedRef<FSCCommand> DescribeCmd = DescribeTask.GetResult();

		if (!OpenedCmd->bSuccess || !DescribeCmd->bSuccess)
		{
			return FChangelistData{};
		}

		// Do a first quick parse of the fetched data in order to
		// collect the set of open and shelved depot paths in the changelist.
		TSet<FString> DepotFiles;
		for (const TMap<FString, FString>& Record : OpenedCmd->Values)
		{
			const FString* DepotFile = Record.Find(TEXT("depotFile"));
			const FString* Change = Record.Find(TEXT("change"));
			if (DepotFile && Change && *Change == CLID)
			{
				DepotFiles.Add(*DepotFile);
			}
		}
		for (const TMap<FString, FString>& Record : DescribeCmd->Values)
		{
			int32 I = 0;
			while (const FString* DepotFile = Record.Find(FString::Printf(TEXT("depotFile%d"), I)))
			{
				DepotFiles.Add(*DepotFile);
				++I;
			}
		}
		
		// Run a sync "where" query inside this task using the collected depot paths to 
		// build a mapping to local filenames
		TMap<FString, FString> DepotFileToLocalFile;
		if (!RunWhereCommandSync(DepotFiles.Array(), DepotFileToLocalFile))
		{
			return FChangelistData{};
		}

		return FChangelistData::Parse(CLID, *DescribeCmd, *OpenedCmd, DepotFileToLocalFile);
	}, Prerequisites(OpenedTask, DescribeTask));

	// Last, launch a GT task to update the actual model data
	UpdateChangelistTask = UE::Tasks::Launch(UE_SOURCE_LOCATION, [this]
	{
		UE_LOGF(LogSubmitToolP4Debug, Log, "Fetch changelist operation succeeded.");

		if (Changelist.bIsValid)
		{
			UpdateCachedChangelistData();
		}
		else
		{
			CacheChangelistData();
		}
	}, ParseChangelistTask, LowLevelTasks::ETaskPriority::Normal, UE::Tasks::EExtendedTaskPriority::GameThreadNormalPri);
}

void FChangelistService::RevertUnchangedFiles(TFunction<void(const FSCCommand&)> OnComplete)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FChangelistService::RevertUnchangedFiles);
	UE_LOGF(LogSubmitToolP4, Log, "Reverting unchanged files from CL %ls...", *GetCLID());
	
	SourceControlService->RunCommand(TEXT("revert"), { TEXT("-a") , TEXT("-c"), GetCLID() }, FOnSCCCommandComplete::CreateLambda(
		[OnComplete, this](const FSCCommand& Cmd)
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(FChangelistService::RevertUnchangedFiles_Callback);
			if (Cmd.bSuccess)
			{
				UE_LOGF(LogSubmitToolP4, Log, "CL %ls Revert unchanged operation succeeded", *GetCLID());
			}
			else
			{
				UE_LOGF(LogSubmitToolP4, Error, "CL %ls Revert unchanged operation failed:", *GetCLID());
			}

			if (OnComplete.IsSet())
			{
				OnComplete(Cmd);
			}
		}
	));
}


void FChangelistService::UpdateP4CLDescriptionSynchronously()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FChangelistService::UpdateP4CLDescriptionSynchronously);
	if (!CLDescription.Equals(Changelist.Description))
	{
		UE_LOGF(LogSubmitToolP4Debug, Log, "Saving CL description %ls", *GetCLID());
		FSCCommand OutputCmd = SourceControlService->RunSyncCommand(TEXT("change"), { TEXT("-o"), GetCLID() });

		if (OutputCmd.bSuccess && OutputCmd.Values.Num() > 0)
		{
			FSCCommand ChangeCmd = FSCCommand(TEXT("change"), { TEXT("-i") });
			ChangeCmd.InputData = ParseP4ChangesOutput(OutputCmd.Values[0], CLDescription);
			SourceControlService->RunSyncCommand(ChangeCmd);

			if (ChangeCmd.bSuccess)
			{
				UE_LOGF(LogSubmitToolP4, Log, "CL %ls edit changelist operation succeeded.", *GetCLID());
				Changelist.Description = CLDescription;
			}
			else
			{
				UE_LOGF(LogSubmitToolP4, Error, "CL %ls edit changelist operation failed", *GetCLID());
			}
		}
	}
}

void FChangelistService::UpdateP4CLDescription()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FChangelistService::UpdateP4CLDescription);

	if (!CLDescription.Equals(Changelist.Description))
	{
		UE_LOGF(LogSubmitToolP4Debug, Log, "Saving CL description %ls", *GetCLID());
		
		SourceControlService->RunCommand(TEXT("change"), { TEXT("-o"), GetCLID() }, FOnSCCCommandComplete::CreateLambda([this](const FSCCommand& Cmd) {
			TRACE_CPUPROFILER_EVENT_SCOPE(FChangelistService::UpdateP4CLDescription_change_output_callback);
			if (Cmd.bSuccess && Cmd.Values.Num() > 0)
			{
				FSCCommand ChangeCmd = FSCCommand(TEXT("change"), { TEXT("-i") });
				ChangeCmd.InputData = ParseP4ChangesOutput(Cmd.Values[0], CLDescription);
				SourceControlService->RunCommand(MoveTemp(ChangeCmd), FOnSCCCommandComplete::CreateLambda([this](const FSCCommand& Cmd) {
					TRACE_CPUPROFILER_EVENT_SCOPE(FChangelistService::UpdateP4CLDescription_change_input_callback);
					if (Cmd.bSuccess)
					{
						UE_LOGF(LogSubmitToolP4, Log, "CL %ls edit changelist operation succeeded.", *GetCLID());
						Changelist.Description = CLDescription;
					}
					else
					{
						UE_LOGF(LogSubmitToolP4, Error, "CL %ls edit changelist operation failed", *GetCLID());
					}
				}));
			}
			else
			{
				UE_LOGF(LogSubmitToolP4, Error, "CL %ls edit changelist operation failed", *GetCLID());

			}
		}));		
	}
}

static ESCFileState GetLocalFileState(const FString& State)
{
	if (State == TEXT("edit"))
	{
		return ESCFileState::Edit;
	}
	if (State == TEXT("openforadd") || State == TEXT("move/add") || State == TEXT("add"))
	{
		return ESCFileState::Add;
	}
	if (State == TEXT("markfordelete") || State == TEXT("move/delete") || State == TEXT("delete"))
	{
		return ESCFileState::Delete;
	}
	if (State == TEXT("integrate") || State == TEXT("branch"))
	{
		return ESCFileState::Integrate;
	}

	// Unknown State
	ensureMsgf(false, TEXT("GetLocalFileState: Unknown perforce file state: '%s'"), *State);
	return ESCFileState::Unknown;
}

FChangelistData FChangelistData::Parse(
	const FString& CLID,
	const FSCCommand& DescribeCmd,
	const FSCCommand& OpenedCmd,
	const TMap<FString, FString>& DepotFileToLocalFile)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FChangelistData::ParseChangelistCommands);

	FChangelistData Out;

	if (!OpenedCmd.bSuccess || !DescribeCmd.bSuccess)
	{
		return Out;
	}

	bool bFoundDescription = false;

	// Opened files
	for (const TMap<FString, FString>& Record : OpenedCmd.Values)
	{
		const FString* DepotFile = Record.Find(TEXT("depotFile"));
		const FString* Change = Record.Find(TEXT("change"));
		const FString* Action = Record.Find(TEXT("action"));
		if (DepotFile && Change && Action)
		{
			if (*Change == CLID)
			{
				Out.Files.Add(MakeShared<FSCFile>(DepotFileToLocalFile.FindRef(*DepotFile), *DepotFile, GetLocalFileState(*Action), Record.FindRef(TEXT("type")), Record.FindRef(TEXT("movedFile"))));
			}
			Out.AllOpenFiles.Add(*DepotFile, *Change);
		}
	}

	// Describe => Shelved files
	for (const TMap<FString, FString>& Record : DescribeCmd.Values)
	{
		if (const FString* Description = Record.Find(TEXT("desc")))
		{
			Out.Description = *Description;
			bFoundDescription = true;
		}
		int32 I = 0;
		while (const FString* DepotFile = Record.Find(FString::Printf(TEXT("depotFile%d"), I)))
		{
			const FString* Action = Record.Find(FString::Printf(TEXT("action%d"), I));
			if (Action)
			{
				// describe -S carries the shelved digest for every action but delete, so this costs no extra query.
				Out.ShelvedFiles.Add(MakeShared<FSCFile>(DepotFileToLocalFile.FindRef(*DepotFile), *DepotFile, GetLocalFileState(*Action), Record.FindRef(FString::Printf(TEXT("type%d"), I)), FString(), Record.FindRef(FString::Printf(TEXT("digest%d"), I))));
			}
			++I;
		}
	}

	// Sort and compare open vs. shelved files
	Algo::StableSortBy(Out.Files, [](const FSCFileRef& File) { return File->GetDepotPath(); });
	Algo::StableSortBy(Out.ShelvedFiles, [](const FSCFileRef& File) { return File->GetDepotPath(); });
	Out.bIsShelfComplete = Algo::Compare(Out.Files, Out.ShelvedFiles,
		[](const FSCFileRef& A, const FSCFileRef& B)
		{
			return A->GetDepotPath().Equals(B->GetDepotPath(), ESearchCase::IgnoreCase) && A->GetState() == B->GetState();
		});
	
	// CL is considered valid if the describe command returned a description entry (which could still be empty)
	Out.bIsValid = bFoundDescription;

	return Out;
}

void FChangelistService::CacheChangelistData()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FChangelistService::CacheChangelistData);
	check(ParseChangelistTask.IsCompleted());
	Changelist = ParseChangelistTask.GetResult();
	if (Changelist.bIsValid)
	{
		CLDescription = Changelist.Description;
		PrintFilesAndShelvedFiles();
	}
	else
	{
		UE_LOGF(LogSubmitToolP4, Error, "Couldn't retrieve information for CL %ls", *CLID);
		FModelInterface::SetErrorState();
	}

	BroadcastReadyIsValid.Emplace(Changelist.bIsValid);
}

void FChangelistService::UpdateCachedChangelistData()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FChangelistService::UpdateCachedChangelistData);
	check(ParseChangelistTask.IsCompleted());
	FChangelistData NewChangelist = ParseChangelistTask.GetResult();

	// Comparing a partial fetch against the cache would report every file as changed and reset validation.
	if (!NewChangelist.bIsValid)
	{
		UE_LOGF(LogSubmitToolP4, Warning, "Couldn't refresh CL %ls from P4, keeping the previous changelist data.", *GetCLID());
		BroadcastRefreshChangeType.Emplace(ETaskArea::None);
		return;
	}

	ETaskArea ChangeType = ETaskArea::None;

	if (NewChangelist.Description.TrimEnd() != Changelist.Description.TrimEnd())
	{
		UE_LOGF(LogSubmitToolP4, Log, "CL %ls Description was updated outside of Submit Tool while it was still open, Description has been updated to match P4V.", *GetCLID());
		UE_LOGF(LogSubmitToolP4Debug, Log, "\n - Original Description '%ls'\n - Submit Tool Description '%ls'\n - New Description '%ls'",
			*Changelist.Description, *CLDescription, *NewChangelist.Description);

		CLDescription = NewChangelist.Description;
		ChangeType |= ETaskArea::Changelist;
	}

	bool bNewLocalFiles = !Algo::Compare(NewChangelist.Files, Changelist.Files,
		[](const FSCFileRef& A, const FSCFileRef& B)
		{
			return A->GetFilename().Equals(B->GetFilename(), ESearchCase::IgnoreCase) && A->GetState() == B->GetState();
		});

	if (bNewLocalFiles)
	{
		UE_LOGF(LogSubmitToolP4, Log, "CL %ls files were updated outside of Submit Tool while it was open, Validation state has been reset", *GetCLID());
		ChangeType |= ETaskArea::LocalFiles;
	}

	bool bNewShelf = !Algo::Compare(NewChangelist.ShelvedFiles, Changelist.ShelvedFiles,
		[](const FSCFileRef& A, const FSCFileRef& B)
		{
			return A->GetDepotPath().Equals(B->GetDepotPath(), ESearchCase::IgnoreCase) && A->GetState() == B->GetState();
		});

	if (bNewShelf)
	{
		UE_LOGF(LogSubmitToolP4, Log, "CL %ls shelved files were updated outside of Submit Tool while it was open, Validation state has been reset", *GetCLID());
		ChangeType |= ETaskArea::ShelvedFiles;
	}

	if (bNewLocalFiles || bNewShelf)
	{
		UE_LOGF(LogSubmitToolP4Debug, Log, "Current ST File info:");
		PrintFilesAndShelvedFiles();
	}

	Changelist = NewChangelist;

	if (bNewLocalFiles || bNewShelf)
	{
		UE_LOGF(LogSubmitToolP4Debug, Log, "New P4 File info:");
		PrintFilesAndShelvedFiles();
	}

	BroadcastRefreshChangeType.Emplace(ChangeType);
}

void FChangelistService::Submit(const FString& InDescriptionAddendum, TFunction<void(const FSCCommand&)> OnComplete)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FChangelistData::Submit);
	UE_LOGF(LogSubmitToolP4, Warning, "Submit in progress for CL: %ls. Please wait...", *GetCLID());

	FString FinalDescription = WriteToString<1024>(CLDescription, InDescriptionAddendum).ToString();

	FSCCommand SubmitCommand = FSCCommand(TEXT("submit"), { TEXT("-f"), TEXT("revertunchanged"),  TEXT("-i") });


	TArray<FString> DepotPathFiles;

	Algo::Transform(Changelist.Files, DepotPathFiles, [](const FSCFileRef& InFile) { return InFile->GetDepotPath(); });

	// -i needs each description line and each depot filepath to be prepended by \t
	FinalDescription.ReplaceInline(TEXT("\n"), TEXT("\n\t"));
	SubmitCommand.InputData = FString::Printf(TEXT("Change: %s\nDescription:\n\t%s\nFiles:\n\t%s"), *CLID, *FinalDescription, *FSubmitToolCoreUtils::StringBuilderJoin<2048>(DepotPathFiles, TEXT("\n\t")));

	SourceControlService->RunCommand(MoveTemp(SubmitCommand), FOnSCCCommandComplete::CreateLambda(
		[OnComplete, this](const FSCCommand& Cmd)
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(FChangelistData::Submit_callback);

			if (Cmd.bSuccess)
			{
				UE_LOGF(LogSubmitToolP4, Log, "Submit operation succeeded");
			}
			else if(Cmd.bDroppedConnection)
			{ 
				UE_LOGF(LogSubmitToolP4, Warning, "Submit operation cancelled.");
			}
			else
			{
				UE_LOGF(LogSubmitToolP4, Warning, "Submit operation failed.");
			}

			if (OnComplete.IsSet())
			{
				OnComplete(Cmd);
			}

		}));
}

void FChangelistService::DeleteShelvedFiles(TFunction<void(const FSCCommand&)> OnDeleteComplete)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FChangelistService::DeleteShelvedFiles);
	UE_LOGF(LogSubmitToolP4, Log, "Removing shelved files in CL %ls...", *GetCLID());

	SourceControlService->RunCommand(TEXT("shelve"), { TEXT("-d") , TEXT("-c"), GetCLID() }, FOnSCCCommandComplete::CreateLambda(
		[OnDeleteComplete, this](const FSCCommand& Cmd)
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(FChangelistService::DeleteShelvedFiles_callback);

			if (Cmd.bSuccess)
			{
				Changelist.ShelvedFiles.Reset();
				Changelist.bIsShelfComplete = false;
				bIsShelfReady = false;
				
				UE_LOGF(LogSubmitToolP4, Log, "CL %ls delete shelf operation succeeded", *GetCLID());
			}
			else if (Cmd.bDroppedConnection)
			{
				UE_LOGF(LogSubmitToolP4, Log, "CL %ls delete shelf operation cancelled", *GetCLID());
			}
			else
			{
				UE_LOGF(LogSubmitToolP4, Error, "CL %ls delete shelf operation failed:", *GetCLID());
			}

			if (OnDeleteComplete.IsSet())
			{
				OnDeleteComplete(Cmd);
			}
		}
	));
}

void FChangelistService::ReplaceShelvedFiles(TFunction<void(const FSCCommand&)> OnComplete)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FChangelistService::ReplaceShelvedFiles);

	// 'p4 shelve -r' rebuilds the shelf from the files open in the CL: with none open it empties the
	// shelf and then reports it had nothing to shelve, so the shelf is the only copy of the change.
	if (Changelist.Files.IsEmpty())
	{
		UE_LOGF(LogSubmitToolP4, Error, "CL %ls has no open files, not replacing its shelf", *GetCLID());

		if (OnComplete.IsSet())
		{
			OnComplete(FSCCommand());
		}
		return;
	}

	UE_LOGF(LogSubmitToolP4, Log, "Replacing shelved files in CL %ls...", *GetCLID());

	SourceControlService->RunCommand(TEXT("shelve"), { TEXT("-r") , TEXT("-c"), GetCLID() }, FOnSCCCommandComplete::CreateLambda(
		[OnComplete, this](const FSCCommand& Cmd)
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(FChangelistService::ReplaceShelvedFiles_callback);

			if (Cmd.bSuccess)
			{
				UE_LOGF(LogSubmitToolP4, Log, "CL %ls replace shelf operation succeeded", *GetCLID());
				Changelist.ShelvedFiles = ParseShelvedFilesFromP4(Cmd);

				TSharedPtr<ICacheDataService> CacheService = ServiceProvider.Pin()->GetService<ICacheDataService>();

				if (CacheService.IsValid())
				{
					CacheService->SetLastShelfKnownUpToDate(GetCLID(), FDateTime::UtcNow());
				}

				Changelist.bIsShelfComplete = true;
				bIsShelfReady = true;
			}
			else if (Cmd.bDroppedConnection)
			{
				UE_LOGF(LogSubmitToolP4, Log, "CL %ls replace shelf operation cancelled", *GetCLID());
			}
			else
			{
				UE_LOGF(LogSubmitToolP4, Error, "CL %ls replace shelf operation failed", *GetCLID());
			}

			if (OnComplete.IsSet())
			{
				OnComplete(Cmd);
			}
		}
	));
}

void FChangelistService::CreateShelvedFiles(TFunction<void(const FSCCommand&)> OnComplete)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FChangelistService::CreateShelvedFiles);
	UE_LOGF(LogSubmitToolP4, Log, "Creating shelf for CL %ls...", *GetCLID());

	SourceControlService->RunCommand(TEXT("shelve"), { TEXT("-c"), GetCLID() }, FOnSCCCommandComplete::CreateLambda(
		[OnComplete, this](const FSCCommand& Cmd)
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(FChangelistService::CreateShelvedFiles_callback);

			if (Cmd.bSuccess)
			{
				UE_LOGF(LogSubmitToolP4, Log, "CL %ls create shelf operation succeeded", *GetCLID());
				Changelist.ShelvedFiles = ParseShelvedFilesFromP4(Cmd);

				TSharedPtr<ICacheDataService> CacheService = ServiceProvider.Pin()->GetService<ICacheDataService>();
				if (CacheService.IsValid())
				{
					CacheService->SetLastShelfKnownUpToDate(GetCLID(), FDateTime::UtcNow());
				}

				Changelist.bIsShelfComplete = true;
				bIsShelfReady = true;
			}
			else if (Cmd.bDroppedConnection)
			{
				UE_LOGF(LogSubmitToolP4, Log, "CL %ls create shelf operation cancelled", *GetCLID());
			}
			else
			{
				UE_LOGF(LogSubmitToolP4, Error, "CL %ls create shelf operation failed", *GetCLID());
			}

			if (OnComplete.IsSet())
			{
				OnComplete(Cmd);
			}
		}
	));
}

void FChangelistService::IncludeMoveCounterparts(TArray<FString>& InOutFiles) const
{
	if (InOutFiles.IsEmpty())
	{
		return;
	}

	auto NormalizeKey = [](const FString& In)
	{
		FString Key = In;
		FPaths::NormalizeFilename(Key);
		return Key.ToLower();
	};

	// Index this CL's files by depot path so a move counterpart resolves to a file actually open in
	// this changelist. Perforce keeps a move pair in a single CL ('p4 reopen' refuses to split one),
	// so the partner is expected here; if it isn't, add nothing rather than feed 'p4 shelve' a path
	// from another changelist.
	TMap<FString, FSCFileRef> DepotToFile;
	DepotToFile.Reserve(Changelist.Files.Num());
	for (const FSCFileRef& File : Changelist.Files)
	{
		DepotToFile.Add(NormalizeKey(File->GetDepotPath()), File);
	}

	TSet<FString> Selected;
	Selected.Reserve(InOutFiles.Num());
	for (const FString& File : InOutFiles)
	{
		Selected.Add(NormalizeKey(File));
	}

	// A move (move/add + move/delete) must be shelved as a pair, or 'p4 shelve -f' aborts the whole
	// command with "needs fromfile". The out-of-date subset only carries the move/add (the move/delete
	// has no local content to diff), so pull in the counterpart when a move half is present.
	for (const FSCFileRef& File : Changelist.Files)
	{
		if (!File->IsMove() || !Selected.Contains(NormalizeKey(File->GetFilename())))
		{
			continue;
		}

		if (const FSCFileRef* Counterpart = DepotToFile.Find(NormalizeKey(File->GetMovedFile())))
		{
			const FString& CounterpartPath = (*Counterpart)->GetDepotPath();
			if (!Selected.Contains(NormalizeKey(CounterpartPath)))
			{
				InOutFiles.Add(CounterpartPath);
				Selected.Add(NormalizeKey(CounterpartPath));
				UE_LOGF(LogSubmitToolP4, Log, "Including move counterpart [%ls] to keep the move pair intact during shelf refresh", *CounterpartPath);
			}
		}
	}
}

void FChangelistService::UpdateShelvedFiles(TArray<FString> InFiles, TFunction<void(const FSCCommand&)> OnComplete)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FChangelistService::UpdateShelvedFiles);
	IncludeMoveCounterparts(InFiles);
	InFiles.Insert(TEXT("-f"), 0);
	InFiles.Insert(TEXT("-c"), 0);
	InFiles.Insert(CLID, 1);

	SourceControlService->RunCommand(TEXT("shelve"), MoveTemp(InFiles), FOnSCCCommandComplete::CreateLambda(
		[OnComplete, this](const FSCCommand& Cmd)
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(FChangelistService::UpdateShelvedFiles_callback);

			if (Cmd.bSuccess)
			{
				TSharedPtr<ICacheDataService> CacheService = ServiceProvider.Pin()->GetService<ICacheDataService>();

				if (CacheService.IsValid())
				{
					CacheService->SetLastShelfKnownUpToDate(GetCLID(), FDateTime::UtcNow());
				}

				UE_LOGF(LogSubmitToolP4, Log, "CL %ls shelved files have been updated", *GetCLID());
				Changelist.bIsShelfComplete = true;
				bIsShelfReady = true;

				// p4 shelve reports no digest, so every stored value still describes the pre-reshelve shelf.
				for (const FSCFileRef& ShelvedFile : Changelist.ShelvedFiles)
				{
					ShelvedFile->ResetDigest();
				}
			}
			else if (Cmd.bDroppedConnection)
			{
				UE_LOGF(LogSubmitToolP4, Log, "Update shelf operation was cancelled");
			}
			else
			{
				UE_LOGF(LogSubmitToolP4, Error, "Update shelf operation failed");
			}

			if (OnComplete != nullptr)
			{
				OnComplete(Cmd);
			}
		}));
}

void FChangelistService::RefreshShelvedDigests(TFunction<void(bool)> OnComplete)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FChangelistService::RefreshShelvedDigests);

	const bool bAnyMissing = Changelist.ShelvedFiles.ContainsByPredicate(
		[](const FSCFileRef& InFile) { return !InFile->IsDeleted() && InFile->GetShelvedDigest().IsEmpty(); });

	if (!bAnyMissing)
	{
		if (OnComplete != nullptr)
		{
			OnComplete(true);
		}
		return;
	}

	FSCCommandConfig AdditionalConfig;
	AdditionalConfig.bSilentErrors = true;

	SourceControlService->RunCommand(TEXT("describe"), { TEXT("-S"), CLID }, FOnSCCCommandComplete::CreateLambda(
		[OnComplete, this](const FSCCommand& Cmd)
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(FChangelistService::RefreshShelvedDigests_callback);

			if (Cmd.bSuccess)
			{
				for (const FSCCRecord& Record : Cmd.Values)
				{
					// Driven by the digests present rather than by index, so deletes and gaps need no handling.
					for (const TPair<FString, FString>& Field : Record)
					{
						if (Field.Value.IsEmpty() || !Field.Key.StartsWith(TEXT("digest")))
						{
							continue;
						}

						const FString* DepotFile = Record.Find(FString(TEXT("depotFile")) + Field.Key.RightChop(6));
						if (DepotFile == nullptr)
						{
							continue;
						}

						FSCFileRef* FoundFile = Changelist.ShelvedFiles.FindByPredicate(
							[DepotFile](const FSCFileRef& InFileRef) { return InFileRef->GetDepotPath().Equals(*DepotFile, ESearchCase::IgnoreCase); });

						if (FoundFile != nullptr)
						{
							(*FoundFile)->UpdateShelvedDigest(Field.Value);
						}
					}
				}
			}
			else
			{
				UE_LOGF(LogSubmitToolP4, Warning, "CL %ls shelved digest refresh failed, the shelf stays unverified", *GetCLID());
			}

			if (OnComplete != nullptr)
			{
				OnComplete(Cmd.bSuccess);
			}
		}), AdditionalConfig);
}

bool FChangelistService::P4Tick(float DeltaTime)
{
	if (BroadcastReadyIsValid.IsSet())
	{
		CLReadyCallback.ExecuteIfBound(BroadcastReadyIsValid.GetValue());
		BroadcastReadyIsValid.Reset();
	}
	if (BroadcastRefreshChangeType.IsSet())
	{
		CLRefreshCallback.ExecuteIfBound(BroadcastRefreshChangeType.GetValue());
		BroadcastRefreshChangeType.Reset();
	}
	return true;
}

void FChangelistService::CancelP4Operations()
{
	UE_LOGF(LogSubmitToolP4, Warning, "P4 Operations cancel requested")
	SourceControlService->RequestCancel();
}

void FChangelistService::CreateCLFromDefaultCL()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FChangelistService::CreateCLFromDefaultCL);

	// If we try to open submit tool with the default cl: Update all CL Status -> create a new CL -> move files from default to the new CL -> regular flow
	UE_LOGF(LogSubmitToolP4, Log, "Default changelist is not supported by Submit Tool, creating a new CL and moving files...");
	SourceControlService->RunCommand(TEXT("change"), { TEXT("-o") }, FOnSCCCommandComplete::CreateLambda(
		[this](const FSCCommand& InCmd) {
			TRACE_CPUPROFILER_EVENT_SCOPE(FChangelistService::CreateCLFromDefaultCL_Change_Output);

			if (InCmd.bSuccess)
			{
				FSCCommand Command = FSCCommand(TEXT("change"), { TEXT("-i") });
				Command.InputData = ParseP4ChangesOutput(InCmd.Values[0], Parameters.NewChangelistMessage);

				SourceControlService->RunCommand(MoveTemp(Command), FOnSCCCommandComplete::CreateLambda(
					[this](const FSCCommand& InCmd) {
						TRACE_CPUPROFILER_EVENT_SCOPE(FChangelistService::CreateCLFromDefaultCL_Change_Input);
						if (InCmd.bSuccess)
						{
							for (const FText& Message : InCmd.Results.InfoMessages)
							{
								// Perforce message format is "Change XXXXXX created ..." it doesn't return it as a value so parse it from the message
								const FString StringMessage = Message.ToString();
								TStringBuilder<16> CLBuilder;
								for (int32 i = 7; i < StringMessage.Len() && StringMessage[i] != TCHAR(' '); ++i)
								{
									if (FChar::IsDigit(StringMessage[i]))
									{
										CLBuilder.AppendChar(StringMessage[i]);
									}
								}

								if (CLBuilder.Len() != 0)
								{
									CLID = CLBuilder.ToString();
									FConfiguration::AddOrUpdateEntry(TEXT("$(CL)"), GetCLID());
									UE_LOGF(LogSubmitToolP4, Log, "Created CL %ls from default.", *CLID);
								}
								else
								{
									UE_LOGF(LogSubmitToolP4Debug, Error, "Couldn't retrieve the created CL number.");
								}
							}

							FetchChangelistDataAsync();
						}
					}
				));
			}
		}
	));
}

void FChangelistService::PrintFilesAndShelvedFiles() const
{
	if (Changelist.Files.Num() > 0)
	{
		UE_LOGF(LogSubmitToolP4Debug, Log, "Files in CL:");
		for(const FSCFileRef& File : Changelist.Files)
		{
			UE_LOGF(LogSubmitToolP4Debug, Log, "\t%ls - %ls", *File->GetFilename(), *File->GetDepotPath());
		}
	}

	if (Changelist.ShelvedFiles.Num() > 0)
	{
		UE_LOGF(LogSubmitToolP4Debug, Log, "Shelved Files in CL:");
		for(const FSCFileRef& File : Changelist.ShelvedFiles)
		{
			UE_LOGF(LogSubmitToolP4Debug, Log, "\t%ls - %ls", *File->GetFilename(), *File->GetDepotPath());
		}
	}
}

TArray<FSCFileRef> FChangelistService::ParseShelvedFilesFromP4(const FSCCommand& InCmd)
{
	TArray<FSCFileRef> NewShelvedFiles;
	TArray<FString> WhereFiles;
	TMap<FString, ESCFileState> WhereStates;
	TMap<FString, FString> WhereTypes;
	for (const FSCCRecord& Record : InCmd.Values)
	{
		const FString* DepotFile = Record.Find(TEXT("depotFile"));
		const FString* Action = Record.Find(TEXT("action"));
		if (DepotFile && Action)
		{
			ESCFileState State = GetLocalFileState(*Action);
			const FString FileType = Record.FindRef(TEXT("type"));

			// Check if it was already in the shelf before
			FSCFileRef* FoundFile = Changelist.ShelvedFiles.FindByPredicate([&DepotFile](const FSCFileRef& InFileRef) { return InFileRef->GetDepotPath().Equals(*DepotFile, ESearchCase::IgnoreCase); });
			if (FoundFile != nullptr)
			{
				(*FoundFile)->UpdateState(State);
				if (!FileType.IsEmpty())
				{
					(*FoundFile)->UpdateFileType(FileType);
				}

				// p4 shelve reports no digest, so anything stored describes the shelf this call just replaced.
				(*FoundFile)->ResetDigest();

				NewShelvedFiles.Add(*FoundFile);
			}
			else
			{
				// Look into the local files to see if we know about locations for this one already
				FoundFile = Changelist.Files.FindByPredicate([&DepotFile](const FSCFileRef& InFileRef) { return InFileRef->GetDepotPath().Equals(*DepotFile, ESearchCase::IgnoreCase); });
				if (FoundFile != nullptr)
				{
					NewShelvedFiles.Add(MakeShared<FSCFile>((*FoundFile)->GetFilename(), *DepotFile, State, FileType.IsEmpty() ? (*FoundFile)->GetFileType() : FileType));
				}
				else
				{
					// Needs a p4 where to figure out the local filepath
					WhereFiles.Add(*DepotFile);
					WhereStates.Add(*DepotFile, State);
					WhereTypes.Add(*DepotFile, FileType);
				}
			}
		}
	}

	if (WhereFiles.Num() > 0)
	{
		TMap<FString, FString> WhereResults;
		RunWhereCommandSync(MoveTemp(WhereFiles), WhereResults);

		for (const TPair<FString, FString>& WhereEntry : WhereResults)
		{
			// p4 where keys its own output, so a path missing here is left out rather than given a fabricated state.
			const ESCFileState* State = WhereStates.Find(WhereEntry.Key);
			if (State == nullptr)
			{
				UE_LOGF(LogSubmitToolP4, Warning, "No shelved file state for %ls, leaving it out of the shelf list", *WhereEntry.Key);
				continue;
			}

			NewShelvedFiles.Add(MakeShared<FSCFile>(WhereEntry.Value, WhereEntry.Key, *State, WhereTypes.FindRef(WhereEntry.Key)));
		}
	}

	// Keep shelved files sorted by depot path to match the invariant established in FChangelistData::Parse,
	// so callers (e.g. the shelf-vs-local compare in FModelInterface) can rely on a consistent order.
	Algo::StableSortBy(NewShelvedFiles, [](const FSCFileRef& File) { return File->GetDepotPath(); });

	return NewShelvedFiles;
}

bool FChangelistService::RunWhereCommandSync(TArray<FString>&& InDepotPaths, TMap<FString, FString>& OutDepotFileToLocalFile)
{
	// An argument-less "p4 where" maps the client root instead of erroring, so an empty
	// input would come back with a record that doesn't correspond to any changelist file.
	if (InDepotPaths.IsEmpty())
	{
		return true;
	}

	FSCCommandConfig AdditionalConfig;
	AdditionalConfig.bCanCancel = false;
	FSCCommand WhereCmd = SourceControlService->RunSyncCommand(TEXT("where"), MoveTemp(InDepotPaths), AdditionalConfig);
	// Paths outside the client view come back as warnings, which fail the command but leave the other records usable.
	const bool bCommandUsable = WhereCmd.bSuccess || (!WhereCmd.bDroppedConnection && WhereCmd.Values.Num() > 0);
	if (!bCommandUsable)
	{
		return false;
	}

	for (const TMap<FString, FString>& Record : WhereCmd.Values)
	{
		const FString* DepotFile = Record.Find(TEXT("depotFile"));
		const FString* Path = Record.Find(TEXT("path"));
		if (DepotFile && Path)
		{
			OutDepotFileToLocalFile.Add(*DepotFile, *Path);
		}
	}

	return true;
}
void FChangelistService::WaitForChangelistData()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FChangelistService::WaitForChangelistData);
	UpdateChangelistTask.Wait();
	OpenedTask = {};
	DescribeTask = {};
	ParseChangelistTask = {};
	UpdateChangelistTask = {};
}

FString FChangelistService::ParseP4ChangesOutput(const FSCCRecord& InP4ChangeOutputRecords, const FString& InReplaceDescription)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FChangelistService::ParseP4ChangesOutput);

	TStringBuilder<1024> Buffer;
	for (const TPair<FString, FString>& RecordPair : InP4ChangeOutputRecords)
	{
		// Skip some fields that aren't required
		if (RecordPair.Key == TEXT("Date") ||
			RecordPair.Key == TEXT("Type") ||
			RecordPair.Key == TEXT("specFormatted") ||
			RecordPair.Key == TEXT("func"))
		{
			continue;
		}
		else if (RecordPair.Key == TEXT("extraTag0"))
		{
			// Changelists with shelved files will have additional tags which will be rejected in the edit
			break;
		}

		if (RecordPair.Key == TEXT("Description"))
		{
			// Description case: we will replace the current description by the new one provided
			Buffer.Append(TEXT("Description:\n"));
			{
				TArray<FString> DescLines;
				InReplaceDescription.ParseIntoArray(DescLines, TEXT("\n"), false);
				for (const FString& DescLine : DescLines)
				{
					Buffer.Append(TEXT("\t"));
					Buffer.Append(DescLine);
					Buffer.Append(TEXT("\n"));
				}
			}
			Buffer.Append(TEXT("\n"));
		}
		else if (RecordPair.Key.Contains(TEXT("Files")))
		{
			if (RecordPair.Key == TEXT("Files0"))
			{
				Buffer.Append(TEXT("Files:\n"));
			}

			Buffer.Append(TEXT("\t"));
			Buffer.Append(RecordPair.Value);
			Buffer.Append(TEXT("\n\n"));
		}
		else
		{
			// General case: just put back what is already present in the record
			Buffer.Append(RecordPair.Key);
			Buffer.Append(TEXT(":\t"));
			Buffer.Append(RecordPair.Value);
			Buffer.Append(TEXT("\n\n"));
		}
	}

	return Buffer.ToString();
}

void FChangelistService::CheckShelfIsUpToDate(TFunction<void(bool, TArray<FString>)> OnComplete)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FChangelistService::CheckShelfIsUpToDate);

	TArray<FString> FilePathsOutOfDate;

	if (!Changelist.bIsShelfComplete)
	{
		if(OnComplete)
		{
			OnComplete(false, MoveTemp(FilePathsOutOfDate));
		}
		return;
	}
	
	// If submit tool has ever known the shelf state for this CL, use that datetime and check if we know that local files have not changed since
	TSharedPtr<ICacheDataService> CacheService = ServiceProvider.Pin()->GetService<ICacheDataService>();
	if (CacheService)
	{
		FDateTime LastShelf = CacheService->GetLastKnownShelfUpToDate(GetCLID());
		if (LastShelf != FDateTime::MinValue())
		{
			FFileManagerGeneric FileManager;
			for (const FSCFileRef& File : Changelist.Files)
			{
				FString Filename = File->GetFilename();
				FFileStatData FileModifiedDate = FileManager.GetStatData(*Filename);
				if (FileModifiedDate.bIsValid && FileModifiedDate.ModificationTime > LastShelf)
				{
					UE_LOGF(LogSubmitToolDebug, Log, "Modified file: %ls at %ls, Last Shelve operation: %ls", *Filename, *FileModifiedDate.ModificationTime.ToString(), *LastShelf.ToString());
					FilePathsOutOfDate.Add(Filename);
				}
			}
			
			// If local files have not changed, we can early out without running p4 diff
			if (FilePathsOutOfDate.Num() == 0)
			{
				bIsShelfReady = true;

				if (OnComplete)
				{
					OnComplete(bIsShelfReady, MoveTemp(FilePathsOutOfDate));
				}
				return;
			}
		}
	}

	// Add this complete callback so that stacked diff checks all receive complete signal when finished
	if (OnComplete)
	{
		PendingShelfCheckCallbacks.Add(MoveTemp(OnComplete));
	}

	if (!bDiffTaskRunning)
	{
		bDiffTaskRunning = true;
		UE_LOGF(LogSubmitToolP4Debug, Log, "Checking Shelf diff with local files...");

		// Binary compares from the shelved digest and transfers no content. Other types need the content diff.
		TArray<FSCFileRef> DigestFiles;
		TArray<FString> DigestArgs;
		TArray<FString> DiffArgs;
		DiffArgs.Reserve(GetFilesInCL().Num());
		for (const FSCFileRef& File : GetFilesInCL())
		{
			if (File->IsDeleted())
			{
				continue;
			}

			if (File->CanCompareLocalMD5())
			{
				DigestFiles.Add(File);
				DigestArgs.Emplace(File->GetDepotPath() + TEXT("@=") + CLID);
			}
			else
			{
				DiffArgs.Emplace(File->GetDepotPath() + TEXT("@=") + CLID);
			}
		}

		bShelfCheckFailed = false;
		ShelfCheckFilesWithChanges.Reset();
		PendingShelfQueries = (DigestArgs.Num() > 0 ? 1 : 0) + (DiffArgs.Num() > 0 ? 1 : 0);

		if (PendingShelfQueries == 0)
		{
			// Cannot fall through: p4 diff with no paths widens to every open file in the workspace.
			PendingShelfQueries = 1;
			CompleteShelfQuery(true, TArray<FString>());
			return;
		}

		FSCCommandConfig AdditionalConfig;
		AdditionalConfig.bSilentErrors = true;

		if (DigestArgs.Num() > 0)
		{
			DigestArgs.Insert(TEXT("-Ol"), 0);
			UE::Tasks::TTask<TSharedRef<FSCCommand>> DigestTask = SourceControlService->RunCommand(TEXT("fstat"), MoveTemp(DigestArgs), AdditionalConfig);

			// Hash on a task thread: RunCommand's completion delegate runs on the game thread and would stall the UI.
			// CLID by value so the hashing does not read it from the service.
			UE::Tasks::Launch(UE_SOURCE_LOCATION, [this, DigestTask, DigestFiles = MoveTemp(DigestFiles), CapturedCLID = CLID]() mutable
			{
				TRACE_CPUPROFILER_EVENT_SCOPE(FChangelistService::CheckShelfIsUpToDate_DigestCompare);

				const FSCCommand& Cmd = *DigestTask.GetResult();

				// @=CL resolves to the shelved revision for adds as well as edits, so these are the shelf's values, not the head ones
				TMap<FString, const FSCCRecord*> ShelfRecords;
				ShelfRecords.Reserve(Cmd.Values.Num());
				for (const FSCCRecord& Record : Cmd.Values)
				{
					if (const FString* DepotFile = Record.Find(TEXT("depotFile")))
					{
						ShelfRecords.Add(DepotFile->ToLower(), &Record);
					}
				}

				TArray<FString> FilesWithChanges;
				bool bHasUnresolvedPath = false;
				for (const FSCFileRef& File : DigestFiles)
				{
					const FSCCRecord* const* FoundRecord = ShelfRecords.Find(File->GetDepotPath().ToLower());
					const FSCCRecord* ShelfRecord = FoundRecord != nullptr ? *FoundRecord : nullptr;

					// p4's own clientFile, because EnsureShelfIsCurrent feeds this list straight back into p4 shelve.
					FString ReportPath = ShelfRecord != nullptr ? ShelfRecord->FindRef(TEXT("clientFile")) : FString();
					if (ReportPath.IsEmpty())
					{
						ReportPath = File->GetFilename();
						FPaths::MakePlatformFilename(ReportPath);
					}

					// Unnameable in a reshelve, so fail the check rather than pass an empty argument to p4 shelve.
					if (ReportPath.IsEmpty())
					{
						UE_LOGF(LogSubmitToolP4, Warning, "No local path for %ls, can't verify it against the shelf", *File->GetDepotPath());
						bHasUnresolvedPath = true;
						continue;
					}

					const FString* ShelfDigest = ShelfRecord != nullptr ? ShelfRecord->Find(TEXT("digest")) : nullptr;
					if (ShelfDigest == nullptr)
					{
						UE_LOGF(LogSubmitToolP4Debug, Log, "No shelved digest for %ls, treating it as out of date", *File->GetDepotPath());
						FilesWithChanges.Add(MoveTemp(ReportPath));
						continue;
					}

					// ReportPath, not GetFilename(): fstat's clientFile resolves files that p4 where did not.
					const int64 LocalSize = IFileManager::Get().FileSize(*ReportPath);
					if (LocalSize < 0)
					{
						UE_LOGF(LogSubmitToolP4, Warning, "Couldn't read local file %ls to compare it with the shelf, treating it as out of date", *ReportPath);
						FilesWithChanges.Add(MoveTemp(ReportPath));
						continue;
					}

					// Reject on size before paying for the hash. A matching size proves nothing, so it still has to fall through
					const FString* ShelfSize = ShelfRecord->Find(TEXT("fileSize"));
					if (ShelfSize != nullptr && LocalSize != FCString::Atoi64(**ShelfSize))
					{
						UE_LOGF(LogSubmitToolP4Debug, Log, "Size mismatch against the shelved revision for %ls", *ReportPath);
						FilesWithChanges.Add(MoveTemp(ReportPath));
						continue;
					}

					// p4 reports digests as uppercase hex, LexToString is lowercase
					const FMD5Hash LocalHash = FMD5Hash::HashFile(*ReportPath);
					if (!LocalHash.IsValid() || !LexToString(LocalHash).ToUpper().Equals(*ShelfDigest, ESearchCase::CaseSensitive))
					{
						UE_LOGF(LogSubmitToolP4Debug, Log, "%ls does not match the shelved revision", *ReportPath);
						FilesWithChanges.Add(MoveTemp(ReportPath));
					}
				}

				// Per-path errors still return other records; a cancel or whole-command failure returns none.
				const bool bCommandUsable = Cmd.bSuccess || (!Cmd.bDroppedConnection && ShelfRecords.Num() > 0);
				if (!bCommandUsable && !Cmd.bDroppedConnection)
				{
					UE_LOGF(LogSubmitToolP4, Warning, "CL %ls shelf digest query failed, treating the shelf as out of date", *CapturedCLID);
				}

				const bool bQuerySucceeded = !bHasUnresolvedPath && bCommandUsable;

				UE::Tasks::Launch(UE_SOURCE_LOCATION, [this, WeakProvider = ServiceProvider, bQuerySucceeded, FilesWithChanges = MoveTemp(FilesWithChanges)]() mutable
				{
					if (!WeakProvider.IsValid())
					{
						return;
					}

					CompleteShelfQuery(bQuerySucceeded, MoveTemp(FilesWithChanges));
				}, LowLevelTasks::ETaskPriority::Normal, UE::Tasks::EExtendedTaskPriority::GameThreadNormalPri);
			}, DigestTask);
		}

		if (DiffArgs.Num() > 0)
		{
			DiffArgs.Insert(TEXT("-ds"), 0);
			DiffArgs.Insert(TEXT("-Od"), 0);
			SourceControlService->RunCommand(TEXT("diff"), MoveTemp(DiffArgs), FOnSCCCommandComplete::CreateLambda(
				[this](const FSCCommand& Cmd)
				{
					TRACE_CPUPROFILER_EVENT_SCOPE(FChangelistService::CheckShelfIsUpToDate_DiffResult);

					TArray<FString> FilesWithChanges;
					if (Cmd.bSuccess)
					{
						for (const TMap<FString, FString>& Record : Cmd.Values)
						{
							if (Record.Contains(TEXT("clientFile")))
							{
								FilesWithChanges.Add(Record[TEXT("clientFile")]);
							}
							else
							{
								const FString Base = TEXT("clientFile");
								size_t i = 0;
								FString PathsKey = FString::Printf(TEXT("%s%zu"), *Base, i);
								while (Record.Contains(PathsKey))
								{
									FilesWithChanges.Add(Record[PathsKey]);
									++i;
									PathsKey = FString::Printf(TEXT("%s%zu"), *Base, i);
								}
							}
						}
					}
					else if (!Cmd.bDroppedConnection)
					{
						UE_LOGF(LogSubmitToolP4, Warning, "CL %ls shelf content diff failed, treating the shelf as out of date", *GetCLID());
					}

					CompleteShelfQuery(Cmd.bSuccess, MoveTemp(FilesWithChanges));
				}), AdditionalConfig);
		}
	}
}

void FChangelistService::CompleteShelfQuery(bool bQuerySucceeded, TArray<FString>&& InFilesWithChanges)
{
	check(IsInGameThread());
	check(PendingShelfQueries > 0);

	if (!bQuerySucceeded)
	{
		bShelfCheckFailed = true;
	}

	ShelfCheckFilesWithChanges.Append(MoveTemp(InFilesWithChanges));

	if (--PendingShelfQueries > 0)
	{
		return;
	}

	bIsShelfReady = !bShelfCheckFailed && ShelfCheckFilesWithChanges.Num() == 0;
	// If we've checked that there are no diffs, register it to avoid future diffs
	if (bIsShelfReady)
	{
		TSharedPtr<ICacheDataService> CacheService = ServiceProvider.Pin()->GetService<ICacheDataService>();
		if (CacheService.IsValid())
		{
			CacheService->SetLastShelfKnownUpToDate(CLID, FDateTime::UtcNow());
		}
	}
	const bool bReady = bIsShelfReady;
	// Intentional: an empty list makes EnsureShelfIsCurrent recreate the shelf, the safe answer when it was not verified.
	const TArray<FString> FilesWithChanges = bShelfCheckFailed ? TArray<FString>() : MoveTemp(ShelfCheckFilesWithChanges);
	ShelfCheckFilesWithChanges.Reset();
	bShelfCheckFailed = false;

	// Clear and reset Callbacks so that future diff checks are a fresh state
	TArray<TFunction<void(bool, TArray<FString>)>> Callbacks = MoveTemp(PendingShelfCheckCallbacks);
	PendingShelfCheckCallbacks.Reset();
	bDiffTaskRunning = false;

	for (const TFunction<void(bool, TArray<FString>)>& Callback : Callbacks)
	{
		Callback(bReady, FilesWithChanges);
	}
}

/** Headless consent to shelve: the saved preference, else the "Shelve changes" question, which a -request-input run reports. */
static bool ConfirmHeadlessShelve(const TSharedPtr<FSubmitToolServiceProvider>& InProvider, const FString& InCLID, const FString& InAction)
{
	const FSubmitToolUserPrefs* Prefs = FSubmitToolUserPrefs::Get();
	if (Prefs != nullptr && Prefs->bAutoStompShelf)
	{
		UE_LOGF(LogSubmitTool, Display, "Shelving CL %ls: the user allowed shelving without asking.", *InCLID);
		return true;
	}

	const TSharedPtr<IDialogService> DialogService = InProvider.IsValid() ? InProvider->GetService<IDialogService>() : nullptr;
	if (!DialogService.IsValid())
	{
		UE_LOGF(LogSubmitTool, Warning, "Not shelving CL %ls: there is no way to ask whether to shelve it.", *InCLID);
		return false;
	}

	const FText Message = FText::FromString(FString::Printf(TEXT("SubmitTool needs to %s. Shelve it?"), *InAction));
	return DialogService->ShowDialog(FText::FromString(TEXT("Shelve changes")), Message, TArray<FString>{ TEXT("Shelve"), TEXT("Don't shelve") }) == EDialogFactoryResult::FirstButton;
}

void FChangelistService::EnsureShelfIsCurrent(TFunction<void(bool)> OnShelfReady)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FChangelistService::EnsureShelfIsCurrent);

	bIsShelfReady = false;

	if (Changelist.Files.IsEmpty())
	{
		if (HasShelvedFiles())
		{
			UE_LOGF(LogSubmitToolP4, Warning, "CL %ls has no open files, using its existing shelf as-is", *GetCLID());
			bIsShelfReady = true;
		}
		else
		{
			UE_LOGF(LogSubmitToolP4, Error, "CL %ls has no open files and no shelved files, there is nothing to shelve", *GetCLID());
		}

		if (OnShelfReady)
		{
			OnShelfReady(bIsShelfReady);
		}
		return;
	}

	if (HasShelvedFiles())
	{
		CheckShelfIsUpToDate([this, OnShelfReady](bool bIsUpToDate, TArray<FString> InFilesOutOfDate) {
			// if shelf is not up to date, we need to refresh it
			if (!bIsUpToDate)
			{
				EDialogFactoryResult DialogResult = EDialogFactoryResult::Confirm;
				if (!FSlateApplication::IsInitialized())
				{
					// Headless has no checkbox dialog; the consent comes from the preference or the plain question.
					UE_LOGF(LogSubmitTool, Display, "Shelf for CL %ls is out of date.", *CLID);
					// An empty list rebuilds the whole shelf from the open files.
					const FString Action = InFilesOutOfDate.IsEmpty()
						? FString::Printf(TEXT("rebuild the shelf of CL %s from the files open in it, which removes any file only the shelf holds"), *CLID)
						: FString::Printf(TEXT("re-shelve the files of CL %s that differ from its shelf (%s)"), *CLID, *FString::Join(InFilesOutOfDate, TEXT(", ")));
					DialogResult = ConfirmHeadlessShelve(ServiceProvider.Pin(), CLID, Action) ? EDialogFactoryResult::Confirm : EDialogFactoryResult::Cancel;
				}
				else if (!FSubmitToolUserPrefs::Get()->bAutoStompShelf)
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

					DialogResult = ServiceProvider.Pin()->GetService<IDialogService>()->ShowDialog(
						TextTitle,
						TextDescription,
						TArray<FString>{ TEXT("Re-shelve files"), TEXT("I will reshelve in P4V")},
						FSubmitToolUtils::BuildUserPrefCheckboxUI(FSubmitToolUserPrefs::Get()->bAutoStompShelf, FText::FromString(TEXT("Always stomp a shelf when it doesn't match local state, don't ask again"))));
				}

				if (DialogResult == EDialogFactoryResult::Confirm)
				{
					// Fire the continuation once the re-shelve completes, signalling whether it succeeded
					TFunction<void(const FSCCommand&)> OnReshelveComplete = [OnShelfReady](const FSCCommand& InCmd)
					{
						if (OnShelfReady)
						{
							OnShelfReady(InCmd.bSuccess);
						}
					};

					// if we get an empty list, it means the whole shelf needs to be refreshed (it has different files)
					if (InFilesOutOfDate.IsEmpty())
					{
						UE_LOGF(LogSubmitToolP4, Log, "Recreating shelf");
						ReplaceShelvedFiles(OnReshelveComplete);
					}
					else
					{
						// If we get a list of files out of date, we can just reshelve those instead
						UE_LOGF(LogSubmitToolP4, Log, "Refreshing shelved files that are out of date:\n%ls", *FString::Join(InFilesOutOfDate, TEXT("\n")));
						UpdateShelvedFiles(InFilesOutOfDate, OnReshelveComplete);
					}
				}
				else if (OnShelfReady)
				{
					// User declined: the shelf still does not match the files open in the CL
					OnShelfReady(bIsShelfReady);
				}
			}
			else if (OnShelfReady)
			{
				// Shelf already matches local files, nothing to do
				OnShelfReady(true);
			}});
			return;
	}
	else
	{
		if (!FSlateApplication::IsInitialized() && !ConfirmHeadlessShelve(ServiceProvider.Pin(), CLID, FString::Printf(TEXT("create the shelf of CL %s for the validators that use it"), *CLID)))
		{
			UE_LOGF(LogSubmitToolP4, Warning, "CL %ls is not shelved: shelving was declined", *GetCLID());
			if (OnShelfReady)
			{
				OnShelfReady(false);
			}
			return;
		}

		UE_LOGF(LogSubmitToolP4, Log, "Creating shelf");
		CreateShelvedFiles([OnShelfReady](const FSCCommand& InCmd)
			{
				if (OnShelfReady)
				{
					OnShelfReady(InCmd.bSuccess);
				}
			});
	}
}
