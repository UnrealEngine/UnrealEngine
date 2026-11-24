// Copyright Epic Games, Inc. All Rights Reserved.

// Drives FModelInterface's Lore submit end to end with a fake LoreCore backend: the model reads the
// pending changes, validates, and StartSubmitProcess either refuses before the Submitting state or
// commits and pushes through the backend. Covers the refusal, success and push failure outcomes.

#if WITH_LOW_LEVEL_TESTS

#include "TestHarness.h"
#include "TestCommon/Expectations.h"

#include "LoreFakes.h"
#include "HAL/FileManager.h"
#include "Logging/LogScopedVerbosityOverride.h"
#include "Logging/SubmitToolLog.h"
#include "Lore/LoreAttributes.h"
#include "Lore/LoreChangelistService.h"
#include "Lore/SubmitToolLore.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Models/ModelInterface.h"
#include "Models/SubmitToolUserPrefs.h"
#include "Version/AppVersion.h"

#include <atomic>

namespace LoreSubmitModelTestHelpers
{
	const TCHAR* const HeadRevision = TEXT("1111111111111111111111111111111111111111111111111111111111111111");
	const TCHAR* const NewRevision = TEXT("2222222222222222222222222222222222222222222222222222222222222222");

	// What the fake backend answers, and what it was asked; shared with its task-thread calls.
	struct FBackendScript
	{
		FString BranchName = TEXT("user/feature-tests");
		// Branch metadata the official branch walk reports for the current branch.
		FString P4Stream;
		FString P4DepotPath;
		bool bMetadataRead = true;
		std::atomic<bool> bPushSucceeds = true;
		// Heads the status reports, and whether it lists the one pending file.
		FString LocalHead = HeadRevision;
		FString RemoteHead = HeadRevision;
		bool bHasPendingFile = true;
		bool bRemoteAhead = false;
		// A commit moves the local head to NewRevision and leaves nothing pending, as Lore does.
		bool bCommitUpdatesStatus = false;
		std::atomic<int32> StatusCalls = 0;
		std::atomic<int32> CommitCalls = 0;
		FCriticalSection Mutex;
		TArray<FString> CommittedFiles;
		FString CommittedMessage;
		FLoreCommitOptions LastOptions;
	};

	// Every line logged while in scope, from any thread.
	class FLogCapture : public FOutputDevice
	{
	public:
		FLogCapture() { GLog->AddOutputDevice(this); }
		virtual ~FLogCapture() override { GLog->RemoveOutputDevice(this); }

		virtual void Serialize(const TCHAR* InText, ELogVerbosity::Type InVerbosity, const FName& InCategory) override
		{
			FScopeLock Lock(&Mutex);
			Lines.Add(InText);
		}
		virtual bool CanBeUsedOnMultipleThreads() const override { return true; }
		virtual bool CanBeUsedOnAnyThread() const override { return true; }

		bool Contains(const TCHAR* InText)
		{
			// Lines from other threads reach the devices through the redirector's buffer.
			GLog->Flush();
			FScopeLock Lock(&Mutex);
			return Lines.ContainsByPredicate([InText](const FString& Line) { return Line.Contains(InText); });
		}

	private:
		FCriticalSection Mutex;
		TArray<FString> Lines;
	};

	TSharedRef<const FLoreChangelistBackend> MakeBackend(const TSharedRef<FBackendScript>& InScript)
	{
		TSharedRef<FLoreChangelistBackend> Backend = MakeShared<FLoreChangelistBackend>();
		Backend->ResolveOfficialBranch = [InScript](const FString&, const FLoreParameters&, const FLoreOfficialBranch*)
		{
			FLoreOfficialBranch Official;
			Official.bAttempted = true;
			if (!InScript->bMetadataRead)
			{
				// As the walk reports a failed metadata read: no current branch recorded.
				Official.Error = TEXT("could not read the branch metadata");
				return Official;
			}
			Official.CurrentBranch = InScript->BranchName;
			Official.CurrentP4Stream = InScript->P4Stream;
			Official.CurrentP4DepotPath = InScript->P4DepotPath;
			return Official;
		};
		Backend->QueryWorkingState = [InScript](const FString& InRootDir, const FLoreParameters&)
		{
			++InScript->StatusCalls;
			FScopeLock Lock(&InScript->Mutex);
			FLoreWorkingState State;
			State.bIsValid = true;
			State.BranchName = InScript->BranchName;
			State.BaseRevision = HeadRevision;
			State.Sync.bRemoteAnswered = true;
			State.Sync.bRemoteBranchExists = true;
			State.Sync.LocalHeadRevision = InScript->LocalHead;
			State.Sync.RemoteHeadRevision = InScript->RemoteHead;
			State.Sync.bLocalAhead = InScript->LocalHead != InScript->RemoteHead;
			State.Sync.bRemoteAhead = InScript->bRemoteAhead;
			if (InScript->bHasPendingFile)
			{
				const FString Path = FPaths::Combine(InRootDir, TEXT("Source"), TEXT("Changed.txt"));
				State.Files.Add(MakeShared<FSCFile, ESPMode::ThreadSafe>(Path, Path, ESCFileState::Edit, FString(), FString()));
			}
			return State;
		};
		// The workspace sits on the revision asked for, with its one file unchanged.
		Backend->QueryRevisionState = [InScript](const FString& InRootDir, const FString& InRevision, const FLoreParameters&)
		{
			FScopeLock Lock(&InScript->Mutex);
			FLoreWorkingState State;
			State.bIsValid = true;
			State.BranchName = InScript->BranchName;
			State.BaseRevision = InRevision;
			State.ParentRevision = InScript->RemoteHead;
			State.Description = TEXT("Revision title\n\nRevision body.");
			State.Sync.bRemoteAnswered = true;
			State.Sync.bRemoteBranchExists = true;
			State.Sync.LocalHeadRevision = InScript->LocalHead;
			State.Sync.RemoteHeadRevision = InScript->RemoteHead;
			State.Sync.bLocalAhead = InScript->LocalHead != InScript->RemoteHead;
			const FString Path = FPaths::Combine(InRootDir, TEXT("Source"), TEXT("Committed.txt"));
			State.Files.Add(MakeShared<FSCFile, ESPMode::ThreadSafe>(Path, Path, ESCFileState::Edit, FString(), FString()));
			return State;
		};
		Backend->CommitAndPush = [InScript](const FString&, const FString&, const FLoreParameters&, const TArray<FSCFileRef>& InFiles, const FString& InMessage, const FLoreCommitOptions& InOptions)
		{
			++InScript->CommitCalls;
			{
				FScopeLock Lock(&InScript->Mutex);
				for (const FSCFileRef& File : InFiles)
				{
					InScript->CommittedFiles.Add(File->GetFilename());
				}
				InScript->CommittedMessage = InMessage;
				InScript->LastOptions = InOptions;
			}
			FLoreSubmitResult Result;
			Result.bCommitted = true;
			Result.bPushed = InOptions.bPush && InScript->bPushSucceeds;
			Result.Revision = InOptions.bCommit ? FString(NewRevision) : InOptions.ExpectedHead;
			Result.RevisionNumber = InOptions.bCommit ? 7 : 0;
			if (InScript->bCommitUpdatesStatus)
			{
				FScopeLock Lock(&InScript->Mutex);
				if (InOptions.bCommit)
				{
					InScript->LocalHead = NewRevision;
					InScript->bHasPendingFile = false;
				}
				if (Result.bPushed)
				{
					InScript->RemoteHead = InScript->LocalHead;
				}
			}
			if (InOptions.bPush && !Result.bPushed)
			{
				Result.Failure = ELoreSubmitFailure::Push;
				Result.Errors.Add(TEXT("push: the remote branch moved"));
			}
			return Result;
		};
		return Backend;
	}

	struct FModelFixture
	{
		// InArgs come before the root and description arguments; InPrefSetup edits the user prefs the model
		// reads, InParameterSetup its parameters.
		explicit FModelFixture(const TSharedRef<FBackendScript>& InScript, const TCHAR* InArgs = TEXT("-validate -no-create-review"), TFunction<void(FSubmitToolUserPrefs&)> InPrefSetup = nullptr,
			TFunction<void(FSubmitToolParameters&)> InParameterSetup = nullptr)
			: Root(FPaths::Combine(FPlatformProcess::UserTempDir(), TEXT("SubmitToolLoreSubmitModelTest"), FGuid::NewGuid().ToString()))
		{
			FPaths::NormalizeDirectoryName(Root);
			FFileHelper::SaveStringToFile(TEXT("# test marker\n"), *FPaths::Combine(Root, TEXT(".lore"), TEXT("config.toml")));
			const FString DescriptionFile = FPaths::Combine(Root, TEXT("description.txt"));
			FFileHelper::SaveStringToFile(TEXT("Model test title\n\nModel test body.\n#rb none\n#jira none\n"), *DescriptionFile);

			// The submit completion reads the user prefs, which the app initializes before any model.
			UserPrefs = FSubmitToolUserPrefs::Initialize(FPaths::Combine(Root, TEXT("UserPrefs.ini")));
			if (InPrefSetup)
			{
				InPrefSetup(*UserPrefs);
			}
			FLoreChangelistService::SetBackendOverride(MakeBackend(InScript));
			FCommandLine::Set(*FString::Printf(TEXT("%s -root-dir=\"%s\" -description-file=\"%s\""), InArgs, *Root, *DescriptionFile));
			StateHandle = FModelInterface::OnStateChanged.AddLambda([this](const ESubmitToolAppState, const ESubmitToolAppState InTo) { States.Add(InTo); });

			FSubmitToolParameters Parameters;
			Parameters.LoreParameters.ReviewBaseBranch = TEXT("user/feature");
			if (InParameterSetup)
			{
				InParameterSetup(Parameters);
			}
			Model = MakeUnique<FModelInterface>(MoveTemp(Parameters), MakeShared<LoreTestFakes::FFakeSourceControlService>(FSubmitToolLore::ProviderName, InScript->BranchName));
		}

		~FModelFixture()
		{
			if (Model.IsValid())
			{
				CHECK_EQUALS(TEXT("model work drained before the deadline"), LoreTestFakes::DrainModel(*Model), true);
			}
			Model.Reset();
			FModelInterface::OnStateChanged.Remove(StateHandle);
			IFileManager::Get().DeleteDirectory(*Root, false, true);
		}

		// Waits for the pending changes and the validation that follows them.
		bool WaitUntilValidated()
		{
			return LoreTestFakes::PumpUntil([this]() { return FModelInterface::GetState() == ESubmitToolAppState::WaitingUserInput && Model->IsCLValid() && !Model->IsValidationRunning(); });
		}

		bool WaitUntilSubmitSettled()
		{
			return LoreTestFakes::PumpUntil([this]() { return !Model->IsLoreSubmitInFlight() && FModelInterface::GetState() != ESubmitToolAppState::Submitting; });
		}

		bool WaitUntilReady()
		{
			return LoreTestFakes::PumpUntil([this]() { return FModelInterface::GetState() == ESubmitToolAppState::WaitingUserInput && !Model->IsLoreRefreshInFlight(); });
		}

		const FLoreChangelistService& GetLoreChangelist() const
		{
			return static_cast<const FLoreChangelistService&>(*Model->GetServiceProvider()->GetService<IChangelistService>());
		}

		// Resets the process-wide state first and last; declared first so it outlives the model.
		LoreTestFakes::FScopedModelState ScopedState;
		FString Root;
		TArray<ESubmitToolAppState> States;
		FDelegateHandle StateHandle;
		TUniquePtr<FSubmitToolUserPrefs> UserPrefs;
		TUniquePtr<FModelInterface> Model;
	};
}

GROUP_TEST_CASE("LoreSubmitModel", "SubmitTool::Lore::Model::Submit commits and pushes the validated files", "[SubmitTool][Lore]")
{
	using namespace LoreSubmitModelTestHelpers;
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitTool, ELogVerbosity::NoLogging);
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitToolDebug, ELogVerbosity::NoLogging);
	TSharedRef<FBackendScript> Script = MakeShared<FBackendScript>();
	FModelFixture Fixture(Script);
	REQUIRE(Fixture.Model->IsLoreMode());
	REQUIRE(Fixture.WaitUntilValidated());
	CHECK_EQUALS(TEXT("pending changes read"), Script->StatusCalls.load() > 0, true);

	Fixture.Model->StartSubmitProcess(true);
	CHECK_EQUALS(TEXT("submit settled before the deadline"), Fixture.WaitUntilSubmitSettled(), true);

	CHECK_EQUALS(TEXT("one commit and push"), Script->CommitCalls.load(), 1);
	CHECK_EQUALS(TEXT("entered Submitting"), Fixture.States.Contains(ESubmitToolAppState::Submitting), true);
	CHECK_EQUALS(TEXT("finished"), FModelInterface::GetState() == ESubmitToolAppState::Finished, true);
	CHECK_EQUALS_SENSITIVE(TEXT("committed revision"), Fixture.Model->GetLoreCommittedRevision(), FString(NewRevision));
	CHECK_EQUALS(TEXT("nothing left unpushed"), Fixture.Model->GetLoreUnpushedRevision(), FString());
	FScopeLock Lock(&Script->Mutex);
	REQUIRE(Script->CommittedFiles.Num() == 1);
	CHECK_EQUALS(TEXT("the validated file is the committed file"), Script->CommittedFiles[0].EndsWith(TEXT("Source/Changed.txt"), ESearchCase::CaseSensitive), true);
	CHECK_EQUALS(TEXT("message is the description"), Script->CommittedMessage.StartsWith(TEXT("Model test title\n")), true);
}

GROUP_TEST_CASE("LoreSubmitModel", "SubmitTool::Lore::Model::A refused submit never commits and never enters Submitting", "[SubmitTool][Lore]")
{
	using namespace LoreSubmitModelTestHelpers;
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitTool, ELogVerbosity::NoLogging);
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitToolDebug, ELogVerbosity::NoLogging);
	TSharedRef<FBackendScript> Script = MakeShared<FBackendScript>();
	Script->bRemoteAhead = true;
	Script->RemoteHead = NewRevision;
	FModelFixture Fixture(Script);
	REQUIRE(Fixture.WaitUntilValidated());

	Fixture.Model->StartSubmitProcess(true);
	CHECK_EQUALS(TEXT("settled"), Fixture.WaitUntilSubmitSettled(), true);

	CHECK_EQUALS(TEXT("no commit"), Script->CommitCalls.load(), 0);
	CHECK_EQUALS(TEXT("never Submitting"), Fixture.States.Contains(ESubmitToolAppState::Submitting), false);
	CHECK_EQUALS(TEXT("still waiting for input"), FModelInterface::GetState() == ESubmitToolAppState::WaitingUserInput, true);
	CHECK_EQUALS(TEXT("no revision"), Fixture.Model->GetLoreCommittedRevision(), FString());
}

GROUP_TEST_CASE("LoreSubmitModel", "SubmitTool::Lore::Model::Any branch commits, whatever its name or metadata", "[SubmitTool][Lore]")
{
	using namespace LoreSubmitModelTestHelpers;
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitTool, ELogVerbosity::NoLogging);
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitToolDebug, ELogVerbosity::NoLogging);
	// Server-side branch protection decides whether the push lands; SubmitTool does not judge the branch.
	struct FBranchCase
	{
		const TCHAR* Branch;
		const TCHAR* P4Stream;
		bool bMetadataRead;
	};
	for (const FBranchCase& Case : { FBranchCase{ TEXT("main"), TEXT(""), true }, FBranchCase{ TEXT("Release-1.0"), TEXT(""), true },
		FBranchCase{ TEXT("other/feature"), TEXT(""), true }, FBranchCase{ TEXT("with/stream"), TEXT("//Depot/Main"), true },
		FBranchCase{ TEXT("metadata/unread"), TEXT(""), false } })
	{
		const TCHAR* Branch = Case.Branch;
		TSharedRef<FBackendScript> Script = MakeShared<FBackendScript>();
		Script->BranchName = Branch;
		Script->P4Stream = Case.P4Stream;
		Script->bMetadataRead = Case.bMetadataRead;
		FModelFixture Fixture(Script);
		REQUIRE(Fixture.WaitUntilValidated());

		Fixture.Model->StartSubmitProcess(true);
		CHECK_EQUALS(*FString::Printf(TEXT("%s: settled"), Branch), Fixture.WaitUntilSubmitSettled(), true);
		CHECK_EQUALS(*FString::Printf(TEXT("%s: one commit and push"), Branch), Script->CommitCalls.load(), 1);
		CHECK_EQUALS_SENSITIVE(*FString::Printf(TEXT("%s: committed revision"), Branch), Fixture.Model->GetLoreCommittedRevision(), FString(NewRevision));
	}
}

GROUP_TEST_CASE("LoreSubmitModel", "SubmitTool::Lore::Model::A failed push keeps the commit and does not finish", "[SubmitTool][Lore]")
{
	using namespace LoreSubmitModelTestHelpers;
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitTool, ELogVerbosity::NoLogging);
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitToolDebug, ELogVerbosity::NoLogging);
	TSharedRef<FBackendScript> Script = MakeShared<FBackendScript>();
	Script->bPushSucceeds = false;
	FModelFixture Fixture(Script);
	REQUIRE(Fixture.WaitUntilValidated());

	Fixture.Model->StartSubmitProcess(true);
	CHECK_EQUALS(TEXT("submit settled before the deadline"), Fixture.WaitUntilSubmitSettled(), true);

	CHECK_EQUALS(TEXT("one commit and push"), Script->CommitCalls.load(), 1);
	CHECK_EQUALS(TEXT("entered Submitting"), Fixture.States.Contains(ESubmitToolAppState::Submitting), true);
	CHECK_EQUALS(TEXT("not finished"), FModelInterface::GetState() == ESubmitToolAppState::Finished, false);
	CHECK_EQUALS_SENSITIVE(TEXT("committed revision kept"), Fixture.Model->GetLoreCommittedRevision(), FString(NewRevision));
	CHECK_EQUALS_SENSITIVE(TEXT("reported unpushed"), Fixture.Model->GetLoreUnpushedRevision(), FString(NewRevision));
	CHECK_EQUALS(TEXT("failed at the push"), Fixture.GetLoreChangelist().GetLastSubmitResult().Failure == ELoreSubmitFailure::Push, true);
}

GROUP_TEST_CASE("LoreSubmitModel", "SubmitTool::Lore::Model::The hint after a failed push names SubmitTool, not the lore CLI", "[SubmitTool][Lore]")
{
	using namespace LoreSubmitModelTestHelpers;
	// The test runner silences LogSubmitTool; the capture needs its errors.
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitTool, ELogVerbosity::Log);
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitToolDebug, ELogVerbosity::NoLogging);
	TSharedRef<FBackendScript> Script = MakeShared<FBackendScript>();
	Script->bPushSucceeds = false;
	FModelFixture Fixture(Script);
	REQUIRE(Fixture.WaitUntilValidated());

	FLogCapture Capture;
	Fixture.Model->StartSubmitProcess(true);
	CHECK_EQUALS(TEXT("submit settled before the deadline"), Fixture.WaitUntilSubmitSettled(), true);
	CHECK_EQUALS(TEXT("hint names -revision"), Capture.Contains(*FString::Printf(TEXT("-revision %s"), NewRevision)), true);
	CHECK_EQUALS(TEXT("no lore push hint"), Capture.Contains(TEXT("'lore push'")), false);
}

GROUP_TEST_CASE("LoreSubmitModel", "SubmitTool::Lore::Model::A headless submit pushes whatever the GUI choices saved", "[SubmitTool][Lore]")
{
	using namespace LoreSubmitModelTestHelpers;
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitTool, ELogVerbosity::NoLogging);
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitToolDebug, ELogVerbosity::NoLogging);
	TSharedRef<FBackendScript> Script = MakeShared<FBackendScript>();
	// No -no-create-review: the saved change request choice would apply if the prefs were read.
	FModelFixture Fixture(Script, TEXT("-validate"), [](FSubmitToolUserPrefs& InPrefs)
	{
		InPrefs.LorePushOnSubmit = ESubmitToolPrefChoice::Off;
		InPrefs.LoreCreateReviewOnSubmit = ESubmitToolPrefChoice::On;
	});
	REQUIRE(Fixture.WaitUntilValidated());
	CHECK_EQUALS(TEXT("push on"), Fixture.Model->GetLorePushOnSubmit(), true);
	CHECK_EQUALS(TEXT("change request from config"), Fixture.Model->GetLoreReviewChoice().Source == ELoreReviewChoiceSource::Config, true);
	CHECK_EQUALS(TEXT("config default off"), Fixture.Model->GetLoreReviewChoice().bCreateReview, false);

	Fixture.Model->StartSubmitProcess(true);
	CHECK_EQUALS(TEXT("submit settled before the deadline"), Fixture.WaitUntilSubmitSettled(), true);
	CHECK_EQUALS(TEXT("one commit"), Script->CommitCalls.load(), 1);
	FScopeLock Lock(&Script->Mutex);
	CHECK_EQUALS(TEXT("asked to push"), Script->LastOptions.bPush, true);
	CHECK_EQUALS(TEXT("finished"), FModelInterface::GetState() == ESubmitToolAppState::Finished, true);
	CHECK_EQUALS(TEXT("nothing left unpushed"), Fixture.Model->GetLoreUnpushedRevision(), FString());
}

GROUP_TEST_CASE("LoreSubmitModel", "SubmitTool::Lore::Model::-commit-only commits without pushing or a change request", "[SubmitTool][Lore]")
{
	using namespace LoreSubmitModelTestHelpers;
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitTool, ELogVerbosity::NoLogging);
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitToolDebug, ELogVerbosity::NoLogging);
	TSharedRef<FBackendScript> Script = MakeShared<FBackendScript>();
	FModelFixture Fixture(Script, TEXT("-validate -commit-only"));
	REQUIRE(Fixture.WaitUntilValidated());
	CHECK_EQUALS(TEXT("push off"), Fixture.Model->GetLorePushOnSubmit(), false);
	CHECK_EQUALS(TEXT("no change request"), Fixture.Model->GetLoreReviewChoice().bCreateReview, false);

	Fixture.Model->StartSubmitProcess(true);
	CHECK_EQUALS(TEXT("submit settled before the deadline"), Fixture.WaitUntilSubmitSettled(), true);
	CHECK_EQUALS(TEXT("one commit"), Script->CommitCalls.load(), 1);
	FScopeLock Lock(&Script->Mutex);
	CHECK_EQUALS(TEXT("not asked to push"), Script->LastOptions.bPush, false);
	CHECK_EQUALS(TEXT("finished"), FModelInterface::GetState() == ESubmitToolAppState::Finished, true);
	CHECK_EQUALS_SENSITIVE(TEXT("committed locally"), Fixture.Model->GetLoreUnpushedRevision(), FString(NewRevision));
}

GROUP_TEST_CASE("LoreSubmitModel", "SubmitTool::Lore::Model::A headless submit pushes earlier local revisions with its commit", "[SubmitTool][Lore]")
{
	using namespace LoreSubmitModelTestHelpers;
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitTool, ELogVerbosity::NoLogging);
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitToolDebug, ELogVerbosity::NoLogging);
	TSharedRef<FBackendScript> Script = MakeShared<FBackendScript>();
	Script->LocalHead = TEXT("3333333333333333333333333333333333333333333333333333333333333333");
	FModelFixture Fixture(Script);
	REQUIRE(Fixture.WaitUntilValidated());

	Fixture.Model->StartSubmitProcess(true);
	CHECK_EQUALS(TEXT("submit settled before the deadline"), Fixture.WaitUntilSubmitSettled(), true);
	CHECK_EQUALS(TEXT("one commit and push"), Script->CommitCalls.load(), 1);
	CHECK_EQUALS(TEXT("finished"), FModelInterface::GetState() == ESubmitToolAppState::Finished, true);
	CHECK_EQUALS(TEXT("earlier revisions reported"), Fixture.GetLoreChangelist().GetLastSubmitPushesEarlierRevisions(), true);
	CHECK_EQUALS_SENSITIVE(TEXT("remote head before the push"), Fixture.GetLoreChangelist().GetLastSubmitRemoteHead(), FString(HeadRevision));
}

GROUP_TEST_CASE("LoreSubmitModel", "SubmitTool::Lore::Model::-revision of the unpushed local head validates it and pushes it without a commit", "[SubmitTool][Lore]")
{
	using namespace LoreSubmitModelTestHelpers;
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitTool, ELogVerbosity::NoLogging);
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitToolDebug, ELogVerbosity::NoLogging);
	TSharedRef<FBackendScript> Script = MakeShared<FBackendScript>();
	Script->LocalHead = NewRevision;
	FModelFixture Fixture(Script, *FString::Printf(TEXT("-validate -no-create-review -revision=%s"), NewRevision));
	REQUIRE(Fixture.WaitUntilValidated());
	CHECK_EQUALS(TEXT("push-only"), Fixture.Model->IsLorePushOnly(), true);
	CHECK_EQUALS(TEXT("not the GUI push"), Fixture.Model->IsLorePushWithoutChanges(), false);

	Fixture.Model->StartSubmitProcess(true);
	CHECK_EQUALS(TEXT("submit settled before the deadline"), Fixture.WaitUntilSubmitSettled(), true);
	CHECK_EQUALS(TEXT("one push"), Script->CommitCalls.load(), 1);
	{
		FScopeLock Lock(&Script->Mutex);
		CHECK_EQUALS(TEXT("no commit"), Script->LastOptions.bCommit, false);
		CHECK_EQUALS(TEXT("push"), Script->LastOptions.bPush, true);
		CHECK_EQUALS_SENSITIVE(TEXT("expects the validated head"), Script->LastOptions.ExpectedHead, FString(NewRevision));
	}
	CHECK_EQUALS(TEXT("finished"), FModelInterface::GetState() == ESubmitToolAppState::Finished, true);
	CHECK_EQUALS(TEXT("pushed"), Fixture.GetLoreChangelist().GetLastSubmitResult().bPushed, true);
	CHECK_EQUALS_SENSITIVE(TEXT("pushed the head"), Fixture.GetLoreChangelist().GetLastSubmitResult().Revision, FString(NewRevision));
	// The fake revision's parent is the remote head: nothing else went out.
	CHECK_EQUALS(TEXT("no earlier revisions"), Fixture.GetLoreChangelist().GetLastSubmitPushesEarlierRevisions(), false);
	CHECK_EQUALS(TEXT("description is still the revision's message"), Fixture.Model->GetCLDescription().StartsWith(TEXT("Revision title\n\nRevision body.")), true);
}

GROUP_TEST_CASE("LoreSubmitModel", "SubmitTool::Lore::Model::-revision that is not the local head, or already pushed, is refused", "[SubmitTool][Lore]")
{
	using namespace LoreSubmitModelTestHelpers;
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitTool, ELogVerbosity::NoLogging);
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitToolDebug, ELogVerbosity::NoLogging);
	struct FCase
	{
		const TCHAR* Name;
		const TCHAR* LocalHead;
		const TCHAR* Refusal;
	};
	for (const FCase& Case : { FCase{ TEXT("not the head"), TEXT("3333333333333333333333333333333333333333333333333333333333333333"), TEXT("is not the local head") },
		FCase{ TEXT("already pushed"), HeadRevision, TEXT("nothing to push") } })
	{
		TSharedRef<FBackendScript> Script = MakeShared<FBackendScript>();
		Script->LocalHead = Case.LocalHead;
		const TCHAR* Revision = FCString::Strcmp(Case.LocalHead, HeadRevision) == 0 ? HeadRevision : NewRevision;
		FModelFixture Fixture(Script, *FString::Printf(TEXT("-validate -no-create-review -revision=%s"), Revision));
		REQUIRE(Fixture.WaitUntilValidated());

		Fixture.Model->StartSubmitProcess(true);
		CHECK_EQUALS(*FString::Printf(TEXT("%s: settled"), Case.Name), Fixture.WaitUntilSubmitSettled(), true);
		CHECK_EQUALS(*FString::Printf(TEXT("%s: nothing pushed"), Case.Name), Script->CommitCalls.load(), 0);
		CHECK_EQUALS(*FString::Printf(TEXT("%s: never Submitting"), Case.Name), Fixture.States.Contains(ESubmitToolAppState::Submitting), false);
		CHECK_MESSAGE(*FString::Printf(TEXT("%s: '%s'"), Case.Name, *Fixture.Model->GetLastLoreSubmitRefusal()), Fixture.Model->GetLastLoreSubmitRefusal().Contains(Case.Refusal));
	}
}

GROUP_TEST_CASE("LoreSubmitModel", "SubmitTool::Lore::Model::Headless with no pending files errors and names the -revision to push", "[SubmitTool][Lore]")
{
	using namespace LoreSubmitModelTestHelpers;
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitTool, ELogVerbosity::Log);
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitToolDebug, ELogVerbosity::NoLogging);
	TSharedRef<FBackendScript> Script = MakeShared<FBackendScript>();
	Script->LocalHead = NewRevision;
	Script->bHasPendingFile = false;
	FLogCapture Capture;
	FModelFixture Fixture(Script);
	REQUIRE(LoreTestFakes::PumpUntil([]() { return FModelInterface::GetState() == ESubmitToolAppState::Errored; }));
	CHECK_EQUALS(TEXT("no GUI push headless"), Fixture.Model->IsLorePushOnly(), false);
	CHECK_EQUALS(TEXT("names the -revision"), Capture.Contains(*FString::Printf(TEXT("-revision %s"), NewRevision)), true);
	CHECK_EQUALS(TEXT("nothing pushed"), Script->CommitCalls.load(), 0);
}

GROUP_TEST_CASE("LoreSubmitModel", "SubmitTool::Lore::Model::The GUI Push publishes local revisions when nothing is pending", "[SubmitTool][Lore]")
{
	using namespace LoreSubmitModelTestHelpers;
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitTool, ELogVerbosity::NoLogging);
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitToolDebug, ELogVerbosity::NoLogging);
	TSharedRef<FBackendScript> Script = MakeShared<FBackendScript>();
	Script->LocalHead = NewRevision;
	Script->bHasPendingFile = false;
	// No -validate: the GUI model, with -test-mode answering its dialogs.
	FModelFixture Fixture(Script, TEXT("-test-mode -no-create-review"), [](FSubmitToolUserPrefs& InPrefs) { InPrefs.LorePushOnSubmit = ESubmitToolPrefChoice::Off; });
	REQUIRE(Fixture.WaitUntilReady());
	CHECK_EQUALS(TEXT("GUI push offered"), Fixture.Model->IsLorePushWithoutChanges(), true);

	Fixture.Model->StartLorePush();
	CHECK_EQUALS(TEXT("settled"), Fixture.WaitUntilSubmitSettled(), true);
	CHECK_EQUALS(TEXT("one push"), Script->CommitCalls.load(), 1);
	{
		FScopeLock Lock(&Script->Mutex);
		CHECK_EQUALS(TEXT("no commit"), Script->LastOptions.bCommit, false);
		CHECK_EQUALS(TEXT("push despite the Commit mode"), Script->LastOptions.bPush, true);
		CHECK_EQUALS_SENSITIVE(TEXT("pushes the local head"), Script->LastOptions.ExpectedHead, FString(NewRevision));
	}
	CHECK_EQUALS(TEXT("finished"), FModelInterface::GetState() == ESubmitToolAppState::Finished, true);
	CHECK_EQUALS(TEXT("earlier revisions reported"), Fixture.GetLoreChangelist().GetLastSubmitPushesEarlierRevisions(), true);
}

GROUP_TEST_CASE("LoreSubmitModel", "SubmitTool::Lore::Model::After a commit whose push failed, the main button pushes that commit", "[SubmitTool][Lore]")
{
	using namespace LoreSubmitModelTestHelpers;
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitTool, ELogVerbosity::NoLogging);
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitToolDebug, ELogVerbosity::NoLogging);
	TSharedRef<FBackendScript> Script = MakeShared<FBackendScript>();
	Script->bPushSucceeds = false;
	Script->bCommitUpdatesStatus = true;
	// No -validate: the GUI model, with -test-mode answering its dialogs.
	FModelFixture Fixture(Script, TEXT("-test-mode -no-create-review"), [](FSubmitToolUserPrefs& InPrefs) { InPrefs.LorePushOnSubmit = ESubmitToolPrefChoice::On; });
	REQUIRE(Fixture.WaitUntilValidated());
	REQUIRE(Fixture.Model->GetLorePushOnSubmit());

	Fixture.Model->StartSubmitProcess(true);
	CHECK_EQUALS(TEXT("submit settled"), Fixture.WaitUntilSubmitSettled(), true);
	CHECK_EQUALS(TEXT("one commit and push"), Script->CommitCalls.load(), 1);
	CHECK_EQUALS(TEXT("not finished"), FModelInterface::GetState() == ESubmitToolAppState::Finished, false);
	CHECK_EQUALS(TEXT("ready again"), Fixture.WaitUntilReady(), true);
	CHECK_EQUALS(TEXT("status shows the commit: nothing pending"), Fixture.GetLoreChangelist().GetFilesInCL().IsEmpty(), true);
	CHECK_EQUALS(TEXT("main button offers Push"), Fixture.Model->IsLorePushWithoutChanges(), true);

	// What the main button runs (SSubmitToolWidget's submit click).
	Script->bPushSucceeds = true;
	if (Fixture.Model->IsLorePushWithoutChanges())
	{
		Fixture.Model->StartLorePush();
	}
	else
	{
		Fixture.Model->StartSubmitProcess();
	}
	CHECK_EQUALS(TEXT("push settled"), Fixture.WaitUntilSubmitSettled(), true);
	CHECK_EQUALS(TEXT("pushed"), Script->CommitCalls.load(), 2);
	{
		FScopeLock Lock(&Script->Mutex);
		CHECK_EQUALS(TEXT("no second commit"), Script->LastOptions.bCommit, false);
		CHECK_EQUALS(TEXT("push"), Script->LastOptions.bPush, true);
		CHECK_EQUALS_SENSITIVE(TEXT("pushes the commit"), Script->LastOptions.ExpectedHead, FString(NewRevision));
	}
	CHECK_EQUALS(TEXT("finished"), FModelInterface::GetState() == ESubmitToolAppState::Finished, true);
}

GROUP_TEST_CASE("LoreSubmitModel", "SubmitTool::Lore::Model::After a push refused because the remote moved, a sync brings Push back", "[SubmitTool][Lore]")
{
	using namespace LoreSubmitModelTestHelpers;
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitTool, ELogVerbosity::NoLogging);
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitToolDebug, ELogVerbosity::NoLogging);
	TSharedRef<FBackendScript> Script = MakeShared<FBackendScript>();
	Script->bPushSucceeds = false;
	Script->bCommitUpdatesStatus = true;
	FModelFixture Fixture(Script, TEXT("-test-mode -no-create-review"), [](FSubmitToolUserPrefs& InPrefs) { InPrefs.LorePushOnSubmit = ESubmitToolPrefChoice::On; });
	REQUIRE(Fixture.WaitUntilValidated());

	// The remote moves after the last status read, so the push is refused.
	{
		FScopeLock Lock(&Script->Mutex);
		Script->RemoteHead = TEXT("4444444444444444444444444444444444444444444444444444444444444444");
		Script->bRemoteAhead = true;
	}
	Fixture.Model->StartSubmitProcess(true);
	CHECK_EQUALS(TEXT("submit settled"), Fixture.WaitUntilSubmitSettled(), true);
	CHECK_EQUALS(TEXT("one commit and push"), Script->CommitCalls.load(), 1);
	CHECK_EQUALS(TEXT("submit disabled while diverged"), LoreTestFakes::PumpUntil([&Fixture]() { return FModelInterface::GetState() == ESubmitToolAppState::Errored && !Fixture.Model->IsLoreRefreshInFlight(); }), true);
	CHECK_EQUALS(TEXT("no Push while the remote is ahead"), Fixture.Model->IsLorePushWithoutChanges(), false);

	// lore sync merges the remote head into a new local head; no file is left pending.
	{
		FScopeLock Lock(&Script->Mutex);
		Script->LocalHead = TEXT("5555555555555555555555555555555555555555555555555555555555555555");
		Script->bRemoteAhead = false;
	}
	Fixture.Model->UpdateCLFromP4Async();
	CHECK_EQUALS(TEXT("ready again after the sync"), Fixture.WaitUntilReady(), true);
	CHECK_EQUALS(TEXT("main button offers Push"), Fixture.Model->IsLorePushWithoutChanges(), true);
}

GROUP_TEST_CASE("LoreSubmitModel", "SubmitTool::Lore::Model::A GUI Push refused because the remote moved stops offering Push", "[SubmitTool][Lore]")
{
	using namespace LoreSubmitModelTestHelpers;
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitTool, ELogVerbosity::NoLogging);
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitToolDebug, ELogVerbosity::NoLogging);
	TSharedRef<FBackendScript> Script = MakeShared<FBackendScript>();
	Script->LocalHead = NewRevision;
	Script->bHasPendingFile = false;
	Script->bPushSucceeds = false;
	FModelFixture Fixture(Script, TEXT("-test-mode -no-create-review"));
	REQUIRE(Fixture.WaitUntilReady());
	REQUIRE(Fixture.Model->IsLorePushWithoutChanges());

	{
		FScopeLock Lock(&Script->Mutex);
		Script->RemoteHead = TEXT("4444444444444444444444444444444444444444444444444444444444444444");
		Script->bRemoteAhead = true;
	}
	Fixture.Model->StartLorePush();
	CHECK_EQUALS(TEXT("push settled"), Fixture.WaitUntilSubmitSettled(), true);
	CHECK_EQUALS(TEXT("one push"), Script->CommitCalls.load(), 1);
	CHECK_EQUALS(TEXT("submit disabled while diverged"), LoreTestFakes::PumpUntil([&Fixture]() { return FModelInterface::GetState() == ESubmitToolAppState::Errored && !Fixture.Model->IsLoreRefreshInFlight(); }), true);
	CHECK_EQUALS(TEXT("Push no longer offered"), Fixture.Model->IsLorePushWithoutChanges(), false);
}

namespace LoreSubmitModelTestHelpers
{
	using LoreTestFakes::FFakeLoreWebApiTransport;

	// Turns the tag attributes on and sends their requests to InTransport.
	TFunction<void(FSubmitToolParameters&)> EnableTagAttributes(const TSharedRef<FFakeLoreWebApiTransport>& InTransport)
	{
		return [InTransport](FSubmitToolParameters& InParameters)
		{
			InParameters.LoreParameters.bWriteTagAttributes = true;
			InParameters.LoreParameters.WebApiUrl = TEXT("https://web-api.example.com/rpc");
			InParameters.LoreParameters.RepositoryId = FString::ChrN(32, TEXT('9'));
			InParameters.LoreParameters.AttributeMaxAttempts = 1;
			FLoreAttributeService::SetTransportOverride(InTransport, LoreTestFakes::FFakeLoreWebApiAccess::MakeResolver(LoreTestFakes::FFakeLoreWebApiAccess::Make(TEXT("test-user"), {})));
		};
	}

	FString SentRevision(const FFakeLoreWebApiTransport& InTransport, int32 InIndex)
	{
		FString Revision;
		const TSharedPtr<FJsonObject>& Json = InTransport.Calls.IsValidIndex(InIndex) ? InTransport.Calls[InIndex].Json : nullptr;
		const TSharedPtr<FJsonObject>* Subject = nullptr;
		const TSharedPtr<FJsonObject>* RevisionSubject = nullptr;
		if (Json.IsValid() && Json->TryGetObjectField(TEXT("subject"), Subject) && (*Subject)->TryGetObjectField(TEXT("revision"), RevisionSubject))
		{
			(*RevisionSubject)->TryGetStringField(TEXT("revisionId"), Revision);
		}
		return Revision;
	}

	TArray<FLoreAttribute> SentAttributes(const FFakeLoreWebApiTransport& InTransport, int32 InIndex)
	{
		TArray<FLoreAttribute> Attributes;
		FLoreAttributeMapper::ParseAttributes(InTransport.Calls.IsValidIndex(InIndex) ? InTransport.Calls[InIndex].Json : nullptr, Attributes);
		return Attributes;
	}

	TArray<FString> ValuesOf(const TArray<FLoreAttribute>& InAttributes, const TCHAR* InName)
	{
		const FLoreAttribute* Found = InAttributes.FindByPredicate([InName](const FLoreAttribute& Attribute) { return Attribute.Name.Equals(InName, ESearchCase::CaseSensitive); });
		return Found != nullptr ? Found->Values : TArray<FString>();
	}
}

GROUP_TEST_CASE("LoreSubmitModel", "SubmitTool::Lore::Model::Attributes::A pushed submit records the commit message's tags on the pushed revision", "[SubmitTool][Lore]")
{
	using namespace LoreSubmitModelTestHelpers;
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitTool, ELogVerbosity::NoLogging);
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitToolDebug, ELogVerbosity::NoLogging);
	TSharedRef<FBackendScript> Script = MakeShared<FBackendScript>();
	TSharedRef<FFakeLoreWebApiTransport> Transport = MakeShared<FFakeLoreWebApiTransport>();
	Transport->Queue(200, TEXT("{\"attributes\":[]}"));
	FModelFixture Fixture(Script, TEXT("-validate -no-create-review"), nullptr, EnableTagAttributes(Transport));
	REQUIRE(Fixture.WaitUntilValidated());

	Fixture.Model->StartSubmitProcess(true);
	CHECK_EQUALS(TEXT("submit settled before the deadline"), Fixture.WaitUntilSubmitSettled(), true);
	CHECK_EQUALS(TEXT("finished"), FModelInterface::GetState() == ESubmitToolAppState::Finished, true);
	REQUIRE(Transport->Calls.Num() == 1);
	CHECK_EQUALS_SENSITIVE(TEXT("SetAttributes"), Transport->Method(0), FString(TEXT("SetAttributes")));
	CHECK_EQUALS_SENSITIVE(TEXT("on the pushed revision"), SentRevision(*Transport, 0), FString(NewRevision));
	const TArray<FLoreAttribute> Sent = SentAttributes(*Transport, 0);
	CHECK_EQUALS(TEXT("rb"), ValuesOf(Sent, TEXT("rb")) == TArray<FString>{ TEXT("none") }, true);
	CHECK_EQUALS(TEXT("jira"), ValuesOf(Sent, TEXT("jira")) == TArray<FString>{ TEXT("none") }, true);
	CHECK_EQUALS_SENSITIVE(TEXT("submittool passed with this version"), FString::Join(ValuesOf(Sent, TEXT("submittool")), TEXT(",")), FLoreAttributeMapper::SanitizeValue(FString(FLoreAttributeMapper::PassedPrefix) + FAppVersion::GetVersion()));
	CHECK_EQUALS(TEXT("the tags stay in the commit message"), Script->CommittedMessage.Contains(TEXT("#submittool ")), true);
	CHECK_EQUALS(TEXT("phase over"), Fixture.GetLoreChangelist().IsAttributePhaseInFlight(), false);
}

GROUP_TEST_CASE("LoreSubmitModel", "SubmitTool::Lore::Model::Attributes::A failed attribute write still finishes the submit", "[SubmitTool][Lore]")
{
	using namespace LoreSubmitModelTestHelpers;
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitTool, ELogVerbosity::NoLogging);
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitToolDebug, ELogVerbosity::NoLogging);
	TSharedRef<FBackendScript> Script = MakeShared<FBackendScript>();
	TSharedRef<FFakeLoreWebApiTransport> Transport = MakeShared<FFakeLoreWebApiTransport>();
	Transport->Queue(400, TEXT("{\"code\":\"failed_precondition\",\"message\":\"ATTRIBUTEs aren't available here yet\"}"));
	FModelFixture Fixture(Script, TEXT("-validate -no-create-review"), nullptr, EnableTagAttributes(Transport));
	REQUIRE(Fixture.WaitUntilValidated());

	Fixture.Model->StartSubmitProcess(true);
	CHECK_EQUALS(TEXT("submit settled before the deadline"), Fixture.WaitUntilSubmitSettled(), true);
	CHECK_EQUALS(TEXT("one request"), Transport->Calls.Num(), 1);
	CHECK_EQUALS(TEXT("finished"), FModelInterface::GetState() == ESubmitToolAppState::Finished, true);
	CHECK_EQUALS(TEXT("pushed"), Fixture.GetLoreChangelist().GetLastSubmitResult().bPushed, true);
	const TSharedPtr<FLoreAttributeService> Attributes = Fixture.Model->GetServiceProvider()->GetService<FLoreAttributeService>();
	REQUIRE(Attributes.IsValid());
	CHECK_EQUALS(TEXT("reported as not written"), Attributes->GetLastOutcome().IsSuccess(), false);
	CHECK_EQUALS(TEXT("with the server's text"), Attributes->GetLastOutcome().Revision.Error.Contains(TEXT("aren't available here yet")), true);
}

GROUP_TEST_CASE("LoreSubmitModel", "SubmitTool::Lore::Model::Attributes::Which submits record tags", "[SubmitTool][Lore]")
{
	using namespace LoreSubmitModelTestHelpers;
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitTool, ELogVerbosity::NoLogging);
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitToolDebug, ELogVerbosity::NoLogging);
	{
		// The commit stays local and still gets them: they wait for its push.
		TSharedRef<FBackendScript> Script = MakeShared<FBackendScript>();
		TSharedRef<FFakeLoreWebApiTransport> Transport = MakeShared<FFakeLoreWebApiTransport>();
		Transport->Queue(200, TEXT("{}"));
		FModelFixture Fixture(Script, TEXT("-validate -commit-only"), nullptr, EnableTagAttributes(Transport));
		REQUIRE(Fixture.WaitUntilValidated());
		Fixture.Model->StartSubmitProcess(true);
		CHECK_EQUALS(TEXT("commit-only: settled"), Fixture.WaitUntilSubmitSettled(), true);
		CHECK_EQUALS(TEXT("commit-only: one request"), Transport->Calls.Num(), 1);
		CHECK_EQUALS_SENSITIVE(TEXT("commit-only: on the unpushed revision"), SentRevision(*Transport, 0), FString(NewRevision));
	}
	{
		TSharedRef<FBackendScript> Script = MakeShared<FBackendScript>();
		Script->bPushSucceeds = false;
		TSharedRef<FFakeLoreWebApiTransport> Transport = MakeShared<FFakeLoreWebApiTransport>();
		FModelFixture Fixture(Script, TEXT("-validate -no-create-review"), nullptr, EnableTagAttributes(Transport));
		REQUIRE(Fixture.WaitUntilValidated());
		Fixture.Model->StartSubmitProcess(true);
		CHECK_EQUALS(TEXT("failed push: settled"), Fixture.WaitUntilSubmitSettled(), true);
		CHECK_EQUALS(TEXT("failed push: nothing recorded"), Transport->Calls.Num(), 0);
	}
	{
		// -revision validated the revision it pushes.
		TSharedRef<FBackendScript> Script = MakeShared<FBackendScript>();
		Script->LocalHead = NewRevision;
		TSharedRef<FFakeLoreWebApiTransport> Transport = MakeShared<FFakeLoreWebApiTransport>();
		Transport->Queue(200, TEXT("{}"));
		FModelFixture Fixture(Script, *FString::Printf(TEXT("-validate -no-create-review -revision=%s"), NewRevision), nullptr, EnableTagAttributes(Transport));
		REQUIRE(Fixture.WaitUntilValidated());
		Fixture.Model->StartSubmitProcess(true);
		CHECK_EQUALS(TEXT("-revision: settled"), Fixture.WaitUntilSubmitSettled(), true);
		CHECK_EQUALS(TEXT("-revision: one request"), Transport->Calls.Num(), 1);
		CHECK_EQUALS_SENSITIVE(TEXT("-revision: on the validated revision"), SentRevision(*Transport, 0), FString(NewRevision));
		CHECK_EQUALS(TEXT("-revision: passed"), ValuesOf(SentAttributes(*Transport, 0), TEXT("submittool")).Num(), 1);
	}
	{
		// The GUI Push validated nothing.
		TSharedRef<FBackendScript> Script = MakeShared<FBackendScript>();
		Script->LocalHead = NewRevision;
		Script->bHasPendingFile = false;
		TSharedRef<FFakeLoreWebApiTransport> Transport = MakeShared<FFakeLoreWebApiTransport>();
		FModelFixture Fixture(Script, TEXT("-test-mode -no-create-review"), nullptr, EnableTagAttributes(Transport));
		REQUIRE(Fixture.WaitUntilReady());
		REQUIRE(Fixture.Model->IsLorePushWithoutChanges());
		Fixture.Model->StartLorePush();
		CHECK_EQUALS(TEXT("GUI push: settled"), Fixture.WaitUntilSubmitSettled(), true);
		CHECK_EQUALS(TEXT("GUI push: pushed"), Script->CommitCalls.load(), 1);
		CHECK_EQUALS(TEXT("GUI push: nothing recorded"), Transport->Calls.Num(), 0);
	}
	{
		// Off by default.
		TSharedRef<FBackendScript> Script = MakeShared<FBackendScript>();
		TSharedRef<FFakeLoreWebApiTransport> Transport = MakeShared<FFakeLoreWebApiTransport>();
		FModelFixture Fixture(Script, TEXT("-validate -no-create-review"), nullptr, [Transport](FSubmitToolParameters& InParameters)
		{
			EnableTagAttributes(Transport)(InParameters);
			InParameters.LoreParameters.bWriteTagAttributes = false;
		});
		REQUIRE(Fixture.WaitUntilValidated());
		Fixture.Model->StartSubmitProcess(true);
		CHECK_EQUALS(TEXT("off: settled"), Fixture.WaitUntilSubmitSettled(), true);
		CHECK_EQUALS(TEXT("off: finished"), FModelInterface::GetState() == ESubmitToolAppState::Finished, true);
		CHECK_EQUALS(TEXT("off: nothing sent"), Transport->Calls.Num(), 0);
	}
}

GROUP_TEST_CASE("LoreSubmitModel", "SubmitTool::Lore::Model::Attributes::A failed change request step still records the tags and finishes the submit", "[SubmitTool][Lore]")
{
	using namespace LoreSubmitModelTestHelpers;
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitTool, ELogVerbosity::NoLogging);
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitToolDebug, ELogVerbosity::NoLogging);
	TSharedRef<FBackendScript> Script = MakeShared<FBackendScript>();
	TSharedRef<FFakeLoreWebApiTransport> Transport = MakeShared<FFakeLoreWebApiTransport>();
	Transport->Queue(200, TEXT("{\"attributes\":[]}"));
	// No base branch: the change request fails before any request, without a server.
	FModelFixture Fixture(Script, TEXT("-validate"), nullptr, [Transport](FSubmitToolParameters& InParameters)
	{
		EnableTagAttributes(Transport)(InParameters);
		InParameters.LoreParameters.bCreateReviewOnSubmit = true;
		InParameters.LoreParameters.ReviewBaseBranch.Reset();
	});
	REQUIRE(Fixture.WaitUntilValidated());
	REQUIRE(Fixture.Model->GetLoreReviewChoice().bCreateReview);

	Fixture.Model->StartSubmitProcess(true);
	CHECK_EQUALS(TEXT("submit settled before the deadline"), Fixture.WaitUntilSubmitSettled(), true);
	CHECK_EQUALS(TEXT("finished"), FModelInterface::GetState() == ESubmitToolAppState::Finished, true);
	const TSharedPtr<IReviewService> Review = Fixture.Model->GetServiceProvider()->GetService<IReviewService>();
	REQUIRE(Review.IsValid());
	CHECK_EQUALS(TEXT("change request attempted"), Review->GetLastOutcome().bAttempted, true);
	CHECK_EQUALS(TEXT("change request failed"), Review->GetLastOutcome().bSucceeded, false);
	REQUIRE(Transport->Calls.Num() == 1);
	CHECK_EQUALS_SENSITIVE(TEXT("on the pushed revision"), SentRevision(*Transport, 0), FString(NewRevision));
	CHECK_EQUALS(TEXT("phase over"), Fixture.GetLoreChangelist().IsAttributePhaseInFlight(), false);
}

#endif // WITH_LOW_LEVEL_TESTS
