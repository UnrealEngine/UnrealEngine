// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_LOW_LEVEL_TESTS

#include "TestHarness.h"
#include "TestCommon/Expectations.h"

#include "Algo/Transform.h"
#include "Async/TaskGraphInterfaces.h"
#include "Logging/LogScopedVerbosityOverride.h"
#include "Logging/SubmitToolLog.h"
#include "Logic/TasksService.h"
#include "Logic/Validators/PreflightValidator.h"
#include "Logic/Services/Interfaces/IPreflightService.h"
#include "Logic/Services/SubmitToolServiceProvider.h"
#include "Models/Tag.h"
#include "Parameters/SubmitToolParameters.h"

class FPreflightValidatorTestHelper : public FPreflightValidator
{
	static FSubmitToolParameters TestParameters;

public:
	FPreflightValidatorTestHelper()
		: FPreflightValidatorTestHelper(MakeShared<FSubmitToolServiceProvider>())
	{}

	/// The validator holds the provider weakly; the caller keeps it alive.
	explicit FPreflightValidatorTestHelper(TSharedRef<FSubmitToolServiceProvider> InProvider)
		: FPreflightValidator(
			FName(TEXT("TestPreflight")),
			TestParameters,
			InProvider,
			TEXT("()"))
	{}

	FString TestGetURLTextblock(const FString& InPFId) const
	{
		return GetURLTextblock(InPFId);
	}

	static void SetHordeServerAddress(const FString& InAddress)
	{
		TestParameters.HordeParameters.HordeServerAddress = InAddress;
	}

	void SetPreflightTag(FTag* InTag)
	{
		PreflightTag = InTag;
	}

	bool bHeadless = true;
	double WaitSeconds = 0.0;
	double Now = 0.0;

protected:
	virtual bool IsHeadless() const override { return bHeadless; }
	virtual double GetWaitForPreflightSeconds() const override { return WaitSeconds; }
	virtual double GetNowSeconds() const override { return Now; }
};

FSubmitToolParameters FPreflightValidatorTestHelper::TestParameters{};

namespace
{
	/// Reports only the fetch state; everything else is empty.
	class FFakePreflightService : public IPreflightService
	{
	public:
		bool bHordeInformationReady = false;
		bool bFetching = false;
		int32 FetchCount = 0;
		FString HordeError;
		FString StartUrl;
		TArray<FPreflightData> Tagged;

		virtual EPreflightServiceState GetState() const override { return EPreflightServiceState::Idle; }
		virtual bool IsRequestInProgress() const override { return false; }
		virtual bool IsFetchingPreflightInfo() const override { return bFetching; }
		virtual bool GetIsHordeInformationReady() const override { return bHordeInformationReady; }
		virtual FString GetHordeError() const override { return HordeError; }
		virtual const TUniquePtr<FPreflightList>& GetPreflightData() const override { return PreflightData; }
		virtual const TMap<FString, FPreflightData>& GetUnlinkedPreflights() const override { return UnlinkedPreflights; }
		virtual TArray<const FPreflightData*> GetTaggedPreflights() const override
		{
			TArray<const FPreflightData*> Result;
			Algo::Transform(Tagged, Result, [](const FPreflightData& InPreflight) { return &InPreflight; });
			return Result;
		}
		virtual FString GetNewestTaggedPreflightId() const override { return FString(); }
		virtual const FString& GetHordeServerAddress() const override { return Empty; }
		virtual const FString& GetDefaultPreflightTemplate() const override { return Empty; }
		virtual bool SelectPreflightTemplate(FPreflightTemplateDefinition&, bool) const override { return false; }
		virtual TArray<const FPreflightTemplateDefinition*> GetRequiredPreflightTemplates(bool) const override { return {}; }
		virtual TMap<FString, bool> GetRequiredPreflightSteps(bool) const override { return {}; }
		virtual TMap<FString, FStringFormatArg> GetFormatParameters(const FString&) override { return {}; }
		virtual void RequestPreflight(const FString) override {}
		virtual void FetchPreflightInfo(bool, const FString&) override { ++FetchCount; }
		virtual FString GetStartPreflightUrl() override { return StartUrl; }

		void AddLinkedPreflight(const FPreflightData& InPreflight = FPreflightData())
		{
			PreflightData = MakeUnique<FPreflightList>();
			PreflightData->PreflightList.Add(InPreflight);
		}

		/// Horde has not answered successfully yet.
		void ClearPreflightData()
		{
			PreflightData.Reset();
		}

	private:
		TUniquePtr<FPreflightList> PreflightData = MakeUnique<FPreflightList>();
		TMap<FString, FPreflightData> UnlinkedPreflights;
		FString Empty;
	};

	/// A validator that gates a preflight, moved between states by the test.
	class FCodeValidator : public FValidatorBase
	{
	public:
		FCodeValidator(const FSubmitToolParameters& InParameters, TSharedRef<FSubmitToolServiceProvider> InProvider)
			: FValidatorBase(FName(TEXT("Code")), InParameters, InProvider, TEXT("()"))
		{
		}

		virtual const FString& GetValidatorTypeName() const override
		{
			static const FString TypeName = TEXT("Code");
			return TypeName;
		}
		virtual bool CanStartTask() const override { return false; }

		void Pass() { ValidationFinished(true); }

	protected:
		virtual bool Validate(const FString&, const TArray<FSCFileRef>&, const TArray<const FTag*>&) override { return true; }
	};

	/// A headless Preflight validator whose ValidationService holds one gating validator, with a failed empty #preflight tag and Horde answered.
	struct FHeadlessFixture
	{
		// Expected failures log at Error, which Horde counts as step errors. Declared first so they outlast everything below.
		FLogScopedVerbosityOverride SilenceValidators{ &LogValidators, ELogVerbosity::Fatal };
		FLogScopedVerbosityOverride SilenceValidatorsResult{ &LogValidatorsResult, ELogVerbosity::Fatal };

		FSubmitToolParameters Parameters;
		TSharedRef<FSubmitToolServiceProvider> Provider = MakeShared<FSubmitToolServiceProvider>();
		TSharedRef<FFakePreflightService> PreflightService = MakeShared<FFakePreflightService>();
		TSharedRef<FTasksService> Tasks = MakeShared<FTasksService>(TMap<FString, FString>{}, TEXT("Test"), Provider);
		TSharedRef<FCodeValidator> Code = MakeShared<FCodeValidator>(Parameters, Provider);
		FTagDefinition Definition = MakePreflightTagDefinition();
		FTag Tag{ Definition, /*start=*/0 };
		FPreflightValidatorTestHelper Helper{ Provider };

		FHeadlessFixture()
		{
			Provider->RegisterService<IPreflightService>(PreflightService);
			Provider->RegisterService<ITasksService>(Tasks, TEXT("ValidationService"));
			Tasks->InitializeTasks({ Code });
			PreflightService->bHordeInformationReady = true;
			Tag.SetTagState(ETagState::Failed);
			Helper.SetPreflightTag(&Tag);
		}

		~FHeadlessFixture()
		{
			// LogFailure queues telemetry that captures the validator; drain before destroying it.
			FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
		}

		static FTagDefinition MakePreflightTagDefinition()
		{
			FTagDefinition Result;
			Result.TagId = TEXT("#preflight");
			return Result;
		}
	};
}


GROUP_TEST_CASE("PreflightValidatorTest", "SubmitTool::Logic::Validators::FPreflightValidator::GetURLTextblock::EmptyServerAddress", "[SubmitTool][Logic][Validators][FPreflightValidator]")
{
	FPreflightValidatorTestHelper::SetHordeServerAddress(TEXT(""));
	FPreflightValidatorTestHelper Helper;
	FString Result = Helper.TestGetURLTextblock(TEXT("alphabeta"));
	CHECK_EQUALS(TEXT("Result contains href with job path"), Result.Contains(TEXT("href=\"job/alphabeta\"")), true);
	CHECK_EQUALS(TEXT("Result contains preflight ID as text"), Result.Contains(TEXT(">alphabeta</")), true);
}

GROUP_TEST_CASE("PreflightValidatorTest", "SubmitTool::Logic::Validators::FPreflightValidator::GetURLTextblock::WithServerAddress", "[SubmitTool][Logic][Validators][FPreflightValidator]")
{
	FPreflightValidatorTestHelper::SetHordeServerAddress(TEXT("https://horde.example.com/"));
	FPreflightValidatorTestHelper Helper;
	FString Result = Helper.TestGetURLTextblock(TEXT("alphabeta"));
	CHECK_EQUALS(TEXT("Result contains full server address in href"), Result.Contains(TEXT("href=\"https://horde.example.com/job/alphabeta\"")), true);
	CHECK_EQUALS(TEXT("Result contains preflight ID as text"), Result.Contains(TEXT(">alphabeta</")), true);
}

GROUP_TEST_CASE("PreflightValidatorTest", "SubmitTool::Logic::Validators::FPreflightValidator::GetURLTextblock::HyperLinkStyle", "[SubmitTool][Logic][Validators][FPreflightValidator]")
{
	FPreflightValidatorTestHelper::SetHordeServerAddress(TEXT(""));
	FPreflightValidatorTestHelper Helper;
	FString Result = Helper.TestGetURLTextblock(TEXT("alphabeta"));
	CHECK_EQUALS(TEXT("Result contains browser anchor id"), Result.Contains(TEXT("id=\"browser\"")), true);
	CHECK_EQUALS(TEXT("Result contains Hyperlink style"), Result.Contains(TEXT("style=\"Hyperlink\"")), true);
}

GROUP_TEST_CASE("PreflightValidatorTest", "SubmitTool::Logic::Validators::FPreflightValidator::GetOperatorBlockReason::OnlyWhenTagFailed", "[SubmitTool][Logic][Validators][FPreflightValidator]")
{
	TSharedRef<FSubmitToolServiceProvider> Provider = MakeShared<FSubmitToolServiceProvider>();
	FPreflightValidatorTestHelper Helper(Provider);
	CHECK_EQUALS(TEXT("No tag, no block"), Helper.GetOperatorBlockReason().IsEmpty(), true);

	FTagDefinition Definition;
	Definition.TagId = TEXT("#preflight");
	FTag Tag(Definition, /*start=*/0);
	Helper.SetPreflightTag(&Tag);

	Tag.SetTagState(ETagState::Unchecked);
	CHECK_EQUALS(TEXT("Unchecked tag is still pending, not blocked"), Helper.GetOperatorBlockReason().IsEmpty(), true);

	Tag.SetTagState(ETagState::Success);
	CHECK_EQUALS(TEXT("Valid tag, no block"), Helper.GetOperatorBlockReason().IsEmpty(), true);

	Tag.SetTagState(ETagState::Failed);
	CHECK_EQUALS(TEXT("Failed tag blocks and names the tag"), Helper.GetOperatorBlockReason().Contains(TEXT("#preflight")), true);
}

GROUP_TEST_CASE("PreflightValidatorTest", "SubmitTool::Logic::Validators::FPreflightValidator::GetOperatorBlockReason::NotWhileFetching", "[SubmitTool][Logic][Validators][FPreflightValidator]")
{
	// A fetch can still auto-fill the tag and re-validate it, so a Failed tag is not final yet.
	TSharedRef<FSubmitToolServiceProvider> Provider = MakeShared<FSubmitToolServiceProvider>();
	TSharedRef<FFakePreflightService> PreflightService = MakeShared<FFakePreflightService>();
	Provider->RegisterService<IPreflightService>(PreflightService);
	FPreflightValidatorTestHelper Helper(Provider);

	FTagDefinition Definition;
	Definition.TagId = TEXT("#preflight");
	FTag Tag(Definition, /*start=*/0);
	Tag.SetTagState(ETagState::Failed);
	Helper.SetPreflightTag(&Tag);

	CHECK_EQUALS(TEXT("No block before Horde information is ready"), Helper.GetOperatorBlockReason().IsEmpty(), true);

	PreflightService->bHordeInformationReady = true;
	PreflightService->bFetching = true;
	CHECK_EQUALS(TEXT("No block while a fetch is in flight"), Helper.GetOperatorBlockReason().IsEmpty(), true);

	PreflightService->bFetching = false;
	CHECK_EQUALS(TEXT("Blocks once the fetch settled"), Helper.GetOperatorBlockReason().IsEmpty(), false);
}

GROUP_TEST_CASE("PreflightValidatorTest", "SubmitTool::Logic::Validators::FPreflightValidator::Headless::WaitsForLocalValidators", "[SubmitTool][Logic][Validators][FPreflightValidator]")
{
	FHeadlessFixture Fixture;
	Fixture.Code->SetQueued();

	CHECK_EQUALS(TEXT("Does not start"), Fixture.Helper.CanStartTask(), false);
	CHECK_EQUALS(TEXT("Not blocked, so it keeps waiting"), Fixture.Helper.GetOperatorBlockReason().IsEmpty(), true);
	CHECK_EQUALS(TEXT("Asks for nothing yet"), Fixture.Helper.GetOperatorActionRequest().IsEmpty(), true);
	CHECK_EQUALS(TEXT("Says what it waits on"), Fixture.Helper.GetQueuedStatusDetail().Equals(TEXT("Waiting for local validators"), ESearchCase::CaseSensitive), true);
}

GROUP_TEST_CASE("PreflightValidatorTest", "SubmitTool::Logic::Validators::FPreflightValidator::Headless::NotEvaluatedWhileLocalValidatorsFail", "[SubmitTool][Logic][Validators][FPreflightValidator]")
{
	FHeadlessFixture Fixture;
	Fixture.Code->FailBlockedTask(TEXT("does not compile"));
	Fixture.PreflightService->bHordeInformationReady = false;

	const FString Reason = Fixture.Helper.GetOperatorBlockReason();
	CHECK_EQUALS(TEXT("Blocked without waiting for Horde, naming only the failed validator"), Reason.Equals(FString::Printf(TEXT("Not evaluated until the local validators pass: %s."), *Fixture.Code->GetValidatorName()), ESearchCase::CaseSensitive), true);
	CHECK_EQUALS(TEXT("Asks for nothing"), Fixture.Helper.GetOperatorActionRequest().IsEmpty(), true);
	CHECK_EQUALS(TEXT("Does not start"), Fixture.Helper.CanStartTask(), false);
}

GROUP_TEST_CASE("PreflightValidatorTest", "SubmitTool::Logic::Validators::FPreflightValidator::Headless::AsksForAPreflightWhenNoneExists", "[SubmitTool][Logic][Validators][FPreflightValidator]")
{
	FHeadlessFixture Fixture;
	Fixture.Code->Pass();

	CHECK_EQUALS(TEXT("Without -wait-for-preflight, asks the operator to start one at once"), Fixture.Helper.GetOperatorActionRequest().Equals(TEXT("No preflight has been started for this changelist."), ESearchCase::CaseSensitive), true);
	CHECK_EQUALS(TEXT("Waits on nothing"), Fixture.Helper.IsWaitingOnExternalWork(), false);

	Fixture.PreflightService->bFetching = true;
	CHECK_EQUALS(TEXT("Not while a fetch can still find one"), Fixture.Helper.GetOperatorActionRequest().IsEmpty(), true);
	Fixture.PreflightService->bFetching = false;

	Fixture.PreflightService->AddLinkedPreflight();
	CHECK_EQUALS(TEXT("Not when Horde lists a preflight for the changelist"), Fixture.Helper.GetOperatorActionRequest().IsEmpty(), true);
}

GROUP_TEST_CASE("PreflightValidatorTest", "SubmitTool::Logic::Validators::FPreflightValidator::Headless::WaitForPreflightHoldsOffAsking", "[SubmitTool][Logic][Validators][FPreflightValidator]")
{
	FHeadlessFixture Fixture;
	Fixture.Code->Pass();
	Fixture.Helper.SetQueued();
	Fixture.Helper.WaitSeconds = 7200.0;

	CHECK_EQUALS(TEXT("Asks for nothing while waiting"), Fixture.Helper.GetOperatorActionRequest().IsEmpty(), true);
	CHECK_EQUALS(TEXT("Is not blocked by the empty tag while waiting"), Fixture.Helper.GetOperatorBlockReason().IsEmpty(), true);
	CHECK_EQUALS(TEXT("Does not start while waiting"), Fixture.Helper.CanStartTask(), false);
	CHECK_EQUALS(TEXT("Waits on work outside SubmitTool"), Fixture.Helper.IsWaitingOnExternalWork(), true);
	CHECK_EQUALS(TEXT("Says what it waits for"), Fixture.Helper.GetQueuedStatusDetail().Equals(TEXT("Waiting for a preflight to be started (120 min left)"), ESearchCase::CaseSensitive), true);

	Fixture.Helper.Now = 7199.0;
	CHECK_EQUALS(TEXT("Still waits just before the deadline"), Fixture.Helper.GetOperatorActionRequest().IsEmpty(), true);

	CHECK_EQUALS(TEXT("Fetches nothing itself before the deadline"), Fixture.PreflightService->FetchCount, 0);
	Fixture.Helper.Now = 7200.0;
	CHECK_EQUALS(TEXT("Asks for nothing at the deadline"), Fixture.Helper.GetOperatorActionRequest().IsEmpty(), true);
	CHECK_EQUALS(TEXT("Fetches once more at the deadline"), Fixture.PreflightService->FetchCount, 1);
	Fixture.PreflightService->bFetching = true;
	CHECK_EQUALS(TEXT("Waits on outside work while that fetch runs"), Fixture.Helper.IsWaitingOnExternalWork(), true);
	Fixture.PreflightService->bFetching = false;
	CHECK_EQUALS(TEXT("Asks once the wait runs out"), Fixture.Helper.GetOperatorActionRequest().Equals(TEXT("No preflight was started for this changelist within 7200 seconds."), ESearchCase::CaseSensitive), true);
	CHECK_EQUALS(TEXT("No longer waits on outside work"), Fixture.Helper.IsWaitingOnExternalWork(), false);
	CHECK_EQUALS(TEXT("Fetches only once at the deadline"), Fixture.PreflightService->FetchCount, 1);
}

GROUP_TEST_CASE("PreflightValidatorTest", "SubmitTool::Logic::Validators::FPreflightValidator::Headless::WaitForPreflightStartsWhenTheLocalValidatorsPass", "[SubmitTool][Logic][Validators][FPreflightValidator]")
{
	FHeadlessFixture Fixture;
	Fixture.Code->SetQueued();
	Fixture.Helper.SetQueued();
	Fixture.Helper.WaitSeconds = 60.0;
	Fixture.Helper.Now = 1000.0;
	CHECK_EQUALS(TEXT("Does not wait while the local validators run"), Fixture.Helper.IsWaitingOnExternalWork(), false);

	Fixture.Code->Pass();
	Fixture.Helper.Now = 5000.0;
	CHECK_EQUALS(TEXT("The wait starts when they pass"), Fixture.Helper.IsWaitingOnExternalWork(), true);
	Fixture.Helper.Now = 5059.0;
	CHECK_EQUALS(TEXT("and lasts the given seconds from then"), Fixture.Helper.GetOperatorActionRequest().IsEmpty(), true);
	Fixture.Helper.Now = 5060.0;
	CHECK_EQUALS(TEXT("fetches once more"), Fixture.Helper.GetOperatorActionRequest().IsEmpty(), true);
	CHECK_EQUALS(TEXT("and that fetch is requested"), Fixture.PreflightService->FetchCount, 1);
	CHECK_EQUALS(TEXT("then it asks"), Fixture.Helper.GetOperatorActionRequest().Equals(TEXT("No preflight was started for this changelist within 60 seconds."), ESearchCase::CaseSensitive), true);
}

GROUP_TEST_CASE("PreflightValidatorTest", "SubmitTool::Logic::Validators::FPreflightValidator::Headless::WaitForPreflightEndsWhenHordeLinksOne", "[SubmitTool][Logic][Validators][FPreflightValidator]")
{
	FHeadlessFixture Fixture;
	Fixture.Code->Pass();
	Fixture.Helper.SetQueued();
	Fixture.Helper.WaitSeconds = 7200.0;
	CHECK_EQUALS(TEXT("Waits with nothing linked"), Fixture.Helper.IsWaitingOnExternalWork(), true);

	Fixture.PreflightService->AddLinkedPreflight();
	CHECK_EQUALS(TEXT("Stops waiting for a start once Horde links one"), Fixture.Helper.IsWaitingOnExternalWork(), false);
	CHECK_EQUALS(TEXT("Asks for nothing"), Fixture.Helper.GetOperatorActionRequest().IsEmpty(), true);
}

GROUP_TEST_CASE("PreflightValidatorTest", "SubmitTool::Logic::Validators::FPreflightValidator::Headless::WaitsOnARunningTaggedPreflight", "[SubmitTool][Logic][Validators][FPreflightValidator]")
{
	FHeadlessFixture Fixture;
	Fixture.Code->Pass();
	FPreflightData Running;
	Running.ID = TEXT("0123456789abcdef01234567");
	Running.CachedResults.State = EPreflightState::Running;
	Fixture.Tag.SetValues(Running.ID);
	Fixture.Tag.SetTagState(ETagState::Success);
	Fixture.PreflightService->AddLinkedPreflight(Running);
	Fixture.PreflightService->Tagged.Add(Running);

	CHECK_EQUALS(TEXT("Not while the validator is idle"), Fixture.Helper.IsWaitingOnExternalWork(), false);

	Fixture.Helper.SetQueued();
	CHECK_EQUALS(TEXT("Waits while queued on a running preflight"), Fixture.Helper.IsWaitingOnExternalWork(), true);
	CHECK_EQUALS(TEXT("Asks for nothing"), Fixture.Helper.GetOperatorActionRequest().IsEmpty(), true);
	CHECK_EQUALS(TEXT("Is not blocked"), Fixture.Helper.GetOperatorBlockReason().IsEmpty(), true);

	Fixture.PreflightService->Tagged[0].CachedResults.State = EPreflightState::Completed;
	CHECK_EQUALS(TEXT("Not once it completed"), Fixture.Helper.IsWaitingOnExternalWork(), false);
}

GROUP_TEST_CASE("PreflightValidatorTest", "SubmitTool::Logic::Validators::FPreflightValidator::Headless::HordeErrorBeforeItsFirstAnswerIsTheReason", "[SubmitTool][Logic][Validators][FPreflightValidator]")
{
	FHeadlessFixture Fixture;
	Fixture.Code->Pass();
	Fixture.Helper.SetQueued();
	Fixture.Helper.WaitSeconds = 7200.0;
	Fixture.PreflightService->ClearPreflightData();
	Fixture.PreflightService->HordeError = TEXT("Horde answered HTTP 503 to the request for the changelist's preflights.");

	CHECK_EQUALS(TEXT("Asks for nothing"), Fixture.Helper.GetOperatorActionRequest().IsEmpty(), true);
	CHECK_EQUALS(TEXT("Does not wait for a start"), Fixture.Helper.IsWaitingOnExternalWork(), false);
	const FString Reason = Fixture.Helper.GetOperatorBlockReason();
	CHECK_EQUALS(TEXT("Blocked on the Horde error, not on the empty tag"), Reason.Equals(Fixture.PreflightService->HordeError, ESearchCase::CaseSensitive), true);

	Fixture.Helper.FailBlockedTask(Reason);
	CHECK_EQUALS(TEXT("Fails with no result"), Fixture.Helper.GetFailureReason() == EFailureReason::NoResult, true);
	CHECK_EQUALS(TEXT("The failure names the Horde error"), Fixture.Helper.GetErrorMessages().ContainsByPredicate([&Fixture](const FString& InMessage) { return InMessage.Contains(Fixture.PreflightService->HordeError); }), true);
}

GROUP_TEST_CASE("PreflightValidatorTest", "SubmitTool::Logic::Validators::FPreflightValidator::Headless::HordeErrorEndsTheWaitForAStart", "[SubmitTool][Logic][Validators][FPreflightValidator]")
{
	FHeadlessFixture Fixture;
	Fixture.Code->Pass();
	Fixture.Helper.SetQueued();
	Fixture.Helper.WaitSeconds = 7200.0;
	CHECK_EQUALS(TEXT("Waits with nothing linked"), Fixture.Helper.IsWaitingOnExternalWork(), true);

	Fixture.PreflightService->HordeError = TEXT("Could not obtain the Horde OAuth token, so Horde cannot be reached.");
	CHECK_EQUALS(TEXT("Stops waiting"), Fixture.Helper.IsWaitingOnExternalWork(), false);
	CHECK_EQUALS(TEXT("Asks for nothing"), Fixture.Helper.GetOperatorActionRequest().IsEmpty(), true);
	CHECK_EQUALS(TEXT("Blocked on the Horde error"), Fixture.Helper.GetOperatorBlockReason().Equals(Fixture.PreflightService->HordeError, ESearchCase::CaseSensitive), true);
}

GROUP_TEST_CASE("PreflightValidatorTest", "SubmitTool::Logic::Validators::FPreflightValidator::HordeConnectionFailureFailsWithTheReason", "[SubmitTool][Logic][Validators][FPreflightValidator]")
{
	FHeadlessFixture Fixture;
	Fixture.Code->Pass();
	FPreflightData Running;
	Running.ID = TEXT("0123456789abcdef01234567");
	Running.CachedResults.State = EPreflightState::Running;
	Fixture.Tag.SetValues(Running.ID);
	Fixture.Tag.SetTagState(ETagState::Success);
	Fixture.PreflightService->AddLinkedPreflight(Running);

	Fixture.Helper.Validate(FString(), {}, {});
	CHECK_EQUALS(TEXT("Waits on the running preflight"), Fixture.Helper.GetState() == EValidationStates::Failed, false);

	Fixture.PreflightService->HordeError = TEXT("Could not connect to Horde (ConnectionError, no response).");
	Fixture.PreflightService->OnHordeConnectionFailed.Broadcast();
	CHECK_EQUALS(TEXT("Fails"), Fixture.Helper.GetState() == EValidationStates::Failed, true);
	CHECK_EQUALS(TEXT("With no result"), Fixture.Helper.GetFailureReason() == EFailureReason::NoResult, true);
	CHECK_EQUALS(TEXT("The failure names the Horde error"), Fixture.Helper.GetErrorMessages().ContainsByPredicate([&Fixture](const FString& InMessage) { return InMessage.Contains(Fixture.PreflightService->HordeError); }), true);
}

GROUP_TEST_CASE("PreflightValidatorTest", "SubmitTool::Logic::Validators::FPreflightValidator::Headless::ActionUrlIsTheStartPage", "[SubmitTool][Logic][Validators][FPreflightValidator]")
{
	FHeadlessFixture Fixture;
	Fixture.PreflightService->StartUrl = TEXT("https://horde.example/preflight?stream=//S/Main&change=1&templateId=t&version=2");
	CHECK_EQUALS(TEXT("Is the service's start page"), Fixture.Helper.GetOperatorActionUrl().Equals(Fixture.PreflightService->StartUrl, ESearchCase::CaseSensitive), true);
}

GROUP_TEST_CASE("PreflightValidatorTest", "SubmitTool::Logic::Validators::FPreflightValidator::Headless::FailedTagValueIsABlockNotAQuestion", "[SubmitTool][Logic][Validators][FPreflightValidator]")
{
	FHeadlessFixture Fixture;
	Fixture.Code->Pass();
	Fixture.Tag.SetValues(FString(TEXT("0123456789abcdef01234567")));
	Fixture.Tag.SetTagState(ETagState::Failed);

	CHECK_EQUALS(TEXT("Asks for nothing"), Fixture.Helper.GetOperatorActionRequest().IsEmpty(), true);
	CHECK_EQUALS(TEXT("Blocked on the tag"), Fixture.Helper.GetOperatorBlockReason().Equals(TEXT("Tag #preflight failed validation."), ESearchCase::CaseSensitive), true);
}

GROUP_TEST_CASE("PreflightValidatorTest", "SubmitTool::Logic::Validators::FPreflightValidator::Gui::IgnoresLocalValidators", "[SubmitTool][Logic][Validators][FPreflightValidator]")
{
	FHeadlessFixture Fixture;
	Fixture.Helper.bHeadless = false;
	Fixture.Code->SetQueued();

	CHECK_EQUALS(TEXT("The queued detail is the tag's, as before"), Fixture.Helper.GetQueuedStatusDetail().Equals(TEXT("Waiting Preflight Tag"), ESearchCase::CaseSensitive), true);
}

#endif
