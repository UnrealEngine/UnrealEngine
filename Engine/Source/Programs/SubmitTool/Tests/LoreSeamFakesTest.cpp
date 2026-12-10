// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Covers the runtime service selection behind the Lore seam with fakes: what the service provider
// hands back for each interface, what FSubmitToolLore answers without a Perforce server, and which
// changelist and review services FModelInterface builds for each provider.

#if WITH_LOW_LEVEL_TESTS

#include "TestHarness.h"
#include "TestCommon/Expectations.h"

#include "LoreFakes.h"

#include "CommandLine/CmdLineParameters.h"
#include "Async/TaskGraphInterfaces.h"
#include "Containers/Ticker.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Logging/LogScopedVerbosityOverride.h"
#include "Logging/SubmitToolLog.h"
#include "Logic/Services/Interfaces/IPreflightService.h"
#include "Logic/Services/SubmitToolServiceProvider.h"
#include "Lore/CrowdReviewService.h"
#include "Lore/SubmitToolLore.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Models/ModelInterface.h"

namespace LoreSeamFakesTestHelpers
{
	// A scratch directory under the user temp dir, removed on scope exit.
	struct FScratchRoot
	{
		FScratchRoot()
			: Path(FPaths::Combine(FPlatformProcess::UserTempDir(), TEXT("SubmitToolLoreSeamFakesTest"), FGuid::NewGuid().ToString()))
		{
			FPaths::NormalizeDirectoryName(Path);
			IFileManager::Get().MakeDirectory(*Path, true);
		}

		~FScratchRoot()
		{
			IFileManager::Get().DeleteDirectory(*Path, false, true);
		}

		void AddLoreMarker() const
		{
			FFileHelper::SaveStringToFile(TEXT("# test marker\n"), *FPaths::Combine(Path, TEXT(".lore"), TEXT("config.toml")));
		}

		FString Path;
	};

	FLoreParameters MakeLoreParameters()
	{
		FLoreParameters Parameters;
		Parameters.ReviewBaseBranch = TEXT("base-branch");
		Parameters.WebHost = TEXT("review.example.com");
		Parameters.Organization = TEXT("example-org");
		Parameters.Repository = TEXT("example-repo");
		Parameters.ReviewUrlTemplate = TEXT("https://{Host}/{Organization}/{Repository}/change-request/{Id}");
		return Parameters;
	}

	// Headless (-validate) so the model registers the null dialog service and never needs Slate.
	TUniquePtr<FModelInterface> MakeModel(const TSharedRef<ISTSourceControlService>& InSourceControl, const FString& InRootDir)
	{
		// The app state of an earlier model would decide which transitions this one may make.
		LoreTestFakes::FScopedModelState::Reset();
		FCommandLine::Set(*FString::Printf(TEXT("-validate -root-dir=%s"), *InRootDir));
		FSubmitToolParameters Parameters;
		Parameters.LoreParameters = MakeLoreParameters();
		return MakeUnique<FModelInterface>(MoveTemp(Parameters), InSourceControl.ToSharedPtr());
	}

	// Fails the case when the changelist service is still busy at the deadline: work left queued
	// would run against freed services in a later case.
	void SettleModel(FModelInterface& InModel)
	{
		CHECK_EQUALS(TEXT("model work drained before the deadline"), LoreTestFakes::DrainModel(InModel), true);
	}
}

GROUP_AFTER_ALL("LoreSeamFakes")
{
	FCommandLine::Set(TEXT(""));
}

GROUP_TEST_CASE("LoreSeamFakes", "SubmitTool::Lore::Services::GetService returns the registered object per interface", "[SubmitTool][Lore]")
{
	using namespace LoreTestFakes;
	TSharedRef<FSubmitToolServiceProvider> Provider = MakeShared<FSubmitToolServiceProvider>();
	TSharedRef<FFakeSourceControlService> SourceControl = MakeShared<FFakeSourceControlService>(FSubmitToolLore::ProviderName, TEXT("feature/branch"));
	TSharedRef<FFakeChangelistService> Changelist = MakeShared<FFakeChangelistService>();
	TSharedRef<FFakeReviewService> Review = MakeShared<FFakeReviewService>();
	Review->Outcome.Id = TEXT("42");

	Provider->RegisterService<ISTSourceControlService>(SourceControl);
	Provider->RegisterService<IChangelistService>(Changelist);
	Provider->RegisterService<IReviewService>(Review);

	const TSharedPtr<IReviewService> FoundReview = Provider->GetService<IReviewService>();
	CHECK_EQUALS(TEXT("Review service is the registered object"), FoundReview.Get() == static_cast<IReviewService*>(&Review.Get()), true);
	// Virtual dispatch through the looked-up pointer reaches the fake: the pointer is not offset.
	CHECK_EQUALS(TEXT("Outcome read through the interface"), FoundReview->GetLastOutcome().Id, FString(TEXT("42")));
	CHECK_EQUALS(TEXT("Review URL through the interface"), FoundReview->BuildReviewURL(TEXT("7")), FString(TEXT("fake-review://7")));

	const TSharedPtr<IChangelistService> FoundChangelist = Provider->GetService<IChangelistService>();
	CHECK_EQUALS(TEXT("Changelist service is the registered object"), FoundChangelist.Get() == static_cast<IChangelistService*>(&Changelist.Get()), true);

	const TSharedPtr<ISTSourceControlService> FoundSourceControl = Provider->GetService<ISTSourceControlService>();
	CHECK_EQUALS(TEXT("Source control service is the registered object"), FoundSourceControl.Get() == static_cast<ISTSourceControlService*>(&SourceControl.Get()), true);
	CHECK_EQUALS(TEXT("Provider name through the interface"), FoundSourceControl->GetProviderName(), FSubmitToolLore::ProviderName);

	CHECK_EQUALS(TEXT("Unregistered interface"), Provider->GetService<IPreflightService>() == nullptr, true);
}

GROUP_TEST_CASE("LoreSeamFakes", "SubmitTool::Lore::Services::Review outcome round trip through IReviewService", "[SubmitTool][Lore]")
{
	using namespace LoreTestFakes;
	TSharedRef<FSubmitToolServiceProvider> Provider = MakeShared<FSubmitToolServiceProvider>();
	TSharedRef<FFakeReviewService> Review = MakeShared<FFakeReviewService>();
	Review->Outcome.bSucceeded = false;
	Review->Outcome.FallbackCreateUrl = TEXT("https://review.example.com/new");
	Review->Outcome.ErrorMessage = TEXT("review tool not found");
	Provider->RegisterService<IReviewService>(Review);

	const TSharedPtr<IReviewService> Service = Provider->GetService<IReviewService>();
	CHECK_FALSE(Service->GetLastOutcome().bAttempted);

	bool bCallbackRan = false;
	bool bCallbackSucceeded = true;
	FString CallbackError;
	Service->CreateReview({ TEXT("reviewer") }, OnCreateReviewComplete::CreateLambda([&](bool bSuccess, const FString& InError)
	{
		bCallbackRan = true;
		bCallbackSucceeded = bSuccess;
		CallbackError = InError;
	}));

	CHECK(bCallbackRan);
	CHECK_FALSE(bCallbackSucceeded);
	CHECK_EQUALS(TEXT("Error passed to the callback"), CallbackError, FString(TEXT("review tool not found")));
	const FReviewOutcome Outcome = Service->GetLastOutcome();
	CHECK(Outcome.bAttempted);
	CHECK_FALSE(Outcome.bSucceeded);
	CHECK_EQUALS(TEXT("Fallback URL kept"), Outcome.FallbackCreateUrl, FString(TEXT("https://review.example.com/new")));
	CHECK_EQUALS(TEXT("CreateReview calls"), Review->CreateCalls, 1);
	CHECK_EQUALS(TEXT("Reviewers passed through"), Review->LastReviewers.Num(), 1);
}

GROUP_TEST_CASE("LoreSeamFakes", "SubmitTool::Lore::Services::FCrowdReviewService in the IReviewService slot", "[SubmitTool][Lore]")
{
	using namespace LoreSeamFakesTestHelpers;
	using namespace LoreTestFakes;
	const FLoreParameters Parameters = MakeLoreParameters();
	TSharedRef<FSubmitToolServiceProvider> Provider = MakeShared<FSubmitToolServiceProvider>();
	Provider->RegisterService<ISTSourceControlService>(MakeShared<FFakeSourceControlService>(FSubmitToolLore::ProviderName, TEXT("feature/branch")));
	TSharedRef<FCrowdReviewService> Crowd = MakeShared<FCrowdReviewService>(Parameters, Provider.ToWeakPtr());
	Provider->RegisterService<IReviewService>(Crowd);

	const TSharedPtr<IReviewService> Service = Provider->GetService<IReviewService>();
	CHECK_EQUALS(TEXT("Crowd service is the registered object"), Service.Get() == static_cast<IReviewService*>(&Crowd.Get()), true);
	CHECK_EQUALS(TEXT("Review URL from the ini template"), Service->BuildReviewURL(TEXT("17")),
		FString(TEXT("https://review.example.com/example-org/example-repo/change-request/17")));
	CHECK_FALSE(Service->GetLastOutcome().bAttempted);
	FString Url;
	CHECK_FALSE(Service->GetCurrentReviewUrl(Url));
}

GROUP_TEST_CASE("LoreSeamFakes", "SubmitTool::Lore::SourceControl::FSubmitToolLore never runs p4 and answers at once", "[SubmitTool][Lore]")
{
	using namespace LoreSeamFakesTestHelpers;
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitToolP4, ELogVerbosity::NoLogging);
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitTool, ELogVerbosity::NoLogging);
	FScratchRoot Root;
	Root.AddLoreMarker();
	TSharedRef<FSubmitToolLore> Lore = MakeShared<FSubmitToolLore>(Root.Path);

	CHECK_EQUALS(TEXT("Provider name"), Lore->GetProviderName(), FString(TEXT("Lore")));
	CHECK_EQUALS(TEXT("Root dir"), Lore->GetRootDir(), Root.Path);

	for (const TCHAR* Verb : { TEXT("info"), TEXT("describe"), TEXT("submit"), TEXT("shelve") })
	{
		const FSCCommand Command = Lore->RunSyncCommand(FString(Verb), TArray<FString>{ TEXT("-c"), TEXT("1") });
		CHECK_FALSE(Command.bSuccess);
		CHECK_EQUALS(TEXT("Refusal is reported as an error"), Command.Results.ErrorMessages.Num(), 1);
	}

	bool bUsersAndGroupsAnswered = false;
	int32 UserCount = -1;
	int32 GroupCount = -1;
	Lore->GetUsersAndGroups(FOnUsersAndGroupsGet::FDelegate::CreateLambda([&](TArray<TSharedPtr<FUserData>>& InUsers, TArray<TSharedPtr<FString>>& InGroups)
	{
		bUsersAndGroupsAnswered = true;
		UserCount = InUsers.Num();
		GroupCount = InGroups.Num();
	}));
	CHECK(bUsersAndGroupsAnswered);
	CHECK_EQUALS(TEXT("No users"), UserCount, 0);
	CHECK_EQUALS(TEXT("No groups"), GroupCount, 0);

	bool bUsersAnswered = false;
	Lore->GetUsers(FOnUsersGet::FDelegate::CreateLambda([&](TArray<TSharedPtr<FUserData>>&) { bUsersAnswered = true; }));
	CHECK(bUsersAnswered);
	bool bGroupsAnswered = false;
	Lore->GetGroups(FOnGroupsGet::FDelegate::CreateLambda([&](TArray<TSharedPtr<FString>>&) { bGroupsAnswered = true; }));
	CHECK(bGroupsAnswered);

	CHECK_EQUALS(TEXT("No client streams"), Lore->GetClientStreams().Num(), 0);
	CHECK_EQUALS(TEXT("No P4 stream"), Lore->GetP4StreamName(), FString());
	CHECK_EQUALS(TEXT("No root stream"), Lore->GetRootStreamName(), FString());
	CHECK_EQUALS(TEXT("No stream depth"), Lore->GetDepotStreamDepth(TEXT("//Depot")), 0);
	CHECK_EQUALS(TEXT("No stream lookup"), Lore->GetSCCStream(TEXT("//Depot/Main")) == nullptr, true);
	CHECK_FALSE(Lore->IsBusy());

	UE::Tasks::TTask<bool> Download = Lore->DownloadFiles({ TEXT("//Depot/File.txt") }, MakeShared<TMap<FString, FSharedBuffer>>());
	CHECK(Download.IsCompleted());
	CHECK_FALSE(Download.GetResult());
}

GROUP_TEST_CASE("LoreSeamFakes", "SubmitTool::Lore::Model::Perforce provider builds the Perforce services", "[SubmitTool][Lore]")
{
	using namespace LoreSeamFakesTestHelpers;
	using namespace LoreTestFakes;
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitTool, ELogVerbosity::NoLogging);
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitToolP4, ELogVerbosity::NoLogging);
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitToolDebug, ELogVerbosity::NoLogging);
	FScratchRoot Root;
	TSharedRef<FFakeSourceControlService> SourceControl = MakeShared<FFakeSourceControlService>(TEXT("Perforce"), TEXT("//Depot/Main"));
	{
		TUniquePtr<FModelInterface> Model = MakeModel(SourceControl, Root.Path);
		ON_SCOPE_EXIT{ SettleModel(*Model); };
		CHECK_FALSE(Model->IsLoreMode());
		CHECK_EQUALS(TEXT("The model initialises the source control service"), SourceControl->GetInitializeCalls(), 1);

		const TSharedRef<FSubmitToolServiceProvider> Provider = Model->GetServiceProvider();
		CHECK_EQUALS(TEXT("Registered source control is the one passed in"),
			Provider->GetService<ISTSourceControlService>().Get() == static_cast<ISTSourceControlService*>(&SourceControl.Get()), true);

		const TSharedPtr<IChangelistService> Changelist = Provider->GetService<IChangelistService>();
		REQUIRE(Changelist.IsValid());
		CHECK_EQUALS(TEXT("Perforce changelist service"), Changelist->GetUserFacingIdLabel().ToString(), FString(TEXT("Changelist")));

		const TSharedPtr<IReviewService> Review = Provider->GetService<IReviewService>();
		REQUIRE(Review.IsValid());
		// The Lore review URL template is ignored on the Perforce path.
		CHECK_FALSE(Review->BuildReviewURL(TEXT("17")).Contains(TEXT("change-request")));
		CHECK_FALSE(Review->GetLastOutcome().bAttempted);
	}
}

GROUP_TEST_CASE("LoreSeamFakes", "SubmitTool::Lore::Model::Lore provider builds the Lore services", "[SubmitTool][Lore]")
{
	using namespace LoreSeamFakesTestHelpers;
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitTool, ELogVerbosity::NoLogging);
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitToolP4, ELogVerbosity::NoLogging);
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitToolDebug, ELogVerbosity::NoLogging);
	// A marker-only root: detection passes, and the LoreCore status query fails without a repository,
	// which the services report as errors. Neither path may fall back to Perforce.
	FScratchRoot Root;
	Root.AddLoreMarker();
	// The real FSubmitToolLore here; the next case covers a fake that reports the Lore provider name.
	TSharedRef<FSubmitToolLore> Lore = MakeShared<FSubmitToolLore>(Root.Path);
	{
		TUniquePtr<FModelInterface> Model = MakeModel(Lore, Root.Path);
		ON_SCOPE_EXIT{ SettleModel(*Model); };
		CHECK(Model->IsLoreMode());

		const TSharedRef<FSubmitToolServiceProvider> Provider = Model->GetServiceProvider();
		const TSharedPtr<IChangelistService> Changelist = Provider->GetService<IChangelistService>();
		REQUIRE(Changelist.IsValid());
		CHECK_EQUALS(TEXT("Lore changelist service"), Changelist->GetUserFacingIdLabel().ToString(), FString(TEXT("Revision")));
		CHECK_FALSE(Changelist->HasShelvedFiles());
		CHECK_EQUALS(TEXT("Working changes, no -cl"), Changelist->GetCLID(), FString());

		const TSharedPtr<IReviewService> Review = Provider->GetService<IReviewService>();
		REQUIRE(Review.IsValid());
		CHECK_EQUALS(TEXT("Crowd review service, URL from [SubmitTool.Lore]"), Review->BuildReviewURL(TEXT("17")),
			FString(TEXT("https://review.example.com/example-org/example-repo/change-request/17")));
		CHECK_FALSE(Review->GetLastOutcome().bAttempted);
	}
}

GROUP_TEST_CASE("LoreSeamFakes", "SubmitTool::Lore::Model::A fake source control named Lore selects the Lore services without a cast", "[SubmitTool][Lore]")
{
	using namespace LoreSeamFakesTestHelpers;
	using namespace LoreTestFakes;
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitTool, ELogVerbosity::NoLogging);
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitToolP4, ELogVerbosity::NoLogging);
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitToolDebug, ELogVerbosity::NoLogging);
	// FLoreChangelistService takes the root from -root-dir, so a provider that is not FSubmitToolLore
	// but reports its name is never reinterpreted as one.
	FScratchRoot Root;
	Root.AddLoreMarker();
	TSharedRef<FFakeSourceControlService> SourceControl = MakeShared<FFakeSourceControlService>(FSubmitToolLore::ProviderName, TEXT("feature/branch"));
	{
		TUniquePtr<FModelInterface> Model = MakeModel(SourceControl, Root.Path);
		ON_SCOPE_EXIT{ SettleModel(*Model); };
		CHECK(Model->IsLoreMode());

		const TSharedPtr<IChangelistService> Changelist = Model->GetServiceProvider()->GetService<IChangelistService>();
		REQUIRE(Changelist.IsValid());
		CHECK_EQUALS(TEXT("Lore changelist service"), Changelist->GetUserFacingIdLabel().ToString(), FString(TEXT("Revision")));
		CHECK_EQUALS(TEXT("Working changes, no -cl"), Changelist->GetCLID(), FString());
	}
}

#endif // WITH_LOW_LEVEL_TESTS
