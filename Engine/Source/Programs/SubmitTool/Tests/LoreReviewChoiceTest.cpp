// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Covers the Lore choice between commit and push only and commit, push and change request: the
// -create-review / -no-create-review rules, the precedence of the command line over the user prefs
// over the config, the model and GUI side of the choice, and the review step after the push.

#if WITH_LOW_LEVEL_TESTS

#include "TestHarness.h"
#include "TestCommon/Expectations.h"

#include "LoreFakes.h"
#include "Async/TaskGraphInterfaces.h"
#include "CommandLine/CmdLineParameters.h"
#include "Containers/Ticker.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Logging/LogScopedVerbosityOverride.h"
#include "Logging/SubmitToolLog.h"
#include "Logic/Services/SubmitToolServiceProvider.h"
#include "Lore/HeadlessSubmitOutcome.h"
#include "Lore/LoreChangelistService.h"
#include "Lore/LoreReviewChoice.h"
#include "Lore/SubmitToolLore.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Models/ModelInterface.h"
#include "Models/SubmitToolUserPrefs.h"

namespace LoreReviewChoiceTestHelpers
{
	struct FChoiceScratchDir
	{
		FChoiceScratchDir()
			: Path(FPaths::Combine(FPlatformProcess::UserTempDir(), TEXT("SubmitToolLoreReviewChoiceTest"), FGuid::NewGuid().ToString()))
		{
			FPaths::NormalizeDirectoryName(Path);
			IFileManager::Get().MakeDirectory(*Path, true);
			// The host may have Lore switched off; these tests select it.
			FPlatformMisc::SetEnvironmentVar(TEXT("SUBMITTOOL_DISABLE_LORE"), TEXT(""));
		}
		~FChoiceScratchDir()
		{
			IFileManager::Get().DeleteDirectory(*Path, false, true);
			FPlatformMisc::SetEnvironmentVar(TEXT("SUBMITTOOL_DISABLE_LORE"), *SavedDisableLore);
		}
		FString SavedDisableLore = FPlatformMisc::GetEnvironmentVariable(TEXT("SUBMITTOOL_DISABLE_LORE"));
		void AddLoreMarker() const
		{
			FFileHelper::SaveStringToFile(TEXT("# test marker\n"), *FPaths::Combine(Path, TEXT(".lore"), TEXT("config.toml")));
		}
		FString Path;
	};

	// bInHeadless false builds the GUI model (-test-mode answers its dialogs), which reads the user prefs.
	TUniquePtr<FModelInterface> MakeLoreModel(const FString& InRootDir, const TCHAR* InExtraArgs, bool bInConfigDefault, bool bInHeadless = true)
	{
		// The app state of an earlier model would decide which transitions this one may make.
		LoreTestFakes::FScopedModelState::Reset();
		FCommandLine::Set(*FString::Printf(TEXT("%s -root-dir=\"%s\" %s"), bInHeadless ? TEXT("-validate") : TEXT("-test-mode"), *InRootDir, InExtraArgs));
		FSubmitToolParameters Parameters;
		Parameters.LoreParameters.ReviewBaseBranch = TEXT("base-branch");
		Parameters.LoreParameters.bCreateReviewOnSubmit = bInConfigDefault;
		TSharedRef<LoreTestFakes::FFakeSourceControlService> SourceControl = MakeShared<LoreTestFakes::FFakeSourceControlService>(FSubmitToolLore::ProviderName, TEXT("feature/branch"));
		return MakeUnique<FModelInterface>(MoveTemp(Parameters), SourceControl);
	}

	// Fails the case when the changelist service is still busy at the deadline: work left queued
	// would run against freed services in a later case.
	void SettleLoreModel(FModelInterface& InModel)
	{
		CHECK_EQUALS(TEXT("model work drained before the deadline"), LoreTestFakes::DrainModel(InModel), true);
	}

	FLoreSubmitResult MakePushedResult()
	{
		FLoreSubmitResult Result;
		Result.bCommitted = true;
		Result.bPushed = true;
		Result.Revision = TEXT("0123456789abcdef");
		Result.RevisionNumber = 42;
		return Result;
	}

	// A changelist service with no workspace root (it never calls LoreCore) and the fake review
	// service registered, so the step after the push can be driven directly.
	struct FReviewStepFixture
	{
		FReviewStepFixture()
		{
			FCommandLine::Set(TEXT(""));
			Provider = MakeShared<FSubmitToolServiceProvider>();
			Review = MakeShared<LoreTestFakes::FFakeReviewService>();
			Review->Outcome.bSucceeded = true;
			Provider->RegisterService<IReviewService>(Review.ToSharedRef());
			Changelist = MakeShared<FLoreChangelistService>(Parameters, FString(), Provider, ReadyCallback, RefreshCallback);
		}

		FSubmitToolParameters Parameters;
		FOnChangeListReadyDelegate ReadyCallback;
		FOnChangelistRefreshDelegate RefreshCallback;
		TSharedPtr<FSubmitToolServiceProvider> Provider;
		TSharedPtr<LoreTestFakes::FFakeReviewService> Review;
		TSharedPtr<FLoreChangelistService> Changelist;
	};

	FHeadlessSubmitOutcome MapPushedSubmit(const IReviewService& InReview)
	{
		FHeadlessSubmitObservation Observation;
		Observation.bEnteredSubmitting = true;
		Observation.bSubmitDone = true;
		Observation.bSubmitSuccess = true;
		Observation.bLoreMode = true;
		Observation.bLorePushed = true;
		Observation.bReviewAttempted = InReview.GetLastOutcome().bAttempted;
		Observation.bReviewSucceeded = InReview.GetLastOutcome().bSucceeded;
		return FHeadlessSubmitOutcomeMapper::Map(Observation);
	}
}

GROUP_AFTER_ALL("LoreReviewChoice")
{
	FCommandLine::Set(TEXT(""));
}

GROUP_TEST_CASE("LoreReviewChoice", "SubmitTool::Lore::CommandLine::-create-review and -no-create-review", "[SubmitTool][Lore]")
{
	using namespace LoreReviewChoiceTestHelpers;
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitTool, ELogVerbosity::NoLogging);
	FChoiceScratchDir LoreRoot;
	LoreRoot.AddLoreMarker();
	FChoiceScratchDir PlainRoot;

	FCommandLine::Set(*FString::Printf(TEXT("-root-dir=\"%s\""), *LoreRoot.Path));
	CHECK(FCmdLineParameters::Get().ValidateParameters());
	CHECK_FALSE(FLoreReviewChoiceResolver::ReadCommandLine(FCmdLineParameters::Get()).IsSet());

	FCommandLine::Set(*FString::Printf(TEXT("-root-dir=\"%s\" -validate -auto-submit -create-review"), *LoreRoot.Path));
	CHECK(FCmdLineParameters::Get().ValidateParameters());
	TOptional<bool> Flag = FLoreReviewChoiceResolver::ReadCommandLine(FCmdLineParameters::Get());
	REQUIRE(Flag.IsSet());
	CHECK_EQUALS(TEXT("-create-review reads as on"), Flag.GetValue(), true);

	FCommandLine::Set(*FString::Printf(TEXT("-root-dir=\"%s\" -validate -auto-submit -no-create-review"), *LoreRoot.Path));
	CHECK(FCmdLineParameters::Get().ValidateParameters());
	Flag = FLoreReviewChoiceResolver::ReadCommandLine(FCmdLineParameters::Get());
	REQUIRE(Flag.IsSet());
	CHECK_EQUALS(TEXT("-no-create-review reads as off"), Flag.GetValue(), false);

	// Both at once is a contradiction, not a precedence question.
	FCommandLine::Set(*FString::Printf(TEXT("-root-dir=\"%s\" -create-review -no-create-review"), *LoreRoot.Path));
	CHECK_FALSE(FCmdLineParameters::Get().ValidateParameters());
	FCommandLine::Set(*FString::Printf(TEXT("-root-dir=\"%s\" -no-create-review -create-review"), *LoreRoot.Path));
	CHECK_FALSE(FCmdLineParameters::Get().ValidateParameters());

	// Perforce has no change request step after a submit, so both switches are refused there.
	FCommandLine::Set(*FString::Printf(TEXT("-root-dir=\"%s\" -server perforce:9999 -client mycomputer -user testuser -create-review"), *PlainRoot.Path));
	CHECK_FALSE(FCmdLineParameters::Get().ValidateParameters());
	FCommandLine::Set(*FString::Printf(TEXT("-root-dir=\"%s\" -server perforce:9999 -client mycomputer -user testuser -no-create-review"), *PlainRoot.Path));
	CHECK_FALSE(FCmdLineParameters::Get().ValidateParameters());
	FCommandLine::Set(*FString::Printf(TEXT("-root-dir=\"%s\" -server perforce:9999 -client mycomputer -user testuser"), *PlainRoot.Path));
	CHECK(FCmdLineParameters::Get().ValidateParameters());

	FCommandLine::Set(*FString::Printf(TEXT("-root-dir=\"%s\" -validate -auto-submit -commit-only"), *LoreRoot.Path));
	CHECK(FCmdLineParameters::Get().ValidateParameters());
	for (const TCHAR* Refused : { TEXT("-validate -commit-only"), TEXT("-auto-submit -commit-only"), TEXT("-validate -auto-submit -commit-only -create-review"),
		TEXT("-validate -auto-submit -commit-only -revision 1234567890abcdef1234567890abcdef1234567890abcdef1234567890abcdef") })
	{
		FCommandLine::Set(*FString::Printf(TEXT("-root-dir=\"%s\" %s"), *LoreRoot.Path, Refused));
		CHECK_FALSE_MESSAGE(Refused, FCmdLineParameters::Get().ValidateParameters());
	}
	FCommandLine::Set(*FString::Printf(TEXT("-root-dir=\"%s\" -server perforce:9999 -client mycomputer -user testuser -validate -auto-submit -commit-only"), *PlainRoot.Path));
	CHECK_FALSE(FCmdLineParameters::Get().ValidateParameters());
}

GROUP_TEST_CASE("LoreReviewChoice", "SubmitTool::Lore::ReviewChoice::Command line wins over user prefs over config", "[SubmitTool][Lore]")
{
	struct FRow
	{
		const TCHAR* Name;
		TOptional<bool> CommandLine;
		ESubmitToolPrefChoice UserPref;
		bool bConfig;
		bool bExpected;
		ELoreReviewChoiceSource ExpectedSource;
	};
	const TArray<FRow> Rows =
	{
		{ TEXT("config off"), {}, ESubmitToolPrefChoice::Unset, false, false, ELoreReviewChoiceSource::Config },
		{ TEXT("config on"), {}, ESubmitToolPrefChoice::Unset, true, true, ELoreReviewChoiceSource::Config },
		{ TEXT("prefs off over config on"), {}, ESubmitToolPrefChoice::Off, true, false, ELoreReviewChoiceSource::UserPrefs },
		{ TEXT("prefs on over config off"), {}, ESubmitToolPrefChoice::On, false, true, ELoreReviewChoiceSource::UserPrefs },
		{ TEXT("flag on over prefs off"), TOptional<bool>(true), ESubmitToolPrefChoice::Off, false, true, ELoreReviewChoiceSource::CommandLine },
		{ TEXT("flag off over prefs on"), TOptional<bool>(false), ESubmitToolPrefChoice::On, true, false, ELoreReviewChoiceSource::CommandLine },
		{ TEXT("flag off over config on"), TOptional<bool>(false), ESubmitToolPrefChoice::Unset, true, false, ELoreReviewChoiceSource::CommandLine },
		{ TEXT("flag on over config off"), TOptional<bool>(true), ESubmitToolPrefChoice::Unset, false, true, ELoreReviewChoiceSource::CommandLine },
	};

	for (const FRow& Row : Rows)
	{
		const FLoreReviewChoice Choice = FLoreReviewChoiceResolver::Resolve(Row.CommandLine, Row.UserPref, Row.bConfig);
		CHECK_EQUALS(Row.Name, Choice.bCreateReview, Row.bExpected);
		CHECK_EQUALS(Row.Name, FString(FLoreReviewChoiceResolver::GetSourceName(Choice.Source)), FString(FLoreReviewChoiceResolver::GetSourceName(Row.ExpectedSource)));
	}

	CHECK(FLoreReviewChoiceResolver::ToUserPref(true) == ESubmitToolPrefChoice::On);
	CHECK(FLoreReviewChoiceResolver::ToUserPref(false) == ESubmitToolPrefChoice::Off);
}

GROUP_TEST_CASE("LoreReviewChoice", "SubmitTool::Lore::ReviewChoice::The model resolves the choice and the checkbox remembers it", "[SubmitTool][Lore]")
{
	using namespace LoreReviewChoiceTestHelpers;
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitTool, ELogVerbosity::NoLogging);
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitToolP4, ELogVerbosity::NoLogging);
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitToolDebug, ELogVerbosity::NoLogging);
	FChoiceScratchDir Root;
	Root.AddLoreMarker();

	{
		TUniquePtr<FModelInterface> Model = MakeLoreModel(Root.Path, TEXT(""), true);
		ON_SCOPE_EXIT{ SettleLoreModel(*Model); };
		REQUIRE(Model->IsLoreMode());
		CHECK_EQUALS(TEXT("no flag, no prefs: config on"), Model->GetLoreReviewChoice().bCreateReview, true);
		CHECK(Model->GetLoreReviewChoice().Source == ELoreReviewChoiceSource::Config);
	}
	{
		TUniquePtr<FModelInterface> Model = MakeLoreModel(Root.Path, TEXT("-auto-submit -no-create-review"), true);
		ON_SCOPE_EXIT{ SettleLoreModel(*Model); };
		CHECK_EQUALS(TEXT("-no-create-review over config on"), Model->GetLoreReviewChoice().bCreateReview, false);
		CHECK(Model->GetLoreReviewChoice().Source == ELoreReviewChoiceSource::CommandLine);
	}

	const FString PrefsPath = FPaths::Combine(Root.Path, TEXT("SubmitToolPrefs.ini"));
	{
		TUniquePtr<FSubmitToolUserPrefs> Prefs = FSubmitToolUserPrefs::Initialize(PrefsPath);
		Prefs->LoreCreateReviewOnSubmit = ESubmitToolPrefChoice::Off;
		{
			TUniquePtr<FModelInterface> Model = MakeLoreModel(Root.Path, TEXT(""), true, false);
			ON_SCOPE_EXIT{ SettleLoreModel(*Model); };
			CHECK_EQUALS(TEXT("prefs off over config on"), Model->GetLoreReviewChoice().bCreateReview, false);
			CHECK(Model->GetLoreReviewChoice().Source == ELoreReviewChoiceSource::UserPrefs);

			// The checkbox: applies to the model and is written to the prefs.
			Model->SetLoreCreateReview(true);
			CHECK_EQUALS(TEXT("checkbox on"), Model->GetLoreReviewChoice().bCreateReview, true);
			CHECK(Prefs->LoreCreateReviewOnSubmit == ESubmitToolPrefChoice::On);
		}
		{
			TUniquePtr<FModelInterface> Model = MakeLoreModel(Root.Path, TEXT("-auto-submit -no-create-review"), false, false);
			ON_SCOPE_EXIT{ SettleLoreModel(*Model); };
			CHECK_EQUALS(TEXT("-no-create-review over prefs on"), Model->GetLoreReviewChoice().bCreateReview, false);
		}
		{
			// A headless run does not depend on the last GUI click.
			TUniquePtr<FModelInterface> Model = MakeLoreModel(Root.Path, TEXT(""), false);
			ON_SCOPE_EXIT{ SettleLoreModel(*Model); };
			CHECK_EQUALS(TEXT("headless: prefs on ignored, config off"), Model->GetLoreReviewChoice().bCreateReview, false);
			CHECK(Model->GetLoreReviewChoice().Source == ELoreReviewChoiceSource::Config);
		}
	}
	{
		// The saved choice is read back by the next session.
		TUniquePtr<FSubmitToolUserPrefs> Prefs = FSubmitToolUserPrefs::Initialize(PrefsPath);
		CHECK(Prefs->LoreCreateReviewOnSubmit == ESubmitToolPrefChoice::On);
		TUniquePtr<FModelInterface> Model = MakeLoreModel(Root.Path, TEXT(""), false, false);
		ON_SCOPE_EXIT{ SettleLoreModel(*Model); };
		CHECK_EQUALS(TEXT("saved prefs on over config off"), Model->GetLoreReviewChoice().bCreateReview, true);
	}
}

GROUP_TEST_CASE("LoreReviewChoice", "SubmitTool::Lore::ReviewChoice::The Perforce model ignores the choice", "[SubmitTool][Lore]")
{
	using namespace LoreReviewChoiceTestHelpers;
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitTool, ELogVerbosity::NoLogging);
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitToolP4, ELogVerbosity::NoLogging);
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitToolDebug, ELogVerbosity::NoLogging);
	FChoiceScratchDir Root;
	// The app state of an earlier model would decide which transitions this one may make.
	LoreTestFakes::FScopedModelState::Reset();
	FCommandLine::Set(*FString::Printf(TEXT("-validate -root-dir=\"%s\""), *Root.Path));
	FSubmitToolParameters Parameters;
	Parameters.LoreParameters.bCreateReviewOnSubmit = true;
	TSharedRef<LoreTestFakes::FFakeSourceControlService> SourceControl = MakeShared<LoreTestFakes::FFakeSourceControlService>(TEXT("Perforce"), TEXT("//Depot/Main"));
	TUniquePtr<FModelInterface> Model = MakeUnique<FModelInterface>(MoveTemp(Parameters), SourceControl);
	ON_SCOPE_EXIT{ SettleLoreModel(*Model); };
	CHECK_FALSE(Model->IsLoreMode());
	CHECK_EQUALS(TEXT("not resolved outside Lore"), Model->GetLoreReviewChoice().bCreateReview, false);
	Model->SetLoreCreateReview(true);
	CHECK_EQUALS(TEXT("checkbox setter is a no-op outside Lore"), Model->GetLoreReviewChoice().bCreateReview, false);
}

GROUP_TEST_CASE("LoreReviewChoice", "SubmitTool::Lore::Submit::With change request creation off the review service is not called", "[SubmitTool][Lore]")
{
	using namespace LoreReviewChoiceTestHelpers;
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitTool, ELogVerbosity::NoLogging);
	FReviewStepFixture Fixture;

	FLoreSubmitResult Pushed = MakePushedResult();
	Fixture.Changelist->OnCommitAndPushFinished(MoveTemp(Pushed), false);

	CHECK_EQUALS(TEXT("no create"), Fixture.Review->CreateCalls, 0);
	CHECK_EQUALS(TEXT("no lookup"), Fixture.Review->FetchCalls, 0);
	CHECK_EQUALS(TEXT("no review outcome"), Fixture.Review->GetLastOutcome().bAttempted, false);
	CHECK_EQUALS_SENSITIVE(TEXT("pushed revision kept"), Fixture.Changelist->GetCommittedRevision(), FString(TEXT("0123456789abcdef")));
	CHECK_EQUALS(TEXT("no submit left in flight"), Fixture.Changelist->IsSubmitInFlight(), false);

	const FHeadlessSubmitOutcome Outcome = MapPushedSubmit(*Fixture.Review);
	CHECK(Outcome.ExitCode == EValidateExitCode::Passed);
	CHECK_EQUALS_SENSITIVE(TEXT("verdict"), FString(Outcome.Verdict), FString(TEXT("SUBMITTED")));
}

GROUP_TEST_CASE("LoreReviewChoice", "SubmitTool::Lore::Submit::With change request creation on the review service is called once after the push", "[SubmitTool][Lore]")
{
	using namespace LoreReviewChoiceTestHelpers;
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitTool, ELogVerbosity::NoLogging);
	{
		FReviewStepFixture Fixture;
		FLoreSubmitResult Pushed = MakePushedResult();
		Fixture.Changelist->OnCommitAndPushFinished(MoveTemp(Pushed), true);
		CHECK_EQUALS(TEXT("one create"), Fixture.Review->CreateCalls, 1);
		CHECK_EQUALS(TEXT("no separate lookup"), Fixture.Review->FetchCalls, 0);
		const FHeadlessSubmitOutcome Outcome = MapPushedSubmit(*Fixture.Review);
		CHECK(Outcome.ExitCode == EValidateExitCode::Passed);
	}
	{
		// A failed change request after a successful push is the only way to exit 8.
		FReviewStepFixture Fixture;
		Fixture.Review->Outcome.bSucceeded = false;
		Fixture.Review->Outcome.ErrorMessage = TEXT("tool missing");
		FLoreSubmitResult Pushed = MakePushedResult();
		Fixture.Changelist->OnCommitAndPushFinished(MoveTemp(Pushed), true);
		CHECK_EQUALS(TEXT("one create"), Fixture.Review->CreateCalls, 1);
		const FHeadlessSubmitOutcome Outcome = MapPushedSubmit(*Fixture.Review);
		CHECK(Outcome.ExitCode == EValidateExitCode::ReviewFailed);
		CHECK_EQUALS_SENSITIVE(TEXT("verdict"), FString(Outcome.Verdict), FString(TEXT("SUBMITTED_REVIEW_FAILED")));
	}
	{
		// Nothing pushed: no change request, whatever the choice.
		FReviewStepFixture Fixture;
		FLoreSubmitResult NotPushed = MakePushedResult();
		NotPushed.bPushed = false;
		NotPushed.Errors.Add(TEXT("push: rejected"));
		Fixture.Changelist->OnCommitAndPushFinished(MoveTemp(NotPushed), true);
		CHECK_EQUALS(TEXT("no create after a failed push"), Fixture.Review->CreateCalls, 0);
	}
	{
		// The setter only prepares the next submit.
		FReviewStepFixture Fixture;
		CHECK_EQUALS(TEXT("off by default"), Fixture.Changelist->GetCreateReviewOnSubmit(), false);
		Fixture.Changelist->SetCreateReviewOnSubmit(true);
		CHECK_EQUALS(TEXT("set"), Fixture.Changelist->GetCreateReviewOnSubmit(), true);
		CHECK_EQUALS(TEXT("no call from the setter"), Fixture.Review->CreateCalls, 0);
	}
}

GROUP_TEST_CASE("LoreReviewChoice", "SubmitTool::Lore::Submit::A push offers its change request to open", "[SubmitTool][Lore]")
{
	using namespace LoreReviewChoiceTestHelpers;
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitTool, ELogVerbosity::NoLogging);
	const FString Url = TEXT("fake-review://7");
	const FString BranchUrl = TEXT("fake-review://8");

	FReviewStepFixture Fixture;
	Fixture.Review->Outcome.Url = Url;
	Fixture.Changelist->OnCommitAndPushFinished(MakePushedResult(), true);
	CHECK_EQUALS_SENSITIVE(TEXT("created"), Fixture.Changelist->GetSubmitReviewUrl(), Url);

	Fixture.Review->Outcome.bReused = true;
	Fixture.Changelist->OnCommitAndPushFinished(MakePushedResult(), true);
	CHECK_EQUALS_SENSITIVE(TEXT("reused"), Fixture.Changelist->GetSubmitReviewUrl(), Url);

	Fixture.Review->Outcome.bReused = false;
	Fixture.Review->Outcome.bSucceeded = false;
	Fixture.Changelist->OnCommitAndPushFinished(MakePushedResult(), true);
	CHECK_EQUALS(TEXT("failed, and the earlier one is cleared"), Fixture.Changelist->GetSubmitReviewUrl().IsEmpty(), true);

	Fixture.Review->Outcome.bSucceeded = true;
	Fixture.Changelist->OnCommitAndPushFinished(MakePushedResult(), false);
	CHECK_EQUALS(TEXT("creation off, no change request known"), Fixture.Changelist->GetSubmitReviewUrl().IsEmpty(), true);

	Fixture.Review->BranchReviewUrl = BranchUrl;
	Fixture.Changelist->OnCommitAndPushFinished(MakePushedResult(), false);
	CHECK_EQUALS_SENSITIVE(TEXT("creation off, the branch's change request"), Fixture.Changelist->GetSubmitReviewUrl(), BranchUrl);

	FLoreSubmitResult Committed = MakePushedResult();
	Committed.bPushed = false;
	Fixture.Changelist->OnCommitAndPushFinished(MoveTemp(Committed), false, false);
	CHECK_EQUALS(TEXT("commit only"), Fixture.Changelist->GetSubmitReviewUrl().IsEmpty(), true);
}

#endif // WITH_LOW_LEVEL_TESTS
